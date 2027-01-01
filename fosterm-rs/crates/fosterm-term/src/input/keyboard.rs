//! Platform-independent keyboard encoder:
//! - Legacy VT100 / xterm key sequences (DECCKM, Ctrl, Alt, Shift+Tab, arrows, F1-F12)
//! - Kitty Keyboard Protocol (CSI u: disambiguate, report event types, press/repeat/release)
//! - xterm `modifyOtherKeys` (mode 1 & 2, strictly mutually exclusive with Kitty)
//! - DEC 1004 focus reporting (`ESC[I` / `ESC[O]`)

use crate::TerminalModeSnapshot;

/// Normalized modifier flags independent of Win32 / OS representation.
#[derive(Debug, Clone, Copy, Default, PartialEq, Eq, Hash)]
pub struct InputModifiers {
    pub shift: bool,
    pub alt: bool,
    pub ctrl: bool,
}

impl InputModifiers {
    pub const fn none() -> Self {
        Self {
            shift: false,
            alt: false,
            ctrl: false,
        }
    }

    /// Standard xterm / Kitty modifier bitmask (`1 + shift(1) + alt(2) + ctrl(4)`).
    pub const fn xterm_param(self) -> u8 {
        1 + (if self.shift { 1 } else { 0 })
            + (if self.alt { 2 } else { 0 })
            + (if self.ctrl { 4 } else { 0 })
    }

    pub const fn any(self) -> bool {
        self.shift || self.alt || self.ctrl
    }
}

#[derive(Debug, Clone, Copy, PartialEq, Eq, Hash)]
pub enum KeyEventKind {
    Press,
    Repeat,
    Release,
}

#[derive(Debug, Clone, Copy, PartialEq, Eq, Hash)]
pub enum KeyCode {
    Char(char),
    Enter,
    Tab,
    Backspace,
    Escape,
    Up,
    Down,
    Left,
    Right,
    Home,
    End,
    Insert,
    Delete,
    PageUp,
    PageDown,
    F(u8),
}

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub struct KeyEvent {
    pub code: KeyCode,
    pub modifiers: InputModifiers,
    pub kind: KeyEventKind,
    /// Optional shifted/text character associated with this key event (for Kitty text/alt-key).
    pub text: Option<char>,
}

/// Encode focus change (`?1004h`), returning bytes only when focus reporting is active.
pub fn encode_focus_event(focused: bool, modes: &TerminalModeSnapshot) -> Option<Vec<u8>> {
    if !modes.focus_in_out {
        return None;
    }
    Some(if focused {
        b"\x1b[I".to_vec()
    } else {
        b"\x1b[O".to_vec()
    })
}

/// Encode a normalized key event according to the pane's negotiated protocol modes.
///
/// Precedence:
/// 1. Kitty Keyboard Protocol (`modes.kitty_flags != 0`)
/// 2. xterm `modifyOtherKeys` (`modes.modify_other_keys > 0`)
/// 3. Legacy VT100 / xterm encoding
///
/// Never emits both Kitty and `modifyOtherKeys` encodings for the same event.
pub fn encode_key_event(ev: &KeyEvent, modes: &TerminalModeSnapshot) -> Option<Vec<u8>> {
    let kitty = modes.kitty_flags;
    if kitty != 0 {
        return encode_kitty_key(ev, kitty, modes.app_cursor);
    }

    // Legacy and modifyOtherKeys only report press & repeat, never key release.
    if ev.kind == KeyEventKind::Release {
        return None;
    }

    if modes.modify_other_keys > 0 {
        if let Some(bytes) = encode_modify_other_keys(ev, modes.modify_other_keys) {
            return Some(bytes);
        }
    }

    encode_legacy_key(ev, modes.app_cursor)
}

