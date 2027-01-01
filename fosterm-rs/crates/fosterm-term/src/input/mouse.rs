//! Platform-independent mouse arbitration state machine & SGR/X10/UTF-8 protocol encoder.
//!
//! Handles:
//! - DEC 1000 (click), 1002 (drag/cell-motion), 1003 (any-motion) tracking
//! - DEC 1006 (SGR) primary encoding with legacy X10 / UTF-8 fallback
//! - DEC 1007 (`ALTERNATE_SCROLL`) wheel-to-arrow translation on alt-screen when tracking is off
//! - Three TUI right-click strategies (`paste_middle_menu`, `app_passthrough`, `single_paste_double_app`)
//! - `Shift` override for guaranteed local selection / local menu / local scroll
//! - Deferred press/release pairing, modifier stability after press, and safe release on blur/switch

use crate::input::keyboard::InputModifiers;
use crate::{MouseEncoding, MouseTrackingMode, TerminalModeSnapshot};
use fosterm_core::{InputSettings, TuiRightClickMode};

#[derive(Debug, Clone, Copy, PartialEq, Eq, Hash)]
pub enum MouseButton {
    Left,
    Middle,
    Right,
}

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub struct GridCell {
    /// 0-based column index.
    pub col: usize,
    /// 0-based visible row index.
    pub row: usize,
}

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum MouseAction {
    Down(MouseButton),
    DoubleClick(MouseButton),
    Move,
    Up(MouseButton),
    /// Vertical wheel delta in standard Windows notches (`120` = 1 notch up, `-120` = 1 notch down).
    Wheel(i32),
}

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub struct MouseEvent {
    pub action: MouseAction,
    pub cell: GridCell,
    pub modifiers: InputModifiers,
}

/// High-level decision emitted by the mouse state machine.
#[derive(Debug, Clone, PartialEq, Eq)]
pub enum MouseDecision {
    None,
    SendBytes(Vec<u8>),
    LocalStartSelection(GridCell),
    LocalUpdateSelection(GridCell),
    LocalEndSelection,
    LocalPaste,
    LocalContextMenu(GridCell),
    LocalScroll(i32),
    /// Schedule a single-shot paste timer (for `SinglePasteDoubleApp`), returning a unique seq.
    ScheduleRightClickPaste { seq: u64, delay_ms: u64 },
}

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
enum LeftGesture {
    Idle,
    /// In 1000 click mode, left press is held until release or drag threshold.
    Pending1000Click {
        down_cell: GridCell,
        down_mods: InputModifiers,
        encoding: MouseEncoding,
    },
    /// Active remote left-button press (1002 / 1003).
    RemoteHeld {
        last_cell: GridCell,
        down_mods: InputModifiers,
        encoding: MouseEncoding,
    },
    LocalSelecting,
}

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
enum NonLeftGesture {
    Idle,
    /// Active remote press for Middle (1) or Right (2), preserving locked button code & modifiers.
    RemoteHeld {
        physical: MouseButton,
        report_button: u8,
        down_mods: InputModifiers,
        last_cell: GridCell,
        encoding: MouseEncoding,
    },
    LocalPendingPaste(MouseButton),
    LocalContextMenu(MouseButton),
    WaitingDoubleRightClick,
}

#[derive(Debug, Default)]
pub struct MouseInputState {
    left: LeftGesture,
    other: NonLeftGesture,
    last_hover_cell: Option<GridCell>,
    wheel_accum: i32,
    pending_paste_timer_seq: Option<u64>,
    next_timer_seq: u64,
}

impl Default for LeftGesture {
    fn default() -> Self {
        Self::Idle
    }
}

impl Default for NonLeftGesture {
    fn default() -> Self {
        Self::Idle
    }
}

impl MouseInputState {
    pub fn new() -> Self {
        Self::default()
    }

    /// Returns true if a local or remote mouse button gesture is currently active.
    pub fn is_capturing(&self) -> bool {
        !matches!(self.left, LeftGesture::Idle)
            || matches!(self.other, NonLeftGesture::RemoteHeld { .. })
    }

