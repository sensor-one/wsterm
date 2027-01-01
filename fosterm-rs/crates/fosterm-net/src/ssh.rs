//! Pure Rust async SSHv2 client transport built on `russh` 0.67.
//!
//! Features:
//! - Host key verification (TOFU) keyed by `(host, port)` with SHA-256 fingerprint & key-change interception
//! - Multi-round interactive authentication (Password, Private Key + passphrase prompt, Keyboard-Interactive OTP)
//! - Configurable `$TERM` PTY allocation, dynamic resize, and keepalive
//! - On-demand SFTP subsystem channel (never blocks SSH-only network devices)
//! - Bounded backpressure queues (no silent byte drops, no credentials logged)

use crate::sftp::SftpClientHandle;
use crate::{
    AuthPromptChallenge, AuthPromptQuestion, HostKeyChallenge, HostKeyDecision, TransportCommand,
    TransportEvent, TransportHandle, TRANSPORT_CMD_CAPACITY, TRANSPORT_EVENT_CAPACITY,
};
use anyhow::{anyhow, Context, Result};
use fosterm_core::AuthMethod;
use russh::client::{self, Config, KeyboardInteractiveAuthResponse};
use russh::keys::{load_secret_key, HashAlg, PrivateKeyWithHashAlg, PublicKeyOrCertificate};
use russh::{ChannelMsg, Disconnect};
use russh_sftp::client::SftpSession;
use std::sync::Arc;
use std::time::Duration;
use tokio::sync::{mpsc, oneshot};

#[derive(Clone)]
pub struct SshConnectParams {
    pub host: String,
    pub port: u16,
    pub username: String,
    pub auth_method: AuthMethod,
    pub password: Option<String>,
    pub private_key_path: Option<String>,
    pub passphrase: Option<String>,
    /// Stored SHA-256 fingerprint for `(host, port)` if previously trusted (TOFU baseline).
    pub expected_host_fingerprint: Option<String>,
    pub term_type: String,
    pub keepalive_secs: u64,
    pub cols: u16,
    pub rows: u16,
    pub auto_open_sftp: bool,
}

impl std::fmt::Debug for SshConnectParams {
    fn fmt(&self, f: &mut std::fmt::Formatter<'_>) -> std::fmt::Result {
        // Deliberately redact password & passphrase so credentials can never enter logs.
        f.debug_struct("SshConnectParams")
            .field("host", &self.host)
            .field("port", &self.port)
            .field("username", &self.username)
            .field("auth_method", &self.auth_method)
            .field("has_password", &self.password.is_some())
            .field("private_key_path", &self.private_key_path)
            .field("has_passphrase", &self.passphrase.is_some())
            .field("has_expected_fingerprint", &self.expected_host_fingerprint.is_some())
            .field("term_type", &self.term_type)
            .finish()
    }
}

struct FostermSshHandler {
    host: String,
    port: u16,
    expected_fingerprint: Option<String>,
    ev_tx: mpsc::Sender<TransportEvent>,
    on_wake: Arc<dyn Fn() + Send + Sync>,
}

/// Pure decision helper tested independently of live sockets:
/// - Exact fingerprint match -> `Ok(true)` immediately without prompting.
/// - Unknown or changed fingerprint -> asks UI via `HostKeyVerify` challenge; rejects on `Reject` or dropped channel.
async fn verify_host_key_tofu(
    host: &str,
    port: u16,
    key_type: String,
    fingerprint: String,
    public_key_openssh: String,
    expected_fingerprint: Option<&str>,
    ev_tx: &mpsc::Sender<TransportEvent>,
    on_wake: &Arc<dyn Fn() + Send + Sync>,
) -> bool {
    if let Some(expected) = expected_fingerprint {
        if expected == fingerprint {
            return true;
        }
    }

    let (tx, rx) = oneshot::channel();
    let challenge = HostKeyChallenge {
        host: host.to_string(),
        port,
        key_type,
        fingerprint,
        public_key_openssh,
        previous_fingerprint: expected_fingerprint.map(|s| s.to_string()),
        respond: tx,
    };
    if ev_tx.send(TransportEvent::HostKeyVerify(challenge)).await.is_err() {
        return false;
    }
    on_wake();

    match rx.await {
        Ok(HostKeyDecision::TrustOnce) | Ok(HostKeyDecision::TrustAndSave) => true,
        Ok(HostKeyDecision::Reject) | Err(_) => false,
    }
}

