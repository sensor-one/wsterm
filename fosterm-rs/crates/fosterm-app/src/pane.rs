//! Pane identity, connection epoch, view generation, and per-pane terminal controller.
//!
//! Guarantees:
//! - Every open terminal pane owns a unique monotonic `PaneId` and `ConnectionEpoch`.
//! - Delayed actions (quick-command steps, single-right-click paste timers, async replies)
//!   bind to `(PaneId, ConnectionEpoch)` and are dropped if the target closed or reconnected.
//! - Two panes sharing the same `SessionId` maintain 100% isolated terminal modes, mouse/focus
//!   state, selection, and history buffers.

use crate::logger::SessionLogger;
use crate::tab_strip::TabStatus;
use crate::transfer_queue::SftpTransferQueue;
use fosterm_core::{
    resolve_effective_input_settings, InputSettings, Protocol, SessionConfig,
    SessionInputOverrides,
};
use fosterm_net::sftp::SftpClientHandle;
use fosterm_net::{RemoteDirEntry, TransferProgressUpdate, TransportEvent, TransportHandle};
use fosterm_term::{
    encode_text_for_encoding, GridCell, PaneInputState, SearchMatch, StreamDecoder,
    TerminalEngine, TerminalSnapshot, TextEncoding,
};
use std::sync::atomic::{AtomicBool, Ordering};
use std::sync::Arc;
use tokio::sync::mpsc;
use windows_sys::Win32::Foundation::HWND;

#[derive(Debug, Clone, Copy, PartialEq, Eq, Hash)]
pub struct PaneId(pub u64);

#[derive(Debug, Clone, Copy, PartialEq, Eq, Hash)]
pub struct ConnectionEpoch(pub u64);

#[derive(Debug, Clone, Copy, PartialEq, Eq, Hash)]
pub struct PaneTarget {
    pub pane_id: PaneId,
    pub epoch: ConnectionEpoch,
}

#[derive(Debug, Clone, Copy, Default, PartialEq, Eq)]
pub struct PaneSelection {
    pub anchor: Option<GridCell>,
    pub current: Option<GridCell>,
}

impl PaneSelection {
    pub fn clear(&mut self) {
        self.anchor = None;
        self.current = None;
    }

    pub fn normalized(&self) -> Option<(GridCell, GridCell)> {
        let a = self.anchor?;
        let b = self.current?;
        if a == b {
            return None;
        }
        if (a.row, a.col) <= (b.row, b.col) {
            Some((a, b))
        } else {
            Some((b, a))
        }
    }

    pub fn has_selection(&self) -> bool {
        self.normalized().is_some()
    }

    pub fn extract_text(&self, snap: &TerminalSnapshot) -> Option<String> {
        let (s, e) = self.normalized()?;
        if snap.cells.is_empty() || snap.cols == 0 {
            return None;
        }
        let mut out = String::new();
        for r in s.row..=e.row.min(snap.rows.saturating_sub(1)) {
            let row = &snap.cells[r];
            let c_start = if r == s.row { s.col } else { 0 };
            let c_end = if r == e.row {
                e.col.min(snap.cols.saturating_sub(1))
            } else {
                snap.cols.saturating_sub(1)
            };
            let mut line = String::new();
            for cell in row.iter().take(c_end + 1).skip(c_start) {
                if !cell.wide_spacer {
                    line.push(cell.c);
                }
            }
            out.push_str(line.trim_end());
            if r < e.row {
                out.push_str("\r\n");
            }
        }
        if out.is_empty() {
            None
        } else {
            Some(out)
        }
    }
}

pub enum SftpAsyncMsg {
    DirListed {
        path: String,
        entries: Vec<RemoteDirEntry>,
    },
    OpError(String),
    Progress(TransferProgressUpdate),
}

pub struct TabSftpState {
    pub client: Option<SftpClientHandle>,
    pub current_path: String,
    pub entries: Vec<RemoteDirEntry>,
    pub show_hidden: bool,
    pub busy: bool,
    pub status_line: String,
    pub queue: SftpTransferQueue,
    pub async_tx: mpsc::UnboundedSender<SftpAsyncMsg>,
    pub async_rx: mpsc::UnboundedReceiver<SftpAsyncMsg>,
}