    /// Cancel any pending timers/gestures on tab switch, capture loss, or focus loss.
    /// If a remote button was held AND `still_tracking` is true, returns the synthetic release
    /// bytes so the TUI app never gets stuck with a pressed mouse button.
    pub fn cancel_gestures(&mut self, still_tracking: bool) -> Option<Vec<u8>> {
        self.pending_paste_timer_seq = None;
        self.last_hover_cell = None;
        self.wheel_accum = 0;

        let mut release_bytes = Vec::new();
        if let LeftGesture::RemoteHeld {
            last_cell,
            down_mods,
            encoding,
        } = self.left
        {
            if still_tracking {
                release_bytes.extend_from_slice(&encode_mouse_report(
                    0,
                    last_cell,
                    down_mods,
                    false,
                    encoding,
                ));
            }
        }
        self.left = LeftGesture::Idle;

        if let NonLeftGesture::RemoteHeld {
            report_button,
            down_mods,
            last_cell,
            encoding,
            ..
        } = self.other
        {
            if still_tracking {
                release_bytes.extend_from_slice(&encode_mouse_report(
                    report_button,
                    last_cell,
                    down_mods,
                    false,
                    encoding,
                ));
            }
        }
        self.other = NonLeftGesture::Idle;

        if release_bytes.is_empty() {
            None
        } else {
            Some(release_bytes)
        }
    }

    /// Fired when the `SinglePasteDoubleApp` 220ms timer expires.
    /// Returns `MouseDecision::LocalPaste` ONLY if `seq` matches the still-pending timer.
    pub fn on_right_click_timer(&mut self, seq: u64) -> MouseDecision {
        if self.pending_paste_timer_seq == Some(seq) {
            self.pending_paste_timer_seq = None;
            if matches!(self.other, NonLeftGesture::WaitingDoubleRightClick) {
                self.other = NonLeftGesture::Idle;
            }
            MouseDecision::LocalPaste
        } else {
            MouseDecision::None
        }
    }

