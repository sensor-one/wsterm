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
use crate::app::transfer::queue::{QueueItem, SftpTransferQueue};
use fosterm_core::sftp_policy::{ExistingEntry, TransferCandidate};
use fosterm_core::{
    resolve_effective_input_settings, InputSettings, Protocol, SessionConfig,
    SessionInputOverrides,
};
use fosterm_net::sftp::SftpClientHandle;
use fosterm_net::{RemoteDirEntry, TransferProgressUpdate, TransportEvent, TransportHandle};
use fosterm_term::{
    GridCell, PaneInputState, SearchMatch, StreamDecoder,
    TerminalEngine, TerminalSnapshot,
};
use std::collections::HashMap;
use std::path::PathBuf;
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

/// All preflights started between two Cancel All actions share a generation.
/// Dropping its sole sender also invalidates responses already waiting on the UI thread.
pub type Preflight = tokio::sync::watch::Receiver<()>;

pub enum SftpAsyncMsg {
    DirListed {
        path: String,
        entries: Vec<RemoteDirEntry>,
    },
    UploadStatReady {
        batch: Preflight,
        remote_dir: String,
        candidates: Vec<TransferCandidate>,
        existing: HashMap<String, ExistingEntry>,
    },
    DownloadWalkReady {
        batch: Preflight,
        items: Vec<QueueItem>,
        errors: Vec<String>,
    },
    PreflightError(Preflight, String),
    OpError(String),
    Progress(TransferProgressUpdate),
}

pub struct TabSftpState {
    pub client: Option<SftpClientHandle>,
    pub current_path: String,
    pub local_dir: PathBuf,
    pub entries: Vec<RemoteDirEntry>,
    pub show_hidden: bool,
    pub busy: bool,
    pub status_line: String,
    preflights: tokio::sync::watch::Sender<()>,
    pub queue: SftpTransferQueue,
    pub async_tx: mpsc::UnboundedSender<SftpAsyncMsg>,
    pub async_rx: mpsc::UnboundedReceiver<SftpAsyncMsg>,
}

impl TabSftpState {
    pub fn new() -> Self {
        let (tx, rx) = mpsc::unbounded_channel();
        let default_local = std::env::var_os("USERPROFILE")
            .or_else(|| std::env::var_os("HOME"))
            .map(PathBuf::from)
            .unwrap_or_else(|| PathBuf::from("."));
        Self {
            client: None,
            current_path: "~".to_string(),
            local_dir: default_local,
            entries: Vec::new(),
            show_hidden: false,
            busy: false,
            status_line: "按需连接 SFTP (点击「连SFTP」)".to_string(),
            preflights: tokio::sync::watch::channel(()).0,
            queue: SftpTransferQueue::new(),
            async_tx: tx,
            async_rx: rx,
        }
    }

    pub fn preflight(&self) -> Preflight {
        self.preflights.subscribe()
    }

    pub fn is_scanning(&self) -> bool {
        self.preflights.receiver_count() != 0
    }

    pub fn cancel_transfers(&mut self) {
        if self.is_scanning() {
            self.busy = false;
            self.status_line = "已取消传输扫描".into();
        }
        self.preflights = tokio::sync::watch::channel(()).0;
        self.queue.cancel_all();
    }