fn encode_kitty_key(ev: &KeyEvent, flags: u8, app_cursor: bool) -> Option<Vec<u8>> {
    let disambiguate = (flags & 0x01) != 0;
    let report_events = (flags & 0x02) != 0;
    let report_all = (flags & 0x08) != 0;

    if ev.kind == KeyEventKind::Release && !report_events {
        return None;
    }

    let event_type_code: Option<u8> = if report_events {
        match ev.kind {
            KeyEventKind::Press => None,
            KeyEventKind::Repeat => Some(2),
            KeyEventKind::Release => Some(3),
        }
    } else {
        None
    };

    let mod_param = ev.modifiers.xterm_param();

    // Helper for CSI <codepoint> [; <mod>[:<ev>]] u
    let format_csi_u = |cp: u32, force_mod: bool| -> Vec<u8> {
        let mut s = format!("\x1b[{cp}");
        if let Some(et) = event_type_code {
            s.push_str(&format!(";{mod_param}:{et}"));
        } else if mod_param > 1 || force_mod {
            s.push_str(&format!(";{mod_param}"));
        }
        s.push('u');
        s.into_bytes()
    };

    // Helper for functional CSI sequences like arrows/Home/End/F1-F4 (`\x1b[1;<mod>[:<ev>]<final>`).
    let format_func_letter = |letter: char, ss3_when_plain: bool| -> Vec<u8> {
        if mod_param == 1 && event_type_code.is_none() {
            if ss3_when_plain {
                return format!("\x1bO{letter}").into_bytes();
            }
            return format!("\x1b[{letter}").into_bytes();
        }
        let mut s = format!("\x1b[1;{mod_param}");
        if let Some(et) = event_type_code {
            s.push_str(&format!(":{et}"));
        }
        s.push(letter);
        s.into_bytes()
    };

    let format_tilde = |num: u8| -> Vec<u8> {
        if mod_param == 1 && event_type_code.is_none() {
            return format!("\x1b[{num}~").into_bytes();
        }
        let mut s = format!("\x1b[{num};{mod_param}");
        if let Some(et) = event_type_code {
            s.push_str(&format!(":{et}"));
        }
        s.push('~');
        s.into_bytes()
    };

    match ev.code {
        KeyCode::Char(c) => {
            let base = c.to_ascii_lowercase();
            let has_ctrl_or_alt = ev.modifiers.ctrl || ev.modifiers.alt;
            if report_all || (disambiguate && has_ctrl_or_alt) || event_type_code.is_some() {
                // In Kitty CSI-u, base key codepoint is lowercase ASCII letter when Ctrl/Alt is held.
                let cp = if has_ctrl_or_alt && c.is_ascii_alphabetic() {
                    base as u32
                } else {
                    c as u32
                };
                return Some(format_csi_u(cp, false));
            }
            if ev.kind == KeyEventKind::Release {
                return None;
            }
            let out_ch = ev.text.unwrap_or(c);
            let mut buf = [0u8; 4];
            Some(out_ch.encode_utf8(&mut buf).as_bytes().to_vec())
        }
        KeyCode::Escape => {
            if disambiguate || report_all || ev.modifiers.any() || event_type_code.is_some() {
                Some(format_csi_u(27, false))
            } else {
                Some(b"\x1b".to_vec())
            }
        }
        KeyCode::Enter => {
            if report_all || ev.modifiers.any() || event_type_code.is_some() {
                Some(format_csi_u(13, false))
            } else {
                Some(b"\r".to_vec())
            }
        }
        KeyCode::Tab => {
            if report_all || ev.modifiers.any() || event_type_code.is_some() {
                Some(format_csi_u(9, false))
            } else {
                Some(b"\t".to_vec())
            }
        }
        KeyCode::Backspace => {
            if report_all || ev.modifiers.any() || event_type_code.is_some() {
                Some(format_csi_u(127, false))
            } else {
                Some(b"\x7f".to_vec())
            }
        }
        KeyCode::Up => Some(format_func_letter('A', app_cursor)),
        KeyCode::Down => Some(format_func_letter('B', app_cursor)),
        KeyCode::Right => Some(format_func_letter('C', app_cursor)),
        KeyCode::Left => Some(format_func_letter('D', app_cursor)),
        KeyCode::Home => Some(format_func_letter('H', app_cursor)),
        KeyCode::End => Some(format_func_letter('F', app_cursor)),
        KeyCode::Insert => Some(format_tilde(2)),
        KeyCode::Delete => Some(format_tilde(3)),
        KeyCode::PageUp => Some(format_tilde(5)),
        KeyCode::PageDown => Some(format_tilde(6)),
        KeyCode::F(1) => Some(format_func_letter('P', true)),
        KeyCode::F(2) => Some(format_func_letter('Q', true)),
        KeyCode::F(3) => Some(format_func_letter('R', true)),
        KeyCode::F(4) => Some(format_func_letter('S', true)),
        KeyCode::F(5) => Some(format_tilde(15)),
        KeyCode::F(6) => Some(format_tilde(17)),
        KeyCode::F(7) => Some(format_tilde(18)),
        KeyCode::F(8) => Some(format_tilde(19)),
        KeyCode::F(9) => Some(format_tilde(20)),
        KeyCode::F(10) => Some(format_tilde(21)),
        KeyCode::F(11) => Some(format_tilde(23)),
        KeyCode::F(12) => Some(format_tilde(24)),
        KeyCode::F(_) => None,
    }
}