impl TabSftpState {
    pub fn new() -> Self {
        let (tx, rx) = mpsc::unbounded_channel();
        Self {
            client: None,
            current_path: "~".to_string(),
            entries: Vec::new(),
            show_hidden: false,
            busy: false,
            status_line: "按需连接 SFTP (点击「连SFTP」)".to_string(),
            queue: SftpTransferQueue::new(),
            async_tx: tx,
            async_rx: rx,
        }
    }

    pub fn visible_entries(&self) -> Vec<&RemoteDirEntry> {
        self.entries
            .iter()
            .filter(|e| self.show_hidden || !e.name.starts_with('.'))
            .collect()
    }
}

pub struct TerminalPane {
    pub pane_id: PaneId,
    pub epoch: ConnectionEpoch,
    /// Dedicated Win32 `FOSTermCanvas` window owned by this pane (supports side-by-side splits!).
    pub canvas_hwnd: HWND,
    /// Shared cancellation flag flipped to `false` when this connection closes or reconnects,
    /// preventing any in-flight async delayed quick-command step from writing to a stale target.
    pub alive_token: Arc<AtomicBool>,
    /// A new generation on unlock. A previously queued command can never regain permission.
    pub write_token: Arc<AtomicBool>,
    pub session_id: Option<String>,
    /// Launch parameters retained (without plaintext passwords) for Duplicate, Reconnect, and Save-As.
    pub launch_config: SessionConfig,
    pub title: String,
    pub protocol: Protocol,
    pub term_type: String,
    pub status: TabStatus,
    pub status_text: String,
    pub engine: TerminalEngine,
    pub decoder: StreamDecoder,
    pub input: PaneInputState,
    pub input_overrides: SessionInputOverrides,
    pub selection: PaneSelection,
    pub read_only: bool,
    pub logger: Option<SessionLogger>,
    pub paced_paste_cancel: Option<Arc<AtomicBool>>,
    pub search_matches: Vec<SearchMatch>,
    pub active_match: Option<usize>,
    pub transport: Option<TransportHandle>,
    pub event_rx: Option<mpsc::Receiver<TransportEvent>>,
    pub sftp: TabSftpState,
    pub sftp_only_tab: bool,
    pub quick_cmd_group: Option<String>,
    pub last_pty_size: (u16, u16),
}

impl TerminalPane {
    pub fn target(&self) -> PaneTarget {
        PaneTarget {
            pane_id: self.pane_id,
            epoch: self.epoch,
        }
    }

    pub fn matches_target(&self, target: PaneTarget) -> bool {
        self.pane_id == target.pane_id
            && self.epoch == target.epoch
            && self.alive_token.load(Ordering::Acquire)
    }

    pub fn effective_input_settings(&self, global: &InputSettings) -> InputSettings {
        resolve_effective_input_settings(global, &self.input_overrides)
    }

    pub fn send_bytes(&self, bytes: Vec<u8>) {
        if !bytes.is_empty() {
            if let Some(tr) = self.transport.as_ref() {
                if !tr.send_bytes(bytes) {
                    self.report_input_failure();
                }
            }
        }
    }

    fn report_input_failure(&self) {
        if !self.canvas_hwnd.is_null() {
            unsafe {
                use windows_sys::Win32::UI::WindowsAndMessaging::{GetParent, PostMessageW};
                PostMessageW(GetParent(self.canvas_hwnd), crate::app::WM_APP_INPUT_FAILED,
                    self.pane_id.0 as usize, 0);
            }
        }
    }

    /// Send user-originated raw bytes (blocked automatically when pane is read-only).
    pub fn send_user_bytes(&self, bytes: Vec<u8>) -> bool {
        if self.read_only || bytes.is_empty() {
            return false;
        }
        let Some(tr) = &self.transport else { return false };
        if !tr.send_user_bytes(bytes, self.write_token.clone()) {
            self.report_input_failure();
            return false;
        }
        true
    }

    /// Send user-originated UTF-8 text transcoded to this pane's encoding (UTF-8 or GBK),
    /// respecting the read-only lock.
    pub fn send_user_text(&self, text: &str) -> bool {
        if self.read_only || text.is_empty() {
            return false;
        }
        let encoded = encode_text_for_encoding(text, self.decoder.encoding());
        self.send_user_bytes(encoded)
    }

    pub fn encoding(&self) -> TextEncoding {
        self.decoder.encoding()
    }

