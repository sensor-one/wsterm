//! Pure Rust async SSHv2 client transport built on `russh` 0.67.
//!
//! Supports:
//! - Password, Private Key (with optional passphrase), and Keyboard-Interactive auth
//! - Configurable `$TERM` PTY allocation and dynamic window resize
//! - Configurable keepalive interval
//! - On-demand SFTP subsystem channel (never blocks SSH-only network devices)

use crate::sftp::SftpClientHandle;
use crate::{
    TransportCommand, TransportEvent, TransportHandle, TRANSPORT_CMD_CAPACITY,
    TRANSPORT_EVENT_CAPACITY,
};
use anyhow::{anyhow, Context, Result};
use fosterm_core::AuthMethod;
use russh::client::{self, Config, KeyboardInteractiveAuthResponse};
use russh::keys::{load_secret_key, PrivateKeyWithHashAlg, PublicKeyOrCertificate};
use russh::{ChannelMsg, Disconnect};
use russh_sftp::client::SftpSession;
use std::sync::Arc;
use std::time::Duration;
use tokio::sync::mpsc;

#[derive(Debug, Clone)]
pub struct SshConnectParams {
    pub host: String,
    pub port: u16,
    pub username: String,
    pub auth_method: AuthMethod,
    pub password: Option<String>,
    pub private_key_path: Option<String>,
    pub passphrase: Option<String>,
    pub term_type: String,
    pub keepalive_secs: u64,
    pub cols: u16,
    pub rows: u16,
    pub auto_open_sftp: bool,
}

struct FostermSshHandler;

impl client::Handler for FostermSshHandler {
    type Error = russh::Error;

    async fn check_server_key(
        &mut self,
        _server_public_key: &PublicKeyOrCertificate,
    ) -> std::result::Result<bool, Self::Error> {
        // Host key trust (TOFU known_hosts UI can be layered here cleanly).
        Ok(true)
    }
}

pub fn spawn_ssh(
    rt: &tokio::runtime::Handle,
    params: SshConnectParams,
    on_wake: Arc<dyn Fn() + Send + Sync>,
) -> (TransportHandle, mpsc::Receiver<TransportEvent>) {
    let (ev_tx, ev_rx) = mpsc::channel(TRANSPORT_EVENT_CAPACITY);
    let (cmd_tx, cmd_rx) = mpsc::channel(TRANSPORT_CMD_CAPACITY);

    rt.spawn(async move {
        if let Err(err) = run_ssh_session(params, ev_tx.clone(), cmd_rx, on_wake.clone()).await {
            let _ = ev_tx.send(TransportEvent::Disconnected(format!("{err:#}"))).await;
            on_wake();
        }
    });

    (TransportHandle { cmd_tx }, ev_rx)
}

async fn run_ssh_session(
    params: SshConnectParams,
    ev_tx: mpsc::Sender<TransportEvent>,
    mut cmd_rx: mpsc::Receiver<TransportCommand>,
    on_wake: Arc<dyn Fn() + Send + Sync>,
) -> Result<()> {
    let _ = ev_tx
        .send(TransportEvent::Status(format!(
            "Connecting to {}@{}:{}...",
            params.username, params.host, params.port
        )))
        .await;
    on_wake();

    let mut config = Config::default();
    if params.keepalive_secs > 0 {
        config.keepalive_interval = Some(Duration::from_secs(params.keepalive_secs));
        config.keepalive_max = 3;
    }
    config.inactivity_timeout = None;

    let mut session = client::connect(
        Arc::new(config),
        (params.host.as_str(), params.port),
        FostermSshHandler,
    )
    .await
    .with_context(|| format!("failed to connect to {}:{}", params.host, params.port))?;

    authenticate(&mut session, &params).await?;

    let mut channel = session
        .channel_open_session()
        .await
        .context("failed to open SSH session channel")?;

    channel
        .request_pty(
            true,
            &params.term_type,
            params.cols.max(2) as u32,
            params.rows.max(1) as u32,
            0,
            0,
            &[],
        )
        .await
        .context("failed to allocate remote PTY")?;

    channel
        .request_shell(true)
        .await
        .context("failed to start remote interactive shell")?;

    let _ = ev_tx.send(TransportEvent::Connected).await;
    on_wake();

    let session = Arc::new(session);

    if params.auto_open_sftp {
        spawn_on_demand_sftp(session.clone(), ev_tx.clone(), on_wake.clone());
    }

    loop {
        tokio::select! {
            msg = channel.wait() => {
                match msg {
                    Some(ChannelMsg::Data { data }) => {
                        if ev_tx.send(TransportEvent::Output(data.to_vec())).await.is_err() {
                            break;
                        }
                        on_wake();
                    }
                    Some(ChannelMsg::ExtendedData { data, .. }) => {
                        if ev_tx.send(TransportEvent::Output(data.to_vec())).await.is_err() {
                            break;
                        }
                        on_wake();
                    }
                    Some(ChannelMsg::Eof) | Some(ChannelMsg::Close) | None => {
                        let _ = ev_tx.send(TransportEvent::Disconnected("Remote SSH session closed".into())).await;
                        on_wake();
                        break;
                    }
                    _ => {}
                }
            }
            cmd = cmd_rx.recv() => {
                match cmd {
                    Some(TransportCommand::SendBytes(data)) => {
                        if let Err(err) = channel.data(&data[..]).await {
                            let _ = ev_tx.send(TransportEvent::Disconnected(format!("SSH write failed: {err}"))).await;
                            on_wake();
                            break;
                        }
                    }
                    Some(TransportCommand::Resize { cols, rows }) => {
                        let _ = channel.window_change(cols.max(2) as u32, rows.max(1) as u32, 0, 0).await;
                    }
                    Some(TransportCommand::OpenSftp) => {
                        spawn_on_demand_sftp(session.clone(), ev_tx.clone(), on_wake.clone());
                    }
                    Some(TransportCommand::Close) | None => {
                        let _ = channel.eof().await;
                        let _ = session.disconnect(Disconnect::ByApplication, "closed by user", "en").await;
                        break;
                    }
                }
            }
        }
    }

    Ok(())
}

