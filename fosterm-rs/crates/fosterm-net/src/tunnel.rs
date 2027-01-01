//! M14: Standalone SSH port-forwarding tunnel lifecycle manager.
//!
//! Manages independent background TCP/SSH tunnels with explicit start/stop cancellation
//! and non-loopback LAN-binding security guards.

use crate::ssh::{run_ssh_tunnel, SshConnectParams};
use crate::TransportEvent;
use fosterm_core::StandaloneTunnel;
use std::collections::HashMap;
use std::sync::{Arc, Mutex};
use tokio::io::copy_bidirectional;
use tokio::net::{TcpListener, TcpStream};
use tokio::runtime::Handle;
use tokio::sync::watch;

#[derive(Debug, Clone)]
pub struct TunnelStatus {
    pub tunnel_id: String,
    pub running: bool,
    pub message: String,
}

struct RunningTunnel {
    stop_tx: watch::Sender<bool>,
    events: Option<tokio::sync::mpsc::Receiver<TransportEvent>>,
    status: Arc<Mutex<String>>,
}

/// Owns all currently active standalone tunnels and guarantees clean teardown on stop/drop.
#[derive(Default)]
pub struct StandaloneTunnelRuntime {
    active: HashMap<String, RunningTunnel>,
}

impl StandaloneTunnelRuntime {
    pub fn new() -> Self {
        Self::default()
    }

    pub fn is_running(&self, tunnel_id: &str) -> bool {
        self.active.get(tunnel_id).is_some_and(|rt| !rt.stop_tx.is_closed())
    }

    pub fn status_text(&self, tunnel_id: &str) -> String {
        if let Some(rt) = self.active.get(tunnel_id) {
            rt.status
                .lock()
                .map(|g| g.clone())
                .unwrap_or_else(|_| "运行中".to_string())
        } else {
            "已停止".to_string()
        }
    }

    pub fn active_count(&self) -> usize {
        self.active.values().filter(|rt| !rt.stop_tx.is_closed()).count()
    }

    /// Drain on the UI thread. Retire closed workers without retaining their channels.
    pub fn poll_events(&mut self) -> Vec<TransportEvent> {
        let mut pending = Vec::new();
        self.active.retain(|_, rt| {
            if let Some(rx) = &mut rt.events {
                while let Ok(event) = rx.try_recv() {
                    pending.push(event);
                }
            }
            if rt.stop_tx.is_closed() {
                if let Ok(text) = rt.status.lock() {
                    pending.push(TransportEvent::Disconnected(text.clone()));
                }
                return false;
            }
            true
        });
        pending
    }

    /// Start an SSH-backed local port forward tunnel (`-L local_host:local_port -> remote_host:remote_port`).
    pub fn start_ssh_tunnel(
        &mut self,
        rt: &Handle,
        tunnel: &StandaloneTunnel,
        mut ssh_params: SshConnectParams,
        on_wake: Arc<dyn Fn() + Send + Sync>,
    ) -> Result<(), String> {
        tunnel.validate()?;
        if self.is_running(&tunnel.id) {
            return Err(format!("隧道「{}」已在运行", tunnel.name));
        }
        ssh_params.local_forwards.clear();
        ssh_params.auto_open_sftp = false;
        let (tx, rx) = tokio::sync::mpsc::channel(crate::TRANSPORT_EVENT_CAPACITY);
        let (stop_tx, mut stop_rx) = watch::channel(false);
        let status = Arc::new(Mutex::new("连接中".into()));
        let status_bg = status.clone();
        let rule = tunnel.to_rule();
        let name = tunnel.name.clone();
        rt.spawn(async move {
            tokio::select! {
                _ = stop_rx.changed() => return,
                result = run_ssh_tunnel(ssh_params, rule, tx, on_wake.clone(), status_bg.clone()) => {
                    if let Err(e) = result {
                        if let Ok(mut text) = status_bg.lock() {
                            *text = format!("隧道「{name}」已断开: {e:#}");
                        }
                    }
                }
            }
            drop(stop_rx);
            on_wake();
        });

        self.active.insert(
            tunnel.id.clone(),
            RunningTunnel {
                stop_tx,
                events: Some(rx),
                status,
            },
        );
        Ok(())
    }

