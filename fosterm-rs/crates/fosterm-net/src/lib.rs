//! Async transport layer for FOSTerm:
//! - SSHv2 (`russh`)
//! - SFTP (`russh-sftp`) with staged `.part` safe overwrite & EMA-smoothed ETA/speed
//! - Serial port (`serialport`)
//! - Local shell ConPTY/PTY (`portable-pty`)

pub mod local_pty;
pub mod serial;
pub mod sftp;
pub mod ssh;

use chrono::{DateTime, Utc};
use fosterm_core::TransferDirection;
use tokio::sync::mpsc;

/// Events emitted by an active terminal transport (SSH, Serial, or Local PTY).
#[derive(Debug, Clone)]
pub enum TransportEvent {
    Connected,
    Output(Vec<u8>),
    Status(String),
    Disconnected(String),
    /// Emitted once an SSH session is authenticated and ready to open on-demand SFTP channels.
    SftpReady(sftp::SftpClientHandle),
}

/// Commands sent from UI to an active terminal transport.
#[derive(Debug, Clone)]
pub enum TransportCommand {
    SendBytes(Vec<u8>),
    Resize { cols: u16, rows: u16 },
    OpenSftp,
    Close,
}

/// Handle held by a terminal tab to interact with its background transport.
#[derive(Clone)]
pub struct TransportHandle {
    pub cmd_tx: mpsc::UnboundedSender<TransportCommand>,
}

impl TransportHandle {
    pub fn send_bytes(&self, data: Vec<u8>) {
        let _ = self.cmd_tx.send(TransportCommand::SendBytes(data));
    }

    pub fn resize(&self, cols: u16, rows: u16) {
        let _ = self.cmd_tx.send(TransportCommand::Resize { cols, rows });
    }

    pub fn request_sftp(&self) {
        let _ = self.cmd_tx.send(TransportCommand::OpenSftp);
    }

    pub fn close(&self) {
        let _ = self.cmd_tx.send(TransportCommand::Close);
    }
}

/// Remote filesystem entry returned by SFTP `list_dir`.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct RemoteDirEntry {
    pub name: String,
    pub is_dir: bool,
    pub is_symlink: bool,
    pub size: u64,
    pub permissions: u32,
    pub modified: Option<DateTime<Utc>>,
}

/// Live SFTP file transfer progress snapshot.
#[derive(Debug, Clone)]
pub struct TransferProgressUpdate {
    pub task_id: String,
    pub direction: TransferDirection,
    pub file_name: String,
    pub local_path: String,
    pub remote_path: String,
    pub percent: u8,
    pub transferred: u64,
    pub total: Option<u64>,
    pub speed_bps: Option<f64>,
    pub eta_secs: Option<u64>,
    pub finished: bool,
    pub error: Option<String>,
}