impl client::Handler for FostermSshHandler {
    type Error = russh::Error;

    async fn check_server_key(
        &mut self,
        server_public_key: &PublicKeyOrCertificate,
    ) -> std::result::Result<bool, Self::Error> {
        let pk = server_public_key.public_key();
        let key_type = pk.algorithm().to_string();
        let fingerprint = pk.fingerprint(HashAlg::Sha256).to_string();
        let public_key_openssh = pk.to_openssh().unwrap_or_default();

        let accepted = verify_host_key_tofu(
            &self.host,
            self.port,
            key_type,
            fingerprint,
            public_key_openssh,
            self.expected_fingerprint.as_deref(),
            &self.ev_tx,
            &self.on_wake,
        )
        .await;
        Ok(accepted)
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
            let _ = ev_tx
                .send(TransportEvent::Disconnected(format!("{err:#}")))
                .await;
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
            "正在连接 {}@{}:{}...",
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

    let handler = FostermSshHandler {
        host: params.host.clone(),
        port: params.port,
        expected_fingerprint: params.expected_host_fingerprint.clone(),
        ev_tx: ev_tx.clone(),
        on_wake: on_wake.clone(),
    };

    let mut session = client::connect(
        Arc::new(config),
        (params.host.as_str(), params.port),
        handler,
    )
    .await
    .with_context(|| format!("连接 {}:{} 失败（或主机密钥被拒绝）", params.host, params.port))?;

    authenticate(&mut session, &params, &ev_tx, &on_wake).await?;

    let mut channel = session
        .channel_open_session()
        .await
        .context("打开 SSH 会话通道失败")?;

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
        .context("申请远端 PTY 失败")?;

    channel
        .request_shell(true)
        .await
        .context("启动远端交互式 Shell 失败")?;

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
                        let _ = ev_tx.send(TransportEvent::Disconnected("远端 SSH 会话已关闭".into())).await;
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
                            let _ = ev_tx.send(TransportEvent::Disconnected(format!("SSH 写入失败: {err}"))).await;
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
                .map_err(|_| anyhow!("SFTP 通道打开超时"))??;
            tokio::time::timeout(Duration::from_secs(10), ch.request_subsystem(true, "sftp"))
                .await
                .map_err(|_| anyhow!("SFTP 子系统请求超时"))??;
            let sftp = tokio::time::timeout(
                Duration::from_secs(10),
                SftpSession::new(ch.into_stream()),
            )
            .await
            .map_err(|_| anyhow!("SFTP 握手超时"))??;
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
                        "该设备不支持或未启用 SFTP: {err}"
                    )))
                    .await;
            }
        }
        on_wake();
    });
}

async fn request_auth_answers(
    ev_tx: &mpsc::Sender<TransportEvent>,
    on_wake: &Arc<dyn Fn() + Send + Sync>,
    title: String,
    instruction: String,
    questions: Vec<AuthPromptQuestion>,
) -> Result<Vec<String>> {
    let (tx, rx) = oneshot::channel();
    let challenge = AuthPromptChallenge {
        title,
        instruction,
        questions,
        respond: tx,
    };
    ev_tx
        .send(TransportEvent::AuthPrompt(challenge))
        .await
        .map_err(|_| anyhow!("认证提示通道已关闭"))?;
    on_wake();
    match rx.await {
        Ok(Some(answers)) => Ok(answers),
        Ok(None) | Err(_) => Err(anyhow!("用户取消了 SSH 认证")),
    }
}