    /// Process a normalized mouse event and return a single unambiguous decision.
    pub fn handle_event(
        &mut self,
        ev: MouseEvent,
        modes: &TerminalModeSnapshot,
        settings: &InputSettings,
    ) -> MouseDecision {
        let tracking = modes.mouse_tracking;
        let encoding = modes.mouse_encoding;

        match ev.action {
            MouseAction::Wheel(delta) => self.handle_wheel(delta, ev.cell, ev.modifiers, modes, settings),

            MouseAction::Down(MouseButton::Left) => {
                // Any click cancels pending right-click single-paste timer.
                self.pending_paste_timer_seq = None;
                if ev.modifiers.shift || tracking == MouseTrackingMode::None {
                    self.left = LeftGesture::LocalSelecting;
                    return MouseDecision::LocalStartSelection(ev.cell);
                }
                match tracking {
                    MouseTrackingMode::Click1000 => {
                        // Hold until release or drag threshold (preserves local text selection).
                        self.left = LeftGesture::Pending1000Click {
                            down_cell: ev.cell,
                            down_mods: ev.modifiers,
                            encoding,
                        };
                        MouseDecision::None
                    }
                    MouseTrackingMode::Drag1002 | MouseTrackingMode::Any1003 => {
                        self.left = LeftGesture::RemoteHeld {
                            last_cell: ev.cell,
                            down_mods: ev.modifiers,
                            encoding,
                        };
                        MouseDecision::SendBytes(encode_mouse_report(
                            0,
                            ev.cell,
                            ev.modifiers,
                            true,
                            encoding,
                        ))
                    }
                    MouseTrackingMode::None => {
                        self.left = LeftGesture::LocalSelecting;
                        MouseDecision::LocalStartSelection(ev.cell)
                    }
                }
            }

            MouseAction::DoubleClick(MouseButton::Left) => {
                self.pending_paste_timer_seq = None;
                if !ev.modifiers.shift && tracking != MouseTrackingMode::None {
                    let mut out = encode_mouse_report(0, ev.cell, ev.modifiers, true, encoding);
                    out.extend_from_slice(&encode_mouse_report(0, ev.cell, ev.modifiers, false, encoding));
                    return MouseDecision::SendBytes(out);
                }
                MouseDecision::None
            }

            MouseAction::Move => {
                match self.left {
                    LeftGesture::LocalSelecting => {
                        return MouseDecision::LocalUpdateSelection(ev.cell);
                    }
                    LeftGesture::Pending1000Click { down_cell, .. } => {
                        if ev.cell != down_cell {
                            // Dragged past initial cell in 1000 mode -> switch to local selection!
                            self.left = LeftGesture::LocalSelecting;
                            return MouseDecision::LocalUpdateSelection(ev.cell);
                        }
                        return MouseDecision::None;
                    }
                    LeftGesture::RemoteHeld {
                        last_cell,
                        down_mods,
                        encoding: locked_enc,
                    } => {
                        if tracking == MouseTrackingMode::None {
                            self.left = LeftGesture::Idle;
                            return MouseDecision::None;
                        }
                        if ev.cell != last_cell {
                            self.left = LeftGesture::RemoteHeld {
                                last_cell: ev.cell,
                                down_mods,
                                encoding: locked_enc,
                            };
                            return MouseDecision::SendBytes(encode_mouse_report(
                                32,
                                ev.cell,
                                down_mods,
                                true,
                                locked_enc,
                            ));
                        }
                        return MouseDecision::None;
                    }
                    LeftGesture::Idle => {}
                }

                if let NonLeftGesture::RemoteHeld {
                    physical,
                    report_button,
                    down_mods,
                    last_cell,
                    encoding: locked_enc,
                } = self.other
                {
                    if matches!(tracking, MouseTrackingMode::Drag1002 | MouseTrackingMode::Any1003)
                        && ev.cell != last_cell
                    {
                        self.other = NonLeftGesture::RemoteHeld {
                            physical,
                            report_button,
                            down_mods,
                            last_cell: ev.cell,
                            encoding: locked_enc,
                        };
                        return MouseDecision::SendBytes(encode_mouse_report(
                            32 + report_button,
                            ev.cell,
                            down_mods,
                            true,
                            locked_enc,
                        ));
                    }
                    return MouseDecision::None;
                }

                // 1003 Any-Event hover motion (no button held), deduplicated per cell.
                if tracking == MouseTrackingMode::Any1003 && !ev.modifiers.shift {
                    if self.last_hover_cell != Some(ev.cell) {
                        self.last_hover_cell = Some(ev.cell);
                        return MouseDecision::SendBytes(encode_mouse_report(
                            35,
                            ev.cell,
                            ev.modifiers,
                            true,
                            encoding,
                        ));
                    }
                }
                MouseDecision::None
            }

            MouseAction::Up(MouseButton::Left) => {
                let prev = self.left;
                self.left = LeftGesture::Idle;
                match prev {
                    LeftGesture::LocalSelecting => MouseDecision::LocalEndSelection,
                    LeftGesture::Pending1000Click {
                        down_cell,
                        down_mods,
                        encoding: locked_enc,
                    } => {
                        if tracking == MouseTrackingMode::None {
                            return MouseDecision::None;
                        }
                        let mut out = encode_mouse_report(0, down_cell, down_mods, true, locked_enc);
                        out.extend_from_slice(&encode_mouse_report(
                            0,
                            ev.cell,
                            down_mods,
                            false,
                            locked_enc,
                        ));
                        MouseDecision::SendBytes(out)
                    }
                    LeftGesture::RemoteHeld {
                        down_mods,
                        encoding: locked_enc,
                        ..
                    } => {
                        if tracking == MouseTrackingMode::None {
                            return MouseDecision::None;
                        }
                        MouseDecision::SendBytes(encode_mouse_report(
                            0,
                            ev.cell,
                            down_mods,
                            false,
                            locked_enc,
                        ))
                    }
                    LeftGesture::Idle => MouseDecision::None,
                }
            }

            MouseAction::Down(MouseButton::Right) => {
                if ev.modifiers.shift {
                    self.pending_paste_timer_seq = None;
                    self.other = NonLeftGesture::LocalContextMenu(MouseButton::Right);
                    return MouseDecision::None;
                }
                if tracking == MouseTrackingMode::None {
                    self.pending_paste_timer_seq = None;
                    self.other = NonLeftGesture::LocalPendingPaste(MouseButton::Right);
                    return MouseDecision::None;
                }

                match settings.tui_right_click_mode {
                    TuiRightClickMode::PasteMiddleMenu => {
                        if ev.modifiers.alt {
                            // Alt+Right-click simulates app right-click (button 2) with Alt stripped!
                            let mut stripped = ev.modifiers;
                            stripped.alt = false;
                            self.other = NonLeftGesture::RemoteHeld {
                                physical: MouseButton::Right,
                                report_button: 2,
                                down_mods: stripped,
                                last_cell: ev.cell,
                                encoding,
                            };
                            MouseDecision::SendBytes(encode_mouse_report(
                                2, ev.cell, stripped, true, encoding,
                            ))
                        } else {
                            self.other = NonLeftGesture::LocalPendingPaste(MouseButton::Right);
                            MouseDecision::None
                        }
                    }
                    TuiRightClickMode::AppPassthrough => {
                        self.other = NonLeftGesture::RemoteHeld {
                            physical: MouseButton::Right,
                            report_button: 2,
                            down_mods: ev.modifiers,
                            last_cell: ev.cell,
                            encoding,
                        };
                        MouseDecision::SendBytes(encode_mouse_report(
                            2,
                            ev.cell,
                            ev.modifiers,
                            true,
                            encoding,
                        ))
                    }
                    TuiRightClickMode::SinglePasteDoubleApp => {
                        self.other = NonLeftGesture::WaitingDoubleRightClick;
                        MouseDecision::None
                    }
                }
            }

            MouseAction::DoubleClick(MouseButton::Right) => {
                if !ev.modifiers.shift
                    && tracking != MouseTrackingMode::None
                    && settings.tui_right_click_mode == TuiRightClickMode::SinglePasteDoubleApp
                {
                    // Cancel pending single-click paste and immediately send app right-click!
                    self.pending_paste_timer_seq = None;
                    self.other = NonLeftGesture::RemoteHeld {
                        physical: MouseButton::Right,
                        report_button: 2,
                        down_mods: ev.modifiers,
                        last_cell: ev.cell,
                        encoding,
                    };
                    return MouseDecision::SendBytes(encode_mouse_report(
                        2,
                        ev.cell,
                        ev.modifiers,
                        true,
                        encoding,
                    ));
                }
                MouseDecision::None
            }

            MouseAction::Up(MouseButton::Right) => {
                let prev = self.other;
                self.other = NonLeftGesture::Idle;
                match prev {
                    NonLeftGesture::LocalPendingPaste(MouseButton::Right) => {
                        MouseDecision::LocalPaste
                    }
                    NonLeftGesture::LocalContextMenu(MouseButton::Right) => {
                        MouseDecision::LocalContextMenu(ev.cell)
                    }
                    NonLeftGesture::RemoteHeld {
                        physical: MouseButton::Right,
                        report_button,
                        down_mods,
                        encoding: locked_enc,
                        ..
                    } => {
                        if tracking == MouseTrackingMode::None {
                            return MouseDecision::None;
                        }
                        MouseDecision::SendBytes(encode_mouse_report(
                            report_button,
                            ev.cell,
                            down_mods,
                            false,
                            locked_enc,
                        ))
                    }
                    NonLeftGesture::WaitingDoubleRightClick => {
                        self.next_timer_seq = self.next_timer_seq.wrapping_add(1).max(1);
                        let seq = self.next_timer_seq;
                        self.pending_paste_timer_seq = Some(seq);
                        self.other = NonLeftGesture::WaitingDoubleRightClick;
                        MouseDecision::ScheduleRightClickPaste {
                            seq,
                            delay_ms: settings.right_click_double_delay_ms.clamp(120, 600),
                        }
                    }
                    _ => MouseDecision::None,
                }
            }

            MouseAction::Down(MouseButton::Middle) => {
                self.pending_paste_timer_seq = None;
                if ev.modifiers.shift || tracking == MouseTrackingMode::None {
                    self.other = NonLeftGesture::LocalPendingPaste(MouseButton::Middle);
                    return MouseDecision::None;
                }
                match settings.tui_right_click_mode {
                    TuiRightClickMode::PasteMiddleMenu => {
                        // Middle-click simulates app right-click (button = 2).
                        self.other = NonLeftGesture::RemoteHeld {
                            physical: MouseButton::Middle,
                            report_button: 2,
                            down_mods: ev.modifiers,
                            last_cell: ev.cell,
                            encoding,
                        };
                        MouseDecision::SendBytes(encode_mouse_report(
                            2,
                            ev.cell,
                            ev.modifiers,
                            true,
                            encoding,
                        ))
                    }
                    TuiRightClickMode::AppPassthrough => {
                        self.other = NonLeftGesture::LocalPendingPaste(MouseButton::Middle);
                        MouseDecision::None
                    }
                    TuiRightClickMode::SinglePasteDoubleApp => {
                        // Pass through native middle-click (button = 1) to TUI app.
                        self.other = NonLeftGesture::RemoteHeld {
                            physical: MouseButton::Middle,
                            report_button: 1,
                            down_mods: ev.modifiers,
                            last_cell: ev.cell,
                            encoding,
                        };
                        MouseDecision::SendBytes(encode_mouse_report(
                            1,
                            ev.cell,
                            ev.modifiers,
                            true,
                            encoding,
                        ))
                    }
                }
            }

            MouseAction::DoubleClick(MouseButton::Middle) => MouseDecision::None,

            MouseAction::Up(MouseButton::Middle) => {
                let prev = self.other;
                self.other = NonLeftGesture::Idle;
                match prev {
                    NonLeftGesture::LocalPendingPaste(MouseButton::Middle) => {
                        MouseDecision::LocalPaste
                    }
                    NonLeftGesture::RemoteHeld {
                        physical: MouseButton::Middle,
                        report_button,
                        down_mods,
                        encoding: locked_enc,
                        ..
                    } => {
                        if tracking == MouseTrackingMode::None {
                            return MouseDecision::None;
                        }
                        MouseDecision::SendBytes(encode_mouse_report(
                            report_button,
                            ev.cell,
                            down_mods,
                            false,
                            locked_enc,
                        ))
                    }
                    _ => MouseDecision::None,
                }
            }
        }
    }