fn encode_modify_other_keys(ev: &KeyEvent, mode: u8) -> Option<Vec<u8>> {
    if !ev.modifiers.any() {
        return None;
    }
    let m = ev.modifiers.xterm_param();
    match ev.code {
        KeyCode::Enter if ev.modifiers.shift || ev.modifiers.ctrl || ev.modifiers.alt => {
            Some(format!("\x1b[27;{m};13~").into_bytes())
        }
        KeyCode::Tab if ev.modifiers.ctrl || ev.modifiers.alt => {
            Some(format!("\x1b[27;{m};9~").into_bytes())
        }
        KeyCode::Escape if ev.modifiers.any() => Some(format!("\x1b[27;{m};27~").into_bytes()),
        KeyCode::Backspace if mode >= 2 && ev.modifiers.any() => {
            Some(format!("\x1b[27;{m};127~").into_bytes())
        }
        KeyCode::Char(c) if mode >= 2 && c.is_ascii() && (ev.modifiers.ctrl || ev.modifiers.alt) => {
            let code = if ev.modifiers.shift {
                c.to_ascii_uppercase() as u32
            } else {
                c.to_ascii_lowercase() as u32
            };
            Some(format!("\x1b[27;{m};{code}~").into_bytes())
        }
        _ => None,
    }
}

fn encode_legacy_key(ev: &KeyEvent, app_cursor: bool) -> Option<Vec<u8>> {
    let m = ev.modifiers.xterm_param();
    let csi_letter = |letter: char, ss3: bool| -> Vec<u8> {
        if m > 1 {
            format!("\x1b[1;{m}{letter}").into_bytes()
        } else if ss3 {
            format!("\x1bO{letter}").into_bytes()
        } else {
            format!("\x1b[{letter}").into_bytes()
        }
    };
    let csi_tilde = |n: u8| -> Vec<u8> {
        if m > 1 {
            format!("\x1b[{n};{m}~").into_bytes()
        } else {
            format!("\x1b[{n}~").into_bytes()
        }
    };

    match ev.code {
        KeyCode::Char(c) => {
            if ev.modifiers.ctrl {
                let lower = c.to_ascii_lowercase();
                let ctrl_byte = match lower {
                    'a'..='z' => Some((lower as u8) - b'a' + 1),
                    '@' | ' ' => Some(0x00),
                    '[' => Some(0x1b),
                    '\\' => Some(0x1c),
                    ']' => Some(0x1d),
                    '^' => Some(0x1e),
                    '_' => Some(0x1f),
                    _ => None,
                };
                if let Some(b) = ctrl_byte {
                    if ev.modifiers.alt {
                        return Some(vec![0x1b, b]);
                    }
                    return Some(vec![b]);
                }
            }
            let out_ch = ev.text.unwrap_or(c);
            let mut buf = [0u8; 4];
            let s = out_ch.encode_utf8(&mut buf).as_bytes();
            if ev.modifiers.alt {
                let mut v = Vec::with_capacity(s.len() + 1);
                v.push(0x1b);
                v.extend_from_slice(s);
                return Some(v);
            }
            Some(s.to_vec())
        }
        KeyCode::Enter => {
            if ev.modifiers.alt {
                Some(b"\x1b\r".to_vec())
            } else {
                Some(b"\r".to_vec())
            }
        }
        KeyCode::Tab => {
            if ev.modifiers.shift && !ev.modifiers.ctrl && !ev.modifiers.alt {
                Some(b"\x1b[Z".to_vec())
            } else if ev.modifiers.alt {
                Some(b"\x1b\t".to_vec())
            } else {
                Some(b"\t".to_vec())
            }
        }
        KeyCode::Backspace => {
            if ev.modifiers.ctrl {
                Some(vec![0x08])
            } else if ev.modifiers.alt {
                Some(b"\x1b\x7f".to_vec())
            } else {
                Some(vec![0x7f])
            }
        }
        KeyCode::Escape => Some(b"\x1b".to_vec()),
        KeyCode::Up => Some(csi_letter('A', app_cursor)),
        KeyCode::Down => Some(csi_letter('B', app_cursor)),
        KeyCode::Right => Some(csi_letter('C', app_cursor)),
        KeyCode::Left => Some(csi_letter('D', app_cursor)),
        KeyCode::Home => Some(csi_letter('H', app_cursor)),
        KeyCode::End => Some(csi_letter('F', app_cursor)),
        KeyCode::Insert => Some(csi_tilde(2)),
        KeyCode::Delete => Some(csi_tilde(3)),
        KeyCode::PageUp => Some(csi_tilde(5)),
        KeyCode::PageDown => Some(csi_tilde(6)),
        KeyCode::F(1) => Some(csi_letter('P', true)),
        KeyCode::F(2) => Some(csi_letter('Q', true)),
        KeyCode::F(3) => Some(csi_letter('R', true)),
        KeyCode::F(4) => Some(csi_letter('S', true)),
        KeyCode::F(5) => Some(csi_tilde(15)),
        KeyCode::F(6) => Some(csi_tilde(17)),
        KeyCode::F(7) => Some(csi_tilde(18)),
        KeyCode::F(8) => Some(csi_tilde(19)),
        KeyCode::F(9) => Some(csi_tilde(20)),
        KeyCode::F(10) => Some(csi_tilde(21)),
        KeyCode::F(11) => Some(csi_tilde(23)),
        KeyCode::F(12) => Some(csi_tilde(24)),
        KeyCode::F(_) => None,
    }
}
