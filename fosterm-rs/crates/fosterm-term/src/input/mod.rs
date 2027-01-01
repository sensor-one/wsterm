//! Platform-independent terminal input arbitration module.
//!
//! Combines mouse state machine, keyboard/Kitty/modifyOtherKeys encoder, focus reporting,
//! and unified bracketed paste with paired press/release tracking (never emits orphan
//! key-release events for locally consumed shortcuts).

pub mod keyboard;
pub mod mouse;
pub mod paste;

pub use keyboard::{
    encode_focus_event, encode_key_event, InputModifiers, KeyCode, KeyEvent, KeyEventKind,
};
pub use mouse::{
    encode_mouse_report, GridCell, MouseAction, MouseButton, MouseDecision, MouseEvent,
    MouseInputState,
};
pub use paste::encode_paste_bytes;

use crate::TerminalModeSnapshot;
use fosterm_core::InputSettings;
use std::collections::HashSet;

#[derive(Debug, Clone, PartialEq, Eq)]
pub enum KeyDecision {
    None,
    SendBytes(Vec<u8>),
    LocalCopy,
    LocalPaste,
}

/// Per-pane input arbitration state (owned strictly by each pane, never shared across tabs).
#[derive(Debug, Default)]
pub struct PaneInputState {
    pub mouse: MouseInputState,
    /// Tracks whether this pane last reported focused (`ESC[I`) to deduplicate `?1004h`.
    last_reported_focus: Option<bool>,
    /// Keys whose press was consumed locally (e.g., Ctrl+Shift+C copy) so their Release is swallowed.
    locally_consumed_keys: HashSet<KeyCode>,
    /// High surrogate pending UTF-16 pair assembly from Win32 `WM_CHAR`.
    pending_utf16_high: Option<u16>,
    /// Current command-line text buffer for shell history (cleared automatically on TUI/alt-screen).
    input_line_buf: String,
}

impl PaneInputState {
    pub fn new() -> Self {
        Self::default()
    }

    /// Assemble UTF-16 code units from Win32 `WM_CHAR` into complete Unicode `char`s
    /// (supports Emoji and CJK Extension B surrogate pairs without corruption).
    pub fn feed_utf16_unit(&mut self, unit: u16) -> Option<char> {
        if (0xD800..=0xDBFF).contains(&unit) {
            self.pending_utf16_high = Some(unit);
            return None;
        }
        if (0xDC00..=0xDFFF).contains(&unit) {
            if let Some(high) = self.pending_utf16_high.take() {
                let code = 0x10000 + (((high as u32 - 0xD800) << 10) | (unit as u32 - 0xDC00));
                return char::from_u32(code);
            }
            return None;
        }
        self.pending_utf16_high = None;
        char::from_u32(unit as u32)
    }

    /// Clear transient gesture/surrogate/line state on view switch or focus loss.
    /// Returns optional mouse release bytes if a remote button was held while tracking stayed active.
    pub fn on_deactivate_view(&mut self, modes: &TerminalModeSnapshot) -> Vec<u8> {
        self.pending_utf16_high = None;
        self.locally_consumed_keys.clear();
        let mut out = Vec::new();
        if let Some(rel) = self
            .mouse
            .cancel_gestures(modes.mouse_tracking != crate::MouseTrackingMode::None)
        {
            out.extend_from_slice(&rel);
        }
        if let Some(blur) = self.on_focus_change(false, modes) {
            out.extend_from_slice(&blur);
        }
        out
    }

    /// Deduplicated focus transition handler (`?1004h`).
    pub fn on_focus_change(
        &mut self,
        focused: bool,
        modes: &TerminalModeSnapshot,
    ) -> Option<Vec<u8>> {
        if !modes.focus_in_out {
            self.last_reported_focus = Some(focused);
            return None;
        }
        if self.last_reported_focus == Some(focused) {
            return None;
        }
        self.last_reported_focus = Some(focused);
        encode_focus_event(focused, modes)
    }