    fn handle_wheel(
        &mut self,
        delta: i32,
        cell: GridCell,
        mods: InputModifiers,
        modes: &TerminalModeSnapshot,
        settings: &InputSettings,
    ) -> MouseDecision {
        self.wheel_accum += delta;
        let steps = self.wheel_accum / 120;
        if steps == 0 {
            return MouseDecision::None;
        }
        self.wheel_accum -= steps * 120;

        // Shift+Wheel ALWAYS scrolls local terminal history.
        if mods.shift {
            return MouseDecision::LocalScroll(steps * 3);
        }

        // Active mouse tracking -> send wheel 64 (up) / 65 (down) per notch; never local scroll.
        if modes.mouse_tracking != MouseTrackingMode::None {
            let btn = if steps > 0 { 64 } else { 65 };
            let mut bytes = Vec::new();
            for _ in 0..steps.unsigned_abs() {
                bytes.extend_from_slice(&encode_mouse_report(
                    btn,
                    cell,
                    mods,
                    true,
                    modes.mouse_encoding,
                ));
            }
            return MouseDecision::SendBytes(bytes);
        }

        // Alt-screen with DEC 1007 (ALTERNATE_SCROLL) enabled & tracking off -> send Up/Down keys.
        if modes.alt_screen && modes.alternate_scroll && settings.alternate_scroll {
            let seq: &[u8] = if steps > 0 {
                if modes.app_cursor { b"\x1bOA" } else { b"\x1b[A" }
            } else if modes.app_cursor {
                b"\x1bOB"
            } else {
                b"\x1b[B"
            };
            let mut out = Vec::with_capacity(seq.len() * (steps.unsigned_abs() as usize) * 3);
            for _ in 0..(steps.unsigned_abs() * 3) {
                out.extend_from_slice(seq);
            }
            return MouseDecision::SendBytes(out);
        }

        MouseDecision::LocalScroll(steps * 3)
    }
}