    pub fn cancel_paced_paste(&mut self) {
        if let Some(flag) = self.paced_paste_cancel.take() {
            flag.store(true, Ordering::Release);
        }
    }

    pub fn set_read_only(&mut self, ro: bool) {
        if self.read_only != ro {
            self.read_only = ro;
            self.write_token.store(false, Ordering::Release);
            self.write_token = Arc::new(AtomicBool::new(!ro && self.alive_token.load(Ordering::Acquire)));
            self.cancel_paced_paste();
        }
    }

    pub fn reset_terminal(&mut self, scrollback: usize, metrics: (u16, u16)) {
        let (cols, rows) = (self.engine.cols(), self.engine.rows());
        self.engine = TerminalEngine::new(cols, rows, scrollback);
        self.engine.set_cell_metrics(metrics.0, metrics.1);
        self.decoder = StreamDecoder::new(TextEncoding::from_name(&self.launch_config.encoding));
        self.input = PaneInputState::new();
        self.search_matches.clear();
        self.active_match = None;
        self.selection.clear();
        self.last_pty_size = (cols as u16, rows as u16);
    }

    pub fn resize_pty_if_changed(&mut self, cols: u16, rows: u16) {
        self.engine.resize(cols as usize, rows as usize);
        if self.last_pty_size != (cols, rows) {
            if let Some(tr) = self.transport.as_ref() {
                if tr.resize(cols, rows) {
                    self.last_pty_size = (cols, rows);
                } else {
                    self.report_input_failure();
                }
            }
        }
    }

    /// Clean shutdown order: invalidate token -> cancel paste/log/SFTP -> close transport.
    pub fn shutdown(&mut self) {
        self.alive_token.store(false, Ordering::Release);
        self.write_token.store(false, Ordering::Release);
        self.cancel_paced_paste();
        if let Some(logger) = self.logger.take() {
            logger.stop();
        }
        let modes = self.engine.mode_snapshot();
        let _ = self.input.on_deactivate_view(&modes);
        self.selection.clear();
        if let Some(tr) = self.transport.take() {
            tr.close();
        }
        self.sftp.queue.cancel_all();
    }
}

/// Pending one-shot right-click paste timer bound strictly to `(PaneTarget, seq)`.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub struct PendingPasteTimer {
    pub target: PaneTarget,
    pub seq: u64,
}

#[cfg(test)]
mod tests {
    use super::*;
    use fosterm_core::TuiRightClickMode;
    use fosterm_term::{InputModifiers, KeyCode, KeyEvent, KeyEventKind, MouseAction, MouseButton, MouseDecision, MouseEvent};

    fn make_test_pane(id: u64, epoch: u64, session_id: &str) -> TerminalPane {
        let mut cfg = SessionConfig::new_ssh(format!("pane-{id}"), "10.0.0.1", 22, "ops");
        cfg.id = session_id.to_string();
        TerminalPane {
            pane_id: PaneId(id),
            epoch: ConnectionEpoch(epoch),
            canvas_hwnd: std::ptr::null_mut(),
            alive_token: Arc::new(AtomicBool::new(true)),
            write_token: Arc::new(AtomicBool::new(true)),
            session_id: Some(session_id.to_string()),
            launch_config: cfg,
            title: format!("pane-{id}"),
            protocol: Protocol::Ssh,
            term_type: "xterm-256color".to_string(),
            status: TabStatus::Connected,
            status_text: String::new(),
            engine: TerminalEngine::new(80, 24, 1000),
            decoder: StreamDecoder::new(TextEncoding::Utf8),
            input: PaneInputState::new(),
            input_overrides: SessionInputOverrides::default(),
            selection: PaneSelection::default(),
            read_only: false,
            logger: None,
            paced_paste_cancel: None,
            search_matches: Vec::new(),
            active_match: None,
            transport: None,
            event_rx: None,
            sftp: TabSftpState::new(),
            sftp_only_tab: false,
            quick_cmd_group: None,
            last_pty_size: (80, 24),
        }
    }

