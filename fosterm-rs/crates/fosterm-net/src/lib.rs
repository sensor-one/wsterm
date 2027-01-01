//! Async transport layer for FOSTerm:
//! - SSHv2 (`russh`)
//! - SFTP (`russh-sftp`) with staged `.part` safe overwrite & EMA-smoothed ETA/speed
//! - Serial port (`serialport`)
//! - Local shell ConPTY/PTY (`portable-pty`)

pub mod local_pty;
pub mod rlogin;
pub mod serial;
pub mod sftp;
pub mod ssh;
pub mod telnet;

use chrono::{DateTime, Utc};
use fosterm_core::TransferDirection;
use tokio::sync::{mpsc, oneshot};

/// User decision returned for an unknown or changed SSH host key.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum HostKeyDecision {
    Reject,
    TrustOnce,
    TrustAndSave,
}

/// Interactive host key verification challenge emitted BEFORE any authentication credentials are sent.
pub struct HostKeyChallenge {
    pub host: String,
    pub port: u16,
    pub key_type: String,
    pub fingerprint: String,
    pub public_key_openssh: String,
    /// Present when this `(host, port)` already had a different saved fingerprint (MITM / rebuild warning!).
    pub previous_fingerprint: Option<String>,
    pub respond: oneshot::Sender<HostKeyDecision>,
}

/// Single prompt question inside a multi-step SSH authentication challenge.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct AuthPromptQuestion {
    pub prompt: String,
    pub echo: bool,
}

/// Interactive authentication challenge (password, passphrase, or multi-round keyboard-interactive OTP).
pub struct AuthPromptChallenge {
    pub title: String,
    pub instruction: String,
    pub questions: Vec<AuthPromptQuestion>,
    /// Send `Some(answers)` (matching `questions.len()`) to continue, or `None` to cancel login.
    pub respond: oneshot::Sender<Option<Vec<String>>>,
}

/// Events emitted by an active terminal transport (SSH, Serial, or Local PTY).
pub enum TransportEvent {
    Connected,
    Output(Vec<u8>),
    Status(String),
    Disconnected(String),
    /// Emitted once an SSH session is authenticated and ready to open on-demand SFTP channels.
    SftpReady(sftp::SftpClientHandle),
    /// Host key verification required before proceeding with authentication.
    HostKeyVerify(HostKeyChallenge),
    /// Interactive authentication prompt (never logged, answered per question).
    AuthPrompt(AuthPromptChallenge),
}

/// Commands sent from UI to an active terminal transport.
#[derive(Debug, Clone)]
pub enum TransportCommand {
    SendBytes(Vec<u8>),
    Resize { cols: u16, rows: u16 },
    OpenSftp,
    Close,
}

/// Bounded capacity for background-to-UI transport events (applies natural backpressure
/// on high-throughput logs without dropping terminal bytes or flooding the Win32 message queue).
pub const TRANSPORT_EVENT_CAPACITY: usize = 512;

/// Bounded capacity for UI-to-transport commands.
pub const TRANSPORT_CMD_CAPACITY: usize = 1024;

/// Handle held by a terminal tab to interact with its background transport.
#[derive(Clone)]
pub struct TransportHandle {
    pub cmd_tx: mpsc::Sender<TransportCommand>,
}

impl TransportHandle {
    pub fn send_bytes(&self, data: Vec<u8>) {
        if data.is_empty() {
            return;
        }
        let _ = self.cmd_tx.try_send(TransportCommand::SendBytes(data));
    }

    pub async fn send_bytes_async(&self, data: Vec<u8>) -> bool {
        if data.is_empty() {
            return true;
        }
        self.cmd_tx.send(TransportCommand::SendBytes(data)).await.is_ok()
    }

    pub fn resize(&self, cols: u16, rows: u16) {
        let _ = self.cmd_tx.try_send(TransportCommand::Resize { cols, rows });
    }

    pub fn request_sftp(&self) {
        let _ = self.cmd_tx.try_send(TransportCommand::OpenSftp);
    }

    pub fn close(&self) {
        let _ = self.cmd_tx.try_send(TransportCommand::Close);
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