/// Encode a single mouse report in SGR (1006), UTF-8 (1005), or legacy X10 format.
/// `cell` is 0-based; protocol output is 1-based (`col + 1`, `row + 1`).
pub fn encode_mouse_report(
    base_button: u8,
    cell: GridCell,
    mods: InputModifiers,
    pressed: bool,
    encoding: MouseEncoding,
) -> Vec<u8> {
    let mod_bits = (if mods.shift { 4 } else { 0 })
        | (if mods.alt { 8 } else { 0 })
        | (if mods.ctrl { 16 } else { 0 });
    let cb = base_button | mod_bits;
    let cx = cell.col + 1;
    let cy = cell.row + 1;

    match encoding {
        MouseEncoding::Sgr1006 => {
            let suffix = if pressed { 'M' } else { 'm' };
            format!("\x1b[<{cb};{cx};{cy}{suffix}").into_bytes()
        }
        MouseEncoding::Utf8_1005 => {
            let code = if pressed { cb } else { 3 | mod_bits };
            let mut out = vec![0x1b, b'[', b'M'];
            let push_coord = |v: usize, dst: &mut Vec<u8>| {
                let cp = (v.min(2015) as u32) + 32;
                if let Some(ch) = char::from_u32(cp) {
                    let mut buf = [0u8; 4];
                    dst.extend_from_slice(ch.encode_utf8(&mut buf).as_bytes());
                }
            };
            out.push(code.saturating_add(32));
            push_coord(cx, &mut out);
            push_coord(cy, &mut out);
            out
        }
        MouseEncoding::LegacyX10 => {
            let code = if pressed { cb } else { 3 | mod_bits };
            if cx > 223 || cy > 223 {
                return Vec::new();
            }
            vec![
                0x1b,
                b'[',
                b'M',
                code.saturating_add(32),
                (cx as u8).saturating_add(32),
                (cy as u8).saturating_add(32),
            ]
        }
    }
}