    /// Retire stale directory responses and isolate old progress events from the next connection.
    pub fn interrupt(&mut self) {
        let mut old = std::mem::replace(self, Self::new());
        old.queue.interrupt();
        self.queue = old.queue;
        self.current_path = old.current_path;
        self.local_dir = old.local_dir;
        self.show_hidden = old.show_hidden;
        if self.queue.failed_count() > 0 {
            self.status_line = "传输中断，重连后选择重试以继续".into();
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
        self.sftp.cancel_transfers();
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
            decoder: StreamDecoder::new(fosterm_term::TextEncoding::Utf8),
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

    #[test]
    fn m9_2_3_herdr_and_shell_split_isolation_exit_recovery_and_revocation() {
        let mut herdr = make_test_pane(10, 1, "herdr-host");
        let mut shell = make_test_pane(11, 1, "shell-host");
        let settings = InputSettings::herdr_priority();

        // Enter Herdr full TUI stack: alt-screen + mouse 1002/1006 + focus 1004 + bracketed paste + Kitty flag 3 (disambiguate + report events)
        herdr
            .engine
            .feed(b"\x1b[?1049h\x1b[?1002h\x1b[?1006h\x1b[?1004h\x1b[?2004h\x1b[>3u");
        let hm = herdr.engine.mode_snapshot();
        let sm = shell.engine.mode_snapshot();
        assert!(hm.is_tui_active());
        assert!(hm.focus_in_out);
        assert!(hm.bracketed_paste);
        assert_eq!(hm.kitty_flags, 3);
        assert!(!sm.is_tui_active());

        // Kitty key Press & Release both encoded in Herdr, while Shell ignores Release
        let (k_press, hist_a) = herdr.input.handle_key(
            KeyEvent {
                code: KeyCode::Char('a'),
                modifiers: InputModifiers::none(),
                kind: KeyEventKind::Press,
                text: Some('a'),
            },
            &hm,
            &settings,
            false,
        );
        let (k_rel, _) = herdr.input.handle_key(
            KeyEvent {
                code: KeyCode::Char('a'),
                modifiers: InputModifiers::none(),
                kind: KeyEventKind::Release,
                text: None,
            },
            &hm,
            &settings,
            false,
        );
        assert!(matches!(k_press, fosterm_term::KeyDecision::SendBytes(_)));
        assert!(
            matches!(k_rel, fosterm_term::KeyDecision::SendBytes(ref b) if String::from_utf8_lossy(b).contains(":3u")),
            "Kitty flag 2 emits release event :3u: {k_rel:?}"
        );
        assert_eq!(hist_a, None, "Herdr TUI input must never enter command history");

        // Shift+LeftClick inside Herdr overrides app mouse tracking to start local selection
        let cell = GridCell { col: 3, row: 2 };
        let shift_sel = herdr.input.mouse.handle_event(
            MouseEvent {
                action: MouseAction::Down(MouseButton::Left),
                cell,
                modifiers: InputModifiers { shift: true, ctrl: false, alt: false },
            },
            &hm,
            &settings,
        );
        assert_eq!(shift_sel, MouseDecision::LocalStartSelection(cell));

        // Exiting Herdr restores clean shell mode (zero residual alt-screen, mouse, Kitty, bracketed paste)
        herdr
            .engine
            .feed(b"\x1b[<u\x1b[?2004l\x1b[?1004l\x1b[?1006l\x1b[?1002l\x1b[?1049l");
        let hm_after = herdr.engine.mode_snapshot();
        assert!(!hm_after.is_tui_active());
        assert_eq!(hm_after.kitty_flags, 0);
        assert!(!hm_after.bracketed_paste);
        assert!(!hm_after.focus_in_out);

        // Revocation check: toggling read-only or shutting down revokes in-flight write tokens
        let inflight_token = shell.write_token.clone();
        assert!(inflight_token.load(Ordering::Acquire));
        shell.set_read_only(true);
        assert!(!inflight_token.load(Ordering::Acquire), "read-only revokes queued write token");
        shell.set_read_only(false);
        assert!(
            !inflight_token.load(Ordering::Acquire),
            "old write token stays permanently revoked even after unlocking read-only"
        );
        assert!(shell.write_token.load(Ordering::Acquire));
    }

    #[test]
    fn m12_sftp_interrupt_discards_stale_off_ui_stat_and_walk_messages() {
        let mut sftp = TabSftpState::new();
        let old_tx = sftp.async_tx.clone();
        let batch = sftp.preflight();
        sftp.local_dir = PathBuf::from("C:\\Downloads");
        // Disconnect/interrupt replaces channel so slow in-flight stat/walk from old link is dropped!
        sftp.interrupt();
        assert_eq!(sftp.local_dir, PathBuf::from("C:\\Downloads"));
        assert!(old_tx
            .send(SftpAsyncMsg::DownloadWalkReady {
                batch,
                items: Vec::new(),
                errors: Vec::new(),
            })
            .is_err());
        assert!(sftp.async_rx.try_recv().is_err());
    }
}

#[test]
fn cancel_invalidates_scans_and_already_queued_replies() {
    let mut sftp = TabSftpState::new();
    let upload = sftp.preflight();
    let download = sftp.preflight();
    assert!(sftp.is_scanning());
    sftp.cancel_transfers();
    assert!(!sftp.is_scanning());
    let next = sftp.preflight();
    assert!(upload.has_changed().is_err() && download.has_changed().is_err());
    assert!(next.has_changed().is_ok());
    sftp.interrupt();
    assert!(next.has_changed().is_err());
}
