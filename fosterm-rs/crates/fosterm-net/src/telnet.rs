//! Pure Rust async Telnet (RFC 854 / RFC 1073 NAWS / RFC 1091 TTYPE) transport (Task 5.1).

use crate::{
    TransportCommand, TransportEvent, TransportHandle, TRANSPORT_CMD_CAPACITY,
    TRANSPORT_EVENT_CAPACITY,
};
use anyhow::{Context, Result};
use std::sync::Arc;
use tokio::io::{AsyncReadExt, AsyncWriteExt};
use tokio::net::TcpStream;
use tokio::sync::mpsc;

// Telnet IAC command bytes
const IAC: u8 = 255;
const DONT: u8 = 254;
const DO: u8 = 253;
const WONT: u8 = 252;
const WILL: u8 = 251;
const SB: u8 = 250;
const SE: u8 = 240;

// Telnet option codes
const OPT_ECHO: u8 = 1;
const OPT_SGA: u8 = 3;
const OPT_TTYPE: u8 = 24;
const OPT_NAWS: u8 = 31;

#[derive(Debug, Clone)]
pub struct TelnetConnectParams {
    pub host: String,
    pub port: u16,
    pub term_type: String,
    pub cols: u16,
    pub rows: u16,
}

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
enum ParserState {
    Data,
    Iac,
    Negotiate(u8),
    Subneg,
    SubnegIac,
}

/// Streaming Telnet IAC parser & option negotiator.
pub struct TelnetParser {
    state: ParserState,
    subneg_buf: Vec<u8>,
    term_type: String,
    cols: u16,
    rows: u16,
    naws_agreed: bool,
}

impl TelnetParser {
    pub fn new(term_type: String, cols: u16, rows: u16) -> Self {
        Self {
            state: ParserState::Data,
            subneg_buf: Vec::new(),
            term_type,
            cols,
            rows,
            naws_agreed: false,
        }
    }

    pub fn set_window_size(&mut self, cols: u16, rows: u16) -> Option<Vec<u8>> {
        self.cols = cols;
        self.rows = rows;
        if self.naws_agreed {
            Some(build_naws_packet(cols, rows))
        } else {
            None
        }
    }

    /// Feed raw bytes from the TCP socket; returns `(plain_terminal_output, iac_replies_to_send)`.
    pub fn feed(&mut self, chunk: &[u8]) -> (Vec<u8>, Vec<u8>) {
        let mut out = Vec::with_capacity(chunk.len());
        let mut reply = Vec::new();

        for &b in chunk {
            match self.state {
                ParserState::Data => {
                    if b == IAC {
                        self.state = ParserState::Iac;
                    } else {
                        out.push(b);
                    }
                }
                ParserState::Iac => match b {
                    IAC => {
                        out.push(IAC);
                        self.state = ParserState::Data;
                    }
                    DO | DONT | WILL | WONT => {
                        self.state = ParserState::Negotiate(b);
                    }
                    SB => {
                        self.subneg_buf.clear();
                        self.state = ParserState::Subneg;
                    }
                    _ => {
                        self.state = ParserState::Data;
                    }
                },
                ParserState::Negotiate(cmd) => {
                    self.handle_negotiation(cmd, b, &mut reply);
                    self.state = ParserState::Data;
                }
                ParserState::Subneg => {
                    if b == IAC {
                        self.state = ParserState::SubnegIac;
                    } else if self.subneg_buf.len() < 256 {
                        self.subneg_buf.push(b);
                    }
                }
                ParserState::SubnegIac => {
                    if b == SE {
                        self.handle_subneg(&mut reply);
                        self.subneg_buf.clear();
                        self.state = ParserState::Data;
                    } else if b == IAC {
                        if self.subneg_buf.len() < 256 {
                            self.subneg_buf.push(IAC);
                        }
                        self.state = ParserState::Subneg;
                    } else {
                        self.subneg_buf.clear();
                        self.state = ParserState::Data;
                    }
                }
            }
        }
        (out, reply)
    }

    fn handle_negotiation(&mut self, cmd: u8, opt: u8, reply: &mut Vec<u8>) {
        match cmd {
            DO => match opt {
                OPT_NAWS => {
                    self.naws_agreed = true;
                    reply.extend_from_slice(&[IAC, WILL, OPT_NAWS]);
                    reply.extend_from_slice(&build_naws_packet(self.cols, self.rows));
                }
                OPT_TTYPE | OPT_SGA => {
                    reply.extend_from_slice(&[IAC, WILL, opt]);
                }
                _ => {
                    reply.extend_from_slice(&[IAC, WONT, opt]);
                }
            },
            WILL => match opt {
                OPT_ECHO | OPT_SGA => {
                    reply.extend_from_slice(&[IAC, DO, opt]);
                }
                _ => {
                    reply.extend_from_slice(&[IAC, DONT, opt]);
                }
            },
            DONT => {
                if opt == OPT_NAWS {
                    self.naws_agreed = false;
                }
                reply.extend_from_slice(&[IAC, WONT, opt]);
            }
            WONT => {
                reply.extend_from_slice(&[IAC, DONT, opt]);
            }
            _ => {}
        }
    }

    fn handle_subneg(&self, reply: &mut Vec<u8>) {
        // IAC SB TTYPE SEND(1) IAC SE -> IAC SB TTYPE IS(0) <TERM> IAC SE
        if self.subneg_buf.len() >= 2 && self.subneg_buf[0] == OPT_TTYPE && self.subneg_buf[1] == 1 {
            reply.extend_from_slice(&[IAC, SB, OPT_TTYPE, 0]);
            for &b in self.term_type.as_bytes() {
                if b == IAC {
                    reply.push(IAC);
                }
                reply.push(b);
            }
            reply.extend_from_slice(&[IAC, SE]);
        }
    }
}