    /// Start a direct TCP loopback forwarder (used for local endpoint testing & validation).
    pub async fn start_tcp_forwarder_for_test(
        &mut self,
        tunnel: &StandaloneTunnel,
    ) -> Result<std::net::SocketAddr, String> {
        tunnel.validate()?;
        let bind_addr = format!("{}:{}", tunnel.local_host.trim(), tunnel.local_port);
        let listener = TcpListener::bind(&bind_addr)
            .await
            .map_err(|e| format!("绑定 {bind_addr} 失败: {e}"))?;
        let bound = listener
            .local_addr()
            .map_err(|e| format!("读取监听地址失败: {e}"))?;
        let (stop_tx, mut stop_rx) = watch::channel(false);
        let target_addr = format!("{}:{}", tunnel.remote_host.trim(), tunnel.remote_port);
        let status = Arc::new(Mutex::new(format!("监听 {bound} -> {target_addr}")));

        tokio::spawn(async move {
            loop {
                tokio::select! {
                    _ = stop_rx.changed() => break,
                    accepted = listener.accept() => {
                        let Ok((mut inbound, _)) = accepted else { break };
                        let dst = target_addr.clone();
                        tokio::spawn(async move {
                            if let Ok(mut outbound) = TcpStream::connect(&dst).await {
                                let _ = copy_bidirectional(&mut inbound, &mut outbound).await;
                            }
                        });
                    }
                }
            }
        });

        self.active.insert(
            tunnel.id.clone(),
            RunningTunnel {
                stop_tx,
                events: None,
                status,
            },
        );
        Ok(bound)
    }

    pub fn stop_tunnel(&mut self, tunnel_id: &str) -> bool {
        if let Some(rt) = self.active.remove(tunnel_id) {
            let _ = rt.stop_tx.send(true);
            true
        } else {
            false
        }
    }

    pub fn stop_all(&mut self) {
        let ids: Vec<String> = self.active.keys().cloned().collect();
        for id in ids {
            self.stop_tunnel(&id);
        }
    }
}

impl Drop for StandaloneTunnelRuntime {
    fn drop(&mut self) {
        self.stop_all();
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use tokio::io::{AsyncReadExt, AsyncWriteExt};

    #[test]
    fn failed_worker_is_retryable_and_reaped() {
        let mut runtime = StandaloneTunnelRuntime::new();
        let (stop_tx, rx) = watch::channel(false);
        let (tx, events) = tokio::sync::mpsc::channel(1);
        let (respond, answer) = tokio::sync::oneshot::channel();
        let challenge = crate::AuthPromptChallenge {
            title: "OTP".into(), instruction: String::new(), questions: vec![], respond,
        };
        assert!(tx.try_send(TransportEvent::AuthPrompt(challenge)).is_ok());
        runtime.active.insert("id".into(), RunningTunnel {
            stop_tx, events: Some(events), status: Arc::new(Mutex::new("failed".into())),
        });
        assert!(runtime.is_running("id"));
        let Some(TransportEvent::AuthPrompt(ch)) = runtime.poll_events().pop() else {
            panic!("authentication challenge lost");
        };
        ch.respond.send(None).unwrap();
        assert!(answer.blocking_recv().unwrap().is_none());
        drop(rx);
        assert!(!runtime.is_running("id"));
        assert_eq!(runtime.active_count(), 0);
        assert!(matches!(runtime.poll_events().pop(), Some(TransportEvent::Disconnected(_))));
        assert!(runtime.active.is_empty());
    }

    #[tokio::test]
    async fn m14_standalone_tunnel_lan_guard_and_cancellable_lifecycle() {
        // 1. Non-loopback bind MUST be rejected unless allow_lan == true
        let mut lan_tun = StandaloneTunnel::new("LAN-Denied", "sess-1", 18080, "127.0.0.1", 80);
        lan_tun.local_host = "0.0.0.0".to_string();
        assert!(lan_tun.validate().is_err());
        lan_tun.allow_lan = true;
        assert!(lan_tun.validate().is_ok());

        // 2. Start a local echo server on an ephemeral loopback port
        let echo_listener = TcpListener::bind("127.0.0.1:0").await.unwrap();
        let echo_port = echo_listener.local_addr().unwrap().port();
        tokio::spawn(async move {
            if let Ok((mut sock, _)) = echo_listener.accept().await {
                let mut buf = [0u8; 64];
                if let Ok(n) = sock.read(&mut buf).await {
                    let _ = sock.write_all(&buf[..n]).await;
                }
            }
        });

        // Pick a free ephemeral local port for the tunnel forwarder
        let probe = TcpListener::bind("127.0.0.1:0").await.unwrap();
        let free_port = probe.local_addr().unwrap().port();
        drop(probe);

        let tun = StandaloneTunnel::new("Echo-Tunnel", "sess-1", free_port, "127.0.0.1", echo_port);
        let mut runtime = StandaloneTunnelRuntime::new();
        let bound = runtime.start_tcp_forwarder_for_test(&tun).await.unwrap();
        assert!(runtime.is_running(&tun.id));
        assert_eq!(runtime.active_count(), 1);

        // 3. Send bytes through tunnel and verify exact roundtrip
        let mut client = TcpStream::connect(bound).await.unwrap();
        client.write_all(b"FOSTerm-M14-Tunnel-OK").await.unwrap();
        let mut reply = vec![0u8; 21];
        client.read_exact(&mut reply).await.unwrap();
        assert_eq!(&reply, b"FOSTerm-M14-Tunnel-OK");
        drop(client);

        // 4. Stop tunnel cleanly and verify state transitions to stopped
        assert!(runtime.stop_tunnel(&tun.id));
        assert!(!runtime.is_running(&tun.id));
        assert_eq!(runtime.active_count(), 0);
    }
}
