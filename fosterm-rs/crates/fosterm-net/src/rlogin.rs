//! Pure Rust async RLogin (RFC 1282) client transport (Task 5.1).

use crate::{
    TransportCommand, TransportEvent, TransportHandle, TRANSPORT_CMD_CAPACITY,
    TRANSPORT_EVENT_CAPACITY,
};
use anyhow::{Context, Result};
use std::sync::Arc;
use tokio::io::{AsyncReadExt, AsyncWriteExt};
use tokio::net::TcpStream;
use tokio::sync::mpsc;

#[derive(Debug, Clone)]
pub struct RLoginConnectParams {
    pub host: String,
    pub port: u16,
    pub local_user: String,
    pub remote_user: String,
    pub term_type: String,
    pub cols: u16,
    pub rows: u16,
}

/// Build the RFC 1282 startup handshake packet:
/// `\0 <local_user> \0 <remote_user> \0 <term_type>/38400 \0`
pub fn build_rlogin_handshake(local_user: &str, remote_user: &str, term_type: &str) -> Vec<u8> {
    let lu = if local_user.trim().is_empty() { "root" } else { local_user.trim() };
    let ru = if remote_user.trim().is_empty() { lu } else { remote_user.trim() };
    let tt = if term_type.trim().is_empty() { "xterm-256color" } else { term_type.trim() };
    let mut out = Vec::with_capacity(lu.len() + ru.len() + tt.len() + 12);
    out.push(0);
    out.extend_from_slice(lu.as_bytes());
    out.push(0);
    out.extend_from_slice(ru.as_bytes());
    out.push(0);
    out.extend_from_slice(tt.as_bytes());
    out.extend_from_slice(b"/38400");
    out.push(0);
    out
}

/// Build RFC 1282 in-band window-size packet (`0xFF 0xFF 's' 's' rows cols xpixel ypixel`).
pub fn build_rlogin_window_size(cols: u16, rows: u16) -> [u8; 12] {
    let r = rows.to_be_bytes();
    let c = cols.to_be_bytes();
    [0xFF, 0xFF, b's', b's', r[0], r[1], c[0], c[1], 0, 0, 0, 0]
}

pub fn spawn_rlogin(
    rt: &tokio::runtime::Handle,
    params: RLoginConnectParams,
    on_wake: Arc<dyn Fn() + Send + Sync>,
) -> (TransportHandle, mpsc::Receiver<TransportEvent>) {
    let (ev_tx, ev_rx) = mpsc::channel(TRANSPORT_EVENT_CAPACITY);
    let (cmd_tx, cmd_rx) = mpsc::channel(TRANSPORT_CMD_CAPACITY);

    rt.spawn(async move {
        if let Err(err) = run_rlogin(params, ev_tx.clone(), cmd_rx, on_wake.clone()).await {
            let _ = ev_tx
                .send(TransportEvent::Disconnected(format!("{err:#}")))
                .await;
            on_wake();
        }
    });

    (TransportHandle { cmd_tx }, ev_rx)
}

async fn run_rlogin(
    params: RLoginConnectParams,
    ev_tx: mpsc::Sender<TransportEvent>,
    mut cmd_rx: mpsc::Receiver<TransportCommand>,
    on_wake: Arc<dyn Fn() + Send + Sync>,
) -> Result<()> {
    let port = if params.port == 0 { 513 } else { params.port };
    let _ = ev_tx
        .send(TransportEvent::Status(format!(
            "正在连接 RLogin {}@{}:{}...",
            params.remote_user, params.host, port
        )))
        .await;
    on_wake();

    let mut stream = TcpStream::connect((params.host.as_str(), port))
        .await
        .with_context(|| format!("连接 RLogin {}:{} 失败", params.host, port))?;

    let hs = build_rlogin_handshake(&params.local_user, &params.remote_user, &params.term_type);
    stream.write_all(&hs).await.context("发送 RLogin 握手包失败")?;

    // Server replies with a single 0x00 acknowledgement byte (some servers send text on error).
    let mut ack = [0u8; 1];
    stream.read_exact(&mut ack).await.context("读取 RLogin 握手响应失败")?;
    let _ = ev_tx.send(TransportEvent::Connected).await;
    if ack[0] != 0 {
        let _ = ev_tx.send(TransportEvent::Output(ack.to_vec())).await;
    }
    let _ = stream
        .write_all(&build_rlogin_window_size(params.cols, params.rows))
        .await;
    on_wake();

    let mut buf = [0u8; 4096];
    loop {
        tokio::select! {
            read_res = stream.read(&mut buf) => {
                match read_res {
                    Ok(0) => {
                        let _ = ev_tx.send(TransportEvent::Disconnected("远端 RLogin 关闭了连接".into())).await;
                        on_wake();
                        break;
                    }
                    Ok(n) => {
                        if ev_tx.send(TransportEvent::Output(buf[..n].to_vec())).await.is_err() {
                            break;
                        }
                        on_wake();
                    }
                    Err(e) => {
                        let _ = ev_tx.send(TransportEvent::Disconnected(format!("RLogin 读取错误: {e}"))).await;
                        on_wake();
                        break;
                    }
                }
            }
            Some(cmd) = cmd_rx.recv() => {
                match cmd {
                    TransportCommand::SendBytes(data) => {
                        if stream.write_all(&data).await.is_err() {
                            break;
                        }
                    }
                    TransportCommand::Resize { cols, rows } => {
                        let _ = stream.write_all(&build_rlogin_window_size(cols, rows)).await;
                    }
                    TransportCommand::OpenSftp => {}
                    TransportCommand::Close => {
                        let _ = stream.shutdown().await;
                        break;
                    }
                }
            }
        }
    }

    Ok(())
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn rlogin_handshake_and_window_size_match_rfc1282() {
        let hs = build_rlogin_handshake("ops", "admin", "vt100");
        assert_eq!(hs, b"\0ops\0admin\0vt100/38400\0");
        let ws = build_rlogin_window_size(120, 40);
        assert_eq!(ws, [0xFF, 0xFF, b's', b's', 0, 40, 0, 120, 0, 0, 0, 0]);
    }
}
