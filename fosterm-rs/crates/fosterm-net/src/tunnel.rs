//! M14: Standalone SSH port-forwarding tunnel lifecycle manager.
//!
//! Manages independent background TCP/SSH tunnels with explicit start/stop cancellation
//! and non-loopback LAN-binding security guards.

use crate::ssh::{spawn_ssh, SshConnectParams};
use crate::{TransportEvent, TransportHandle};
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
    ssh_handle: Option<TransportHandle>,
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
        self.active.contains_key(tunnel_id)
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
        self.active.len()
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
        if self.active.contains_key(&tunnel.id) {
            return Err(format!("隧道「{}」已在运行", tunnel.name));
        }
        ssh_params.local_forwards = vec![tunnel.to_rule()];
        ssh_params.auto_open_sftp = false;

        let (handle, mut ev_rx) = spawn_ssh(rt, ssh_params, on_wake.clone());
        let (stop_tx, mut stop_rx) = watch::channel(false);
        let status = Arc::new(Mutex::new(format!(
            "连接中 ({}:{} -> {}:{})",
            tunnel.local_host, tunnel.local_port, tunnel.remote_host, tunnel.remote_port
        )));
        let status_bg = status.clone();
        let cmd_tx = handle.clone();

        rt.spawn(async move {
            loop {
                tokio::select! {
                    _ = stop_rx.changed() => {
                        cmd_tx.close();
                        if let Ok(mut g) = status_bg.lock() {
                            *g = "已停止".to_string();
                        }
                        break;
                    }
                    ev = ev_rx.recv() => {
                        match ev {
                            Some(TransportEvent::Connected) => {
                                if let Ok(mut g) = status_bg.lock() {
                                    *g = "运行中".to_string();
                                }
                                on_wake();
                            }
                            Some(TransportEvent::Status(msg)) => {
                                if let Ok(mut g) = status_bg.lock() {
                                    *g = msg;
                                }
                                on_wake();
                            }
                            Some(TransportEvent::Disconnected(reason)) => {
                                if let Ok(mut g) = status_bg.lock() {
                                    *g = format!("已断开: {reason}");
                                }
                                on_wake();
                                break;
                            }
                            Some(_) => {}
                            None => break,
                        }
                    }
                }
            }
        });

        self.active.insert(
            tunnel.id.clone(),
            RunningTunnel {
                stop_tx,
                ssh_handle: Some(handle),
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
                ssh_handle: None,
                status,
            },
        );
        Ok(bound)
    }

    pub fn stop_tunnel(&mut self, tunnel_id: &str) -> bool {
        if let Some(rt) = self.active.remove(tunnel_id) {
            let _ = rt.stop_tx.send(true);
            if let Some(h) = rt.ssh_handle {
                h.close();
            }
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