    #[test]
    fn read_only_revokes_old_generation_and_reconnect_resets_tui() {
        let mut p = make_test_pane(1, 1, "host");
        let old = p.write_token.clone();
        p.set_read_only(true);
        p.set_read_only(false);
        assert!(!old.load(Ordering::Acquire));
        assert!(p.write_token.load(Ordering::Acquire));
        p.engine.feed(b"\x1b[?1049h\x1b[?1003h\x1b[?2004h\x1b[");
        assert!(p.engine.mode_snapshot().is_tui_active());
        p.reset_terminal(100, (8, 16));
        assert!(!p.engine.mode_snapshot().is_tui_active());
        assert!(!p.engine.is_bracketed_paste());
        p.shutdown();
        assert!(!p.write_token.load(Ordering::Acquire));
    }

    #[test]
    fn matrix_7_two_panes_sharing_same_session_stay_completely_isolated() {
        let mut pane_a = make_test_pane(1, 1, "shared-session-id");
        let mut pane_b = make_test_pane(2, 1, "shared-session-id");
        let settings = InputSettings::herdr_priority();

        // Pane A enters Herdr (alt screen + 1002 + 1006 + 1004 focus + Kitty flags=1).
        pane_a
            .engine
            .feed(b"\x1b[?1049h\x1b[?1002h\x1b[?1006h\x1b[?1004h\x1b[>1u");

        let modes_a = pane_a.engine.mode_snapshot();
        let modes_b = pane_b.engine.mode_snapshot();
        assert!(modes_a.is_tui_active());
        assert!(!modes_b.is_tui_active());
        assert_eq!(modes_a.kitty_flags, 1);
        assert_eq!(modes_b.kitty_flags, 0);

        // Right-click in Pane A passes through to Herdr; right-click in Pane B pastes locally!
        let cell = GridCell { col: 5, row: 5 };
        let a_down = pane_a.input.mouse.handle_event(
            MouseEvent { action: MouseAction::Down(MouseButton::Right), cell, modifiers: InputModifiers::none() },
            &modes_a,
            &settings,
        );
        assert_eq!(a_down, MouseDecision::SendBytes(b"\x1b[<2;6;6M".to_vec()));

        let b_down = pane_b.input.mouse.handle_event(
            MouseEvent { action: MouseAction::Down(MouseButton::Right), cell, modifiers: InputModifiers::none() },
            &modes_b,
            &settings,
        );
        let b_up = pane_b.input.mouse.handle_event(
            MouseEvent { action: MouseAction::Up(MouseButton::Right), cell, modifiers: InputModifiers::none() },
            &modes_b,
            &settings,
        );
        assert_eq!(b_down, MouseDecision::None);
        assert_eq!(b_up, MouseDecision::LocalPaste);

        // Typing + Enter in Pane A (TUI) produces NO command history; Pane B (shell) records history!
        let (_, cmd_a) = pane_a.input.handle_key(
            KeyEvent { code: KeyCode::Char('l'), modifiers: InputModifiers::none(), kind: KeyEventKind::Press, text: Some('l') },
            &modes_a,
            &settings,
            false,
        );
        let (_, cmd_a_enter) = pane_a.input.handle_key(
            KeyEvent { code: KeyCode::Enter, modifiers: InputModifiers::none(), kind: KeyEventKind::Press, text: None },
            &modes_a,
            &settings,
            false,
        );
        assert_eq!(cmd_a, None);
        assert_eq!(cmd_a_enter, None);

        pane_b.input.record_text_input("ls -la", &modes_b);
        let (_, cmd_b_enter) = pane_b.input.handle_key(
            KeyEvent { code: KeyCode::Enter, modifiers: InputModifiers::none(), kind: KeyEventKind::Press, text: None },
            &modes_b,
            &settings,
            false,
        );
        assert_eq!(cmd_b_enter.as_deref(), Some("ls -la"));

        // Target epoch verification rejects closed/reconnected pane immediately!
        let old_target = pane_a.target();
        assert!(pane_a.matches_target(old_target));
        pane_a.shutdown();
        assert!(!pane_a.matches_target(old_target));

        // Verify per-pane override isolation.
        pane_a.input_overrides.tui_right_click_mode = Some(TuiRightClickMode::SinglePasteDoubleApp);
        assert_eq!(
            pane_a.effective_input_settings(&InputSettings::default()).tui_right_click_mode,
            TuiRightClickMode::SinglePasteDoubleApp
        );
        assert_eq!(
            pane_b.effective_input_settings(&InputSettings::default()).tui_right_click_mode,
            TuiRightClickMode::PasteMiddleMenu
        );
    }
}