    /// Arbitrate a normalized keyboard event (local shortcuts vs protocol encoding).
    pub fn handle_key(
        &mut self,
        ev: KeyEvent,
        modes: &TerminalModeSnapshot,
        settings: &InputSettings,
        has_selection: bool,
    ) -> (KeyDecision, Option<String>) {
        // Swallow Release of any key whose Press was consumed locally (prevents orphan Kitty releases!).
        if ev.kind == KeyEventKind::Release && self.locally_consumed_keys.remove(&ev.code) {
            return (KeyDecision::None, None);
        }

        // Local reserved shortcuts:
        // - Ctrl+Shift+C / Ctrl+Insert -> local copy
        // - Ctrl+Shift+V / Shift+Insert -> local paste
        // - Optional Ctrl+V when `ctrl_v_paste_in_tui` is enabled (or not in TUI when user wants)
        if ev.kind != KeyEventKind::Release {
            let is_copy = (ev.modifiers.ctrl
                && ev.modifiers.shift
                && !ev.modifiers.alt
                && matches!(ev.code, KeyCode::Char('c') | KeyCode::Char('C')))
                || (ev.modifiers.ctrl
                    && !ev.modifiers.shift
                    && !ev.modifiers.alt
                    && ev.code == KeyCode::Insert);
            if is_copy {
                if has_selection {
                    self.locally_consumed_keys.insert(ev.code);
                    return (KeyDecision::LocalCopy, None);
                }
                // Even without selection, Ctrl+Shift+C stays local (doesn't accidentally send Ctrl+C SIGINT).
                if ev.modifiers.shift || ev.code == KeyCode::Insert {
                    self.locally_consumed_keys.insert(ev.code);
                    return (KeyDecision::None, None);
                }
            }

            let is_paste = (ev.modifiers.ctrl
                && ev.modifiers.shift
                && !ev.modifiers.alt
                && matches!(ev.code, KeyCode::Char('v') | KeyCode::Char('V')))
                || (ev.modifiers.shift
                    && !ev.modifiers.ctrl
                    && !ev.modifiers.alt
                    && ev.code == KeyCode::Insert)
                || (settings.ctrl_v_paste_in_tui
                    && ev.modifiers.ctrl
                    && !ev.modifiers.shift
                    && !ev.modifiers.alt
                    && matches!(ev.code, KeyCode::Char('v') | KeyCode::Char('V')));
            if is_paste {
                self.locally_consumed_keys.insert(ev.code);
                return (KeyDecision::LocalPaste, None);
            }
        }

        // Track command-line buffer ONLY on normal primary shell (never inside alt-screen or TUI mouse mode!).
        let mut completed_cmd = None;
        if modes.is_tui_active() {
            self.input_line_buf.clear();
        } else if ev.kind != KeyEventKind::Release {
            match ev.code {
                KeyCode::Enter if !ev.modifiers.any() => {
                    let cmd = self.input_line_buf.trim().to_string();
                    self.input_line_buf.clear();
                    if !cmd.is_empty() {
                        completed_cmd = Some(cmd);
                    }
                }
                KeyCode::Backspace => {
                    self.input_line_buf.pop();
                }
                KeyCode::Char('c') | KeyCode::Char('C') if ev.modifiers.ctrl => {
                    self.input_line_buf.clear();
                }
                KeyCode::Char(c) if !ev.modifiers.ctrl && !ev.modifiers.alt => {
                    self.input_line_buf.push(ev.text.unwrap_or(c));
                }
                _ => {}
            }
        }

        match encode_key_event(&ev, modes) {
            Some(bytes) => (KeyDecision::SendBytes(bytes), completed_cmd),
            None => (KeyDecision::None, completed_cmd),
        }
    }

    /// Track committed text (e.g. from IME or plain `WM_CHAR`) for non-TUI command history.
    pub fn record_text_input(&mut self, text: &str, modes: &TerminalModeSnapshot) {
        if modes.is_tui_active() {
            self.input_line_buf.clear();
        } else {
            self.input_line_buf.push_str(text);
        }
    }

    pub fn clear_input_line(&mut self) {
        self.input_line_buf.clear();
    }

    pub fn current_input_prefix(&self) -> &str {
        self.input_line_buf.trim_start()
    }
}