fn spawn_on_demand_sftp(
    session: Arc<client::Handle<FostermSshHandler>>,
    ev_tx: mpsc::Sender<TransportEvent>,
    on_wake: Arc<dyn Fn() + Send + Sync>,
) {
    tokio::spawn(async move {
        let open_res: Result<SftpClientHandle> = async {
            let ch = tokio::time::timeout(Duration::from_secs(10), session.channel_open_session())
                .await
                .map_err(|_| anyhow!("SFTP channel open timed out"))??;
            tokio::time::timeout(Duration::from_secs(10), ch.request_subsystem(true, "sftp"))
                .await
                .map_err(|_| anyhow!("SFTP subsystem request timed out"))??;
            let sftp = tokio::time::timeout(
                Duration::from_secs(10),
                SftpSession::new(ch.into_stream()),
            )
            .await
            .map_err(|_| anyhow!("SFTP handshake timed out"))??;
            Ok(SftpClientHandle::new(sftp))
        }
        .await;

        match open_res {
            Ok(handle) => {
                let _ = ev_tx.send(TransportEvent::SftpReady(handle)).await;
            }
            Err(err) => {
                let _ = ev_tx
                    .send(TransportEvent::Status(format!(
                        "SFTP unavailable on this device: {err}"
                    )))
                    .await;
            }
        }
        on_wake();
    });
}

async fn authenticate(
    session: &mut client::Handle<FostermSshHandler>,
    params: &SshConnectParams,
) -> Result<()> {
    match params.auth_method {
        AuthMethod::PrivateKey => {
            let key_path = params
                .private_key_path
                .as_deref()
                .filter(|p| !p.trim().is_empty())
                .ok_or_else(|| anyhow!("private key path is empty"))?;
            let key = load_secret_key(key_path, params.passphrase.as_deref())
                .with_context(|| format!("failed to load private key '{key_path}'"))?;
            let hash_alg = session.best_supported_rsa_hash().await?.flatten();
            let key_with_alg = PrivateKeyWithHashAlg::new(Arc::new(key), hash_alg);
            let res = session
                .authenticate_publickey(&params.username, key_with_alg)
                .await?;
            if res.success() {
                return Ok(());
            }
            Err(anyhow!("public key authentication rejected by server"))
        }
        AuthMethod::Password | AuthMethod::KeyboardInteractive => {
            let pwd = params.password.as_deref().unwrap_or("");
            if params.auth_method == AuthMethod::Password {
                let res = session
                    .authenticate_password(&params.username, pwd)
                    .await?;
                if res.success() {
                    return Ok(());
                }
            }
            // Fallback to keyboard-interactive (common on PAM / Cisco / Huawei devices).
            let mut kbd = session
                .authenticate_keyboard_interactive_start(&params.username, None)
                .await?;
            for _ in 0..4 {
                match kbd {
                    KeyboardInteractiveAuthResponse::Success => return Ok(()),
                    KeyboardInteractiveAuthResponse::Failure { .. } => {
                        return Err(anyhow!("SSH authentication failed (check username/password)"));
                    }
                    KeyboardInteractiveAuthResponse::InfoRequest { prompts, .. } => {
                        let answers = prompts.iter().map(|_| pwd.to_string()).collect();
                        kbd = session
                            .authenticate_keyboard_interactive_respond(answers)
                            .await?;
                    }
                }
            }
            Err(anyhow!("SSH keyboard-interactive authentication did not complete"))
        }
    }
}