async fn authenticate(
    session: &mut client::Handle<FostermSshHandler>,
    params: &SshConnectParams,
    ev_tx: &mpsc::Sender<TransportEvent>,
    on_wake: &Arc<dyn Fn() + Send + Sync>,
) -> Result<()> {
    match params.auth_method {
        AuthMethod::PrivateKey => {
            let key_path = params
                .private_key_path
                .as_deref()
                .filter(|p| !p.trim().is_empty())
                .ok_or_else(|| anyhow!("私钥路径为空"))?;
            let key = match load_secret_key(key_path, params.passphrase.as_deref()) {
                Ok(k) => k,
                Err(_) => {
                    // Encrypted private key needs interactive passphrase prompt.
                    let answers = request_auth_answers(
                        ev_tx,
                        on_wake,
                        format!("SSH 私钥口令 ({}@{})", params.username, params.host),
                        format!("私钥文件: {key_path}"),
                        vec![AuthPromptQuestion {
                            prompt: "私钥口令 (Passphrase):".to_string(),
                            echo: false,
                        }],
                    )
                    .await?;
                    let pass = answers.into_iter().next().unwrap_or_default();
                    load_secret_key(key_path, Some(&pass))
                        .with_context(|| format!("无法解密或加载私钥 '{key_path}'"))?
                }
            };
            let hash_alg = session.best_supported_rsa_hash().await?.flatten();
            let key_with_alg = PrivateKeyWithHashAlg::new(Arc::new(key), hash_alg);
            let res = session
                .authenticate_publickey(&params.username, key_with_alg)
                .await?;
            if res.success() {
                return Ok(());
            }
            Err(anyhow!("远端服务器拒绝了公钥认证"))
        }
        AuthMethod::Password | AuthMethod::KeyboardInteractive => {
            // 1. If an initial password was provided and Password mode is selected, try it once.
            if params.auth_method == AuthMethod::Password {
                if let Some(pwd) = params.password.as_deref().filter(|p| !p.is_empty()) {
                    let res = session.authenticate_password(&params.username, pwd).await?;
                    if res.success() {
                        return Ok(());
                    }
                }
            }

            // 2. Try Keyboard-Interactive with per-question prompts (supports 2FA / OTP / PAM multi-round!).
            let mut kbd = session
                .authenticate_keyboard_interactive_start(&params.username, None)
                .await?;
            let mut used_saved_pwd_once = false;
            for _ in 0..6 {
                match kbd {
                    KeyboardInteractiveAuthResponse::Success => return Ok(()),
                    KeyboardInteractiveAuthResponse::Failure { .. } => break,
                    KeyboardInteractiveAuthResponse::InfoRequest {
                        name,
                        instructions,
                        prompts,
                    } => {
                        if prompts.is_empty() {
                            kbd = session
                                .authenticate_keyboard_interactive_respond(Vec::new())
                                .await?;
                            continue;
                        }
                        // Only auto-supply saved password ONCE for a single password-like prompt;
                        // all subsequent rounds (e.g. OTP / verification code) MUST prompt the user!
                        let is_single_password_prompt = !used_saved_pwd_once
                            && prompts.len() == 1
                            && !prompts[0].echo
                            && prompts[0].prompt.to_ascii_lowercase().contains("password");
                        let answers = if is_single_password_prompt {
                            if let Some(saved) = params.password.as_deref().filter(|p| !p.is_empty()) {
                                used_saved_pwd_once = true;
                                vec![saved.to_string()]
                            } else {
                                request_auth_answers(
                                    ev_tx,
                                    on_wake,
                                    if name.trim().is_empty() {
                                        format!("SSH 交互认证 ({}@{})", params.username, params.host)
                                    } else {
                                        name
                                    },
                                    instructions,
                                    prompts
                                        .into_iter()
                                        .map(|p| AuthPromptQuestion {
                                            prompt: p.prompt,
                                            echo: p.echo,
                                        })
                                        .collect(),
                                )
                                .await?
                            }
                        } else {
                            request_auth_answers(
                                ev_tx,
                                on_wake,
                                if name.trim().is_empty() {
                                    format!("SSH 交互认证 ({}@{})", params.username, params.host)
                                } else {
                                    name
                                },
                                instructions,
                                prompts
                                    .into_iter()
                                    .map(|p| AuthPromptQuestion {
                                        prompt: p.prompt,
                                        echo: p.echo,
                                    })
                                    .collect(),
                            )
                            .await?
                        };
                        kbd = session
                            .authenticate_keyboard_interactive_respond(answers)
                            .await?;
                    }
                }
            }

            // 3. Final interactive password retry if server only allows `password` auth and initial password was missing/wrong.
            let answers = request_auth_answers(
                ev_tx,
                on_wake,
                format!("SSH 密码认证 ({}@{}:{})", params.username, params.host, params.port),
                "请输入登录密码（或点击取消中止连接）".to_string(),
                vec![AuthPromptQuestion {
                    prompt: format!("{}@{} 密码:", params.username, params.host),
                    echo: false,
                }],
            )
            .await?;
            let pwd = answers.into_iter().next().unwrap_or_default();
            let res = session.authenticate_password(&params.username, &pwd).await?;
            if res.success() {
                return Ok(());
            }
            Err(anyhow!("SSH 认证失败（请检查用户名、密码或验证码）"))
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[tokio::test]
    async fn tofu_host_key_accept_reject_and_mismatch_warning() {
        let (tx, mut rx) = mpsc::channel(8);
        let wake: Arc<dyn Fn() + Send + Sync> = Arc::new(|| {});

        // 1. Exact known fingerprint matches immediately without prompting!
        let ok = verify_host_key_tofu(
            "10.0.0.1",
            22,
            "ssh-ed25519".into(),
            "SHA256:trusted123".into(),
            "ssh-ed25519 AAAA".into(),
            Some("SHA256:trusted123"),
            &tx,
            &wake,
        )
        .await;
        assert!(ok);
        assert!(rx.try_recv().is_err());

        // 2. First-time unknown host key -> user rejects -> returns false (aborts before auth!).
        let tx2 = tx.clone();
        let wake2 = wake.clone();
        let jh = tokio::spawn(async move {
            verify_host_key_tofu(
                "10.0.0.2",
                2222,
                "ssh-ed25519".into(),
                "SHA256:firsttime".into(),
                "ssh-ed25519 BBBB".into(),
                None,
                &tx2,
                &wake2,
            )
            .await
        });
        match rx.recv().await.unwrap() {
            TransportEvent::HostKeyVerify(ch) => {
                assert_eq!(ch.host, "10.0.0.2");
                assert_eq!(ch.port, 2222);
                assert_eq!(ch.previous_fingerprint, None);
                let _ = ch.respond.send(HostKeyDecision::Reject);
            }
            _ => panic!("expected HostKeyVerify"),
        }
        assert!(!jh.await.unwrap());

        // 3. Changed host key -> exposes `previous_fingerprint` for MITM warning!
        let tx3 = tx.clone();
        let wake3 = wake.clone();
        let jh3 = tokio::spawn(async move {
            verify_host_key_tofu(
                "10.0.0.1",
                22,
                "ssh-ed25519".into(),
                "SHA256:CHANGED_KEY".into(),
                "ssh-ed25519 CCCC".into(),
                Some("SHA256:trusted123"),
                &tx3,
                &wake3,
            )
            .await
        });
        match rx.recv().await.unwrap() {
            TransportEvent::HostKeyVerify(ch) => {
                assert_eq!(ch.previous_fingerprint.as_deref(), Some("SHA256:trusted123"));
                assert_eq!(ch.fingerprint, "SHA256:CHANGED_KEY");
                let _ = ch.respond.send(HostKeyDecision::TrustAndSave);
            }
            _ => panic!("expected HostKeyVerify"),
        }
        assert!(jh3.await.unwrap());
    }

    #[tokio::test]
    async fn auth_prompt_roundtrip_and_cancel_redacts_secrets_in_debug() {
        let params = SshConnectParams {
            host: "10.0.0.1".into(),
            port: 22,
            username: "ops".into(),
            auth_method: AuthMethod::Password,
            password: Some("SuperSecretPassword999".into()),
            private_key_path: None,
            passphrase: Some("SuperSecretPassphrase888".into()),
            expected_host_fingerprint: None,
            term_type: "xterm-256color".into(),
            keepalive_secs: 30,
            cols: 80,
            rows: 24,
            auto_open_sftp: false,
        };
        let dbg = format!("{params:?}");
        assert!(!dbg.contains("SuperSecretPassword999"));
        assert!(!dbg.contains("SuperSecretPassphrase888"));

        let (tx, mut rx) = mpsc::channel(8);
        let wake: Arc<dyn Fn() + Send + Sync> = Arc::new(|| {});
        let tx2 = tx.clone();
        let wake2 = wake.clone();
        let jh = tokio::spawn(async move {
            request_auth_answers(
                &tx2,
                &wake2,
                "2FA".into(),
                "Enter OTP".into(),
                vec![AuthPromptQuestion {
                    prompt: "Verification code:".into(),
                    echo: true,
                }],
            )
            .await
        });
        match rx.recv().await.unwrap() {
            TransportEvent::AuthPrompt(ch) => {
                assert_eq!(ch.questions.len(), 1);
                assert!(ch.questions[0].echo);
                let _ = ch.respond.send(None); // User cancels
            }
            _ => panic!("expected AuthPrompt"),
        }
        assert!(jh.await.unwrap().is_err());
    }
}