pub fn build_naws_packet(cols: u16, rows: u16) -> Vec<u8> {
    let mut pkt = vec![IAC, SB, OPT_NAWS];
    for b in [
        (cols >> 8) as u8,
        (cols & 0xFF) as u8,
        (rows >> 8) as u8,
        (rows & 0xFF) as u8,
    ] {
        if b == IAC {
            pkt.push(IAC);
        }
        pkt.push(b);
    }
    pkt.extend_from_slice(&[IAC, SE]);
    pkt
}

/// Escape literal `0xFF` bytes in outbound user payload per RFC 854.
pub fn escape_telnet_outbound(data: &[u8]) -> Vec<u8> {
    if !data.contains(&IAC) {
        return data.to_vec();
    }
    let mut out = Vec::with_capacity(data.len() + 4);
    for &b in data {
        out.push(b);
        if b == IAC {
            out.push(IAC);
        }
    }
    out
}

pub fn spawn_telnet(
    rt: &tokio::runtime::Handle,
    params: TelnetConnectParams,
    on_wake: Arc<dyn Fn() + Send + Sync>,
) -> (TransportHandle, mpsc::Receiver<TransportEvent>) {
    let (ev_tx, ev_rx) = mpsc::channel(TRANSPORT_EVENT_CAPACITY);
    let (cmd_tx, cmd_rx) = mpsc::channel(TRANSPORT_CMD_CAPACITY);

    rt.spawn(async move {
        if let Err(err) = run_telnet(params, ev_tx.clone(), cmd_rx, on_wake.clone()).await {
            let _ = ev_tx
                .send(TransportEvent::Disconnected(format!("{err:#}")))
                .await;
            on_wake();
        }
    });

    (TransportHandle { cmd_tx }, ev_rx)
}

async fn run_telnet(
    params: TelnetConnectParams,
    ev_tx: mpsc::Sender<TransportEvent>,
    mut cmd_rx: mpsc::Receiver<TransportCommand>,
    on_wake: Arc<dyn Fn() + Send + Sync>,
) -> Result<()> {
    let port = if params.port == 0 { 23 } else { params.port };
    let _ = ev_tx
        .send(TransportEvent::Status(format!(
            "正在连接 Telnet {}:{}...",
            params.host, port
        )))
        .await;
    on_wake();

    let mut stream = TcpStream::connect((params.host.as_str(), port))
        .await
        .with_context(|| format!("连接 Telnet {}:{} 失败", params.host, port))?;

    let _ = ev_tx.send(TransportEvent::Connected).await;
    on_wake();

    let mut parser = TelnetParser::new(params.term_type, params.cols, params.rows);
    let mut buf = [0u8; 4096];

    loop {
        tokio::select! {
            read_res = stream.read(&mut buf) => {
                match read_res {
                    Ok(0) => {
                        let _ = ev_tx.send(TransportEvent::Disconnected("远端 Telnet 关闭了连接".into())).await;
                        on_wake();
                        break;
                    }
                    Ok(n) => {
                        let (plain, reply) = parser.feed(&buf[..n]);
                        if !reply.is_empty() {
                            let _ = stream.write_all(&reply).await;
                        }
                        if !plain.is_empty() {
                            if ev_tx.send(TransportEvent::Output(plain)).await.is_err() {
                                break;
                            }
                            on_wake();
                        }
                    }
                    Err(e) => {
                        let _ = ev_tx.send(TransportEvent::Disconnected(format!("Telnet 读取错误: {e}"))).await;
                        on_wake();
                        break;
                    }
                }
            }
            Some(cmd) = cmd_rx.recv() => {
                match cmd {
                    TransportCommand::SendBytes(data) => {
                        let escaped = escape_telnet_outbound(&data);
                        if stream.write_all(&escaped).await.is_err() {
                            break;
                        }
                    }
                    TransportCommand::Resize { cols, rows } => {
                        if let Some(pkt) = parser.set_window_size(cols, rows) {
                            let _ = stream.write_all(&pkt).await;
                        }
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
    fn telnet_negotiates_naws_ttype_and_escapes_iac() {
        let mut p = TelnetParser::new("xterm-256color".into(), 120, 40);
        // Server sends DO NAWS, DO TTYPE, WILL ECHO, SB TTYPE SEND SE, plus literal "OK" + IAC IAC
        let input = [
            IAC, DO, OPT_NAWS,
            IAC, DO, OPT_TTYPE,
            IAC, WILL, OPT_ECHO,
            IAC, SB, OPT_TTYPE, 1, IAC, SE,
            b'O', b'K', IAC, IAC,
        ];
        let (plain, reply) = p.feed(&input);
        assert_eq!(plain, vec![b'O', b'K', IAC]);
        // Must have WILL NAWS + NAWS subneg (120x40), WILL TTYPE, DO ECHO, and TTYPE IS xterm-256color
        assert!(reply.windows(3).any(|w| w == [IAC, WILL, OPT_NAWS]));
        assert!(reply.windows(3).any(|w| w == [IAC, DO, OPT_ECHO]));
        assert!(reply.windows(14).any(|w| w == b"xterm-256color"));
        // Dynamic resize emits NAWS packet once agreed
        let resize_pkt = p.set_window_size(80, 24).unwrap();
        assert_eq!(resize_pkt, vec![IAC, SB, OPT_NAWS, 0, 80, 0, 24, IAC, SE]);
        // Outbound 0xFF is doubled
        assert_eq!(escape_telnet_outbound(&[0x41, IAC, 0x42]), vec![0x41, IAC, IAC, 0x42]);
    }
}
