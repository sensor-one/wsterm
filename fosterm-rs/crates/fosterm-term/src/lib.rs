//! Terminal emulation, protocol adapter, output highlighting, and platform-independent
//! input arbitration for FOSTerm.
//!
//! Wraps `alacritty_terminal 0.26` behind a thin `vte::ansi::Handler` proxy (`FostermAnsiHandler`)
//! to:
//! - Fix upstream Kitty keyboard `CSI =` / `CSI ?` stack desynchronization & stack-cap bugs
//! - Support xterm `modifyOtherKeys` (`CSI > 4;mode m` & `CSI ? 4 m`) mutually exclusively with Kitty
//! - Track DEC 2026 synchronized output (`?2026h`/`?2026l`) with explicit timeout flush
//! - Surface OSC 52 clipboard writes (while strictly blocking `?` reads), color & size queries
//! - Stream-parse OSC 7 across arbitrary byte chunk boundaries

pub mod codec;
pub mod highlight;
pub mod input;
pub mod osc;
pub mod search;

use alacritty_terminal::event::{Event, EventListener, WindowSize};
use alacritty_terminal::grid::{Dimensions, Scroll};
use alacritty_terminal::index::{Column, Line, Point};
use alacritty_terminal::term::cell::Flags as CellFlags;
use alacritty_terminal::term::{Config as TermConfig, Term, TermMode};
use alacritty_terminal::vte::ansi::{
    Attr, CharsetIndex, ClearMode, Color as AnsiColor, CursorShape, CursorStyle, Handler,
    Hyperlink, KeyboardModes, KeyboardModesApplyBehavior, LineClearMode, Mode, ModifyOtherKeys,
    NamedColor, NamedPrivateMode, PrivateMode, Processor, Rgb, ScpCharPath, ScpUpdateMode,
    StandardCharset, TabulationClearMode,
};
use fosterm_core::{SshPathResolver, SshPathState};
use std::sync::{Arc, Mutex};
use std::time::Instant;

pub use codec::{encode_text_for_encoding, StreamDecoder, TextEncoding};
pub use highlight::{HighlightKind, HighlightSpan, OutputHighlighter};
pub use input::{
    encode_focus_event, encode_key_event, encode_mouse_report, encode_paste_bytes, GridCell,
    InputModifiers, KeyCode, KeyDecision, KeyEvent, KeyEventKind, MouseAction, MouseButton,
    MouseDecision, MouseEvent, MouseInputState, PaneInputState,
};
pub use osc::DesktopNotification;
pub use search::{SearchMatch, VisibleSearchHighlight};

const KITTY_STACK_MAX_DEPTH: usize = 1024;

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum MouseTrackingMode {
    None,
    Click1000,
    Drag1002,
    Any1003,
}

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum MouseEncoding {
    LegacyX10,
    Utf8_1005,
    Sgr1006,
}

/// Complete negotiated terminal capability snapshot for a single pane.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub struct TerminalModeSnapshot {
    pub alt_screen: bool,
    pub app_cursor: bool,
    pub app_keypad: bool,
    pub bracketed_paste: bool,
    pub focus_in_out: bool,
    pub mouse_tracking: MouseTrackingMode,
    pub mouse_encoding: MouseEncoding,
    pub alternate_scroll: bool,
    pub kitty_flags: u8,
    pub modify_other_keys: u8,
    pub sync_active: bool,
}

impl TerminalModeSnapshot {
    /// True when an interactive full-screen or mouse-capturing TUI (e.g. Herdr, tmux, vim)
    /// owns the terminal pane and local shell helpers (history, prompt heuristics) must step aside.
    pub const fn is_tui_active(&self) -> bool {
        self.alt_screen || !matches!(self.mouse_tracking, MouseTrackingMode::None)
    }
}

/// Structured side-effects produced by feeding bytes or flushing a DEC 2026 sync frame.
#[derive(Debug, Default, Clone)]
pub struct TerminalFeedResult {
    /// Protocol replies (DA, DSR, Kitty query, OSC 10/11/12, DECRPM, etc.) to write back to original transport.
    pub pty_writes: Vec<Vec<u8>>,
    /// OSC 52 clipboard store requests (reads `?` are never answered).
    pub clipboard_writes: Vec<String>,
    /// Desktop notifications assembled from OSC 99 (multipart), OSC 777, or OSC 9.
    pub notifications: Vec<DesktopNotification>,
    /// Optional deadline at which an in-flight DEC 2026 synchronized frame must be force-flushed.
    pub sync_deadline: Option<Instant>,
}

#[derive(Debug, Clone, Copy)]
struct TermDimensions {
    cols: usize,
    lines: usize,
}

impl Dimensions for TermDimensions {
    fn total_lines(&self) -> usize {
        self.lines
    }

    fn screen_lines(&self) -> usize {
        self.lines
    }

    fn columns(&self) -> usize {
        self.cols
    }
}

struct SharedEvents {
    pty_writes: Vec<Vec<u8>>,
    clipboard_writes: Vec<String>,
    title: Option<String>,
    bell: bool,
    cols: u16,
    rows: u16,
    cell_width: u16,
    cell_height: u16,
}

impl Default for SharedEvents {
    fn default() -> Self {
        Self {
            pty_writes: Vec::new(),
            clipboard_writes: Vec::new(),
            title: None,
            bell: false,
            cols: 80,
            rows: 24,
            cell_width: 8,
            cell_height: 16,
        }
    }
}

#[derive(Clone, Default)]
struct TermEventProxy {
    shared: Arc<Mutex<SharedEvents>>,
}

impl EventListener for TermEventProxy {
    fn send_event(&self, event: Event) {
        if let Ok(mut guard) = self.shared.lock() {
            match event {
                Event::PtyWrite(text) => guard.pty_writes.push(text.into_bytes()),
                Event::Title(t) => guard.title = Some(t),
                Event::ResetTitle => guard.title = None,
                Event::Bell => guard.bell = true,
                Event::ClipboardStore(_, text) => guard.clipboard_writes.push(text),
                // Security policy: NEVER answer OSC 52 clipboard read queries (`?`).
                Event::ClipboardLoad(_, _) => {}
                Event::ColorRequest(index, formatter) => {
                    let c = color_for_request_index(index);
                    let reply = formatter(Rgb {
                        r: c[0],
                        g: c[1],
                        b: c[2],
                    });
                    guard.pty_writes.push(reply.into_bytes());
                }
                Event::TextAreaSizeRequest(formatter) => {
                    let ws = WindowSize {
                        num_lines: guard.rows,
                        num_cols: guard.cols,
                        cell_width: guard.cell_width,
                        cell_height: guard.cell_height,
                    };
                    let reply = formatter(ws);
                    guard.pty_writes.push(reply.into_bytes());
                }
                _ => {}
            }
        }
    }
}

fn color_for_request_index(index: usize) -> [u8; 3] {
    match index {
        0..=15 => ANSI_16[index],
        16..=255 => indexed_color(index as u8, true),
        256 => DEFAULT_FG,
        257 => DEFAULT_BG,
        258 => [255, 255, 255],
        _ => DEFAULT_FG,
    }
}

/// Default dark terminal 16-color ANSI palette.
pub const DEFAULT_FG: [u8; 3] = [212, 212, 212];
pub const DEFAULT_BG: [u8; 3] = [30, 30, 30];

const ANSI_16: [[u8; 3]; 16] = [
    [30, 30, 30],     // Black
    [205, 49, 49],    // Red
    [13, 188, 121],   // Green
    [229, 229, 16],   // Yellow
    [36, 114, 200],   // Blue
    [188, 63, 188],   // Magenta
    [17, 168, 205],   // Cyan
    [229, 229, 229],  // White
    [102, 102, 102],  // Bright Black
    [241, 76, 76],    // Bright Red
    [35, 209, 139],   // Bright Green
    [245, 245, 67],   // Bright Yellow
    [59, 142, 234],   // Bright Blue
    [214, 112, 214],  // Bright Magenta
    [41, 184, 219],   // Bright Cyan
    [255, 255, 255],  // Bright White
];

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub struct StyledCell {
    pub c: char,
    pub fg: [u8; 3],
    pub bg: [u8; 3],
    pub bold: bool,
    pub italic: bool,
    pub underline: bool,
    pub dim: bool,
    pub wide: bool,
    pub wide_spacer: bool,
}

#[derive(Debug, Clone)]
pub struct TerminalSnapshot {
    pub cols: usize,
    pub rows: usize,
    pub cells: Vec<Vec<StyledCell>>,
    pub cursor_col: usize,
    pub cursor_row: usize,
    pub cursor_visible: bool,
    pub alt_screen: bool,
    pub bracketed_paste: bool,
    pub app_cursor: bool,
    pub display_offset: usize,
    pub history_size: usize,
    pub title: Option<String>,
}

/// Extra protocol state managed cleanly by `FostermAnsiHandler` to supplement and fix
/// `alacritty_terminal 0.26`'s upstream Kitty stack, `modifyOtherKeys`, and DEC 2026 tracking.
#[derive(Default)]
struct ExtraProtocolState {
    kitty_stack: Vec<u8>,
    inactive_kitty_stack: Vec<u8>,
    modify_other_keys: u8,
    sync_active: bool,
    reset_count: u64,
    extra_replies: Vec<Vec<u8>>,
}

impl ExtraProtocolState {
    fn active_kitty_flags(&self) -> u8 {
        self.kitty_stack.last().copied().unwrap_or(0)
    }

    fn push_kitty(&mut self, flags: u8) {
        if self.kitty_stack.len() >= KITTY_STACK_MAX_DEPTH {
            self.kitty_stack.remove(0);
        }
        self.kitty_stack.push(flags);
    }

    fn pop_kitty(&mut self, count: u16) {
        let new_len = self.kitty_stack.len().saturating_sub(count as usize);
        self.kitty_stack.truncate(new_len);
    }

    fn set_kitty(&mut self, flags: u8, behavior: KeyboardModesApplyBehavior) {
        let current = self.active_kitty_flags();
        let next = match behavior {
            KeyboardModesApplyBehavior::Replace => flags,
            KeyboardModesApplyBehavior::Union => current | flags,
            KeyboardModesApplyBehavior::Difference => current & !flags,
        };
        if let Some(top) = self.kitty_stack.last_mut() {
            *top = next;
        } else {
            self.kitty_stack.push(next);
        }
    }

    fn swap_alt_stacks(&mut self) {
        std::mem::swap(&mut self.kitty_stack, &mut self.inactive_kitty_stack);
    }

    fn reset(&mut self) {
        self.kitty_stack.clear();
        self.inactive_kitty_stack.clear();
        self.modify_other_keys = 0;
        self.sync_active = false;
        self.reset_count = self.reset_count.wrapping_add(1);
    }
}

/// Thin `vte::ansi::Handler` proxy forwarding terminal rendering operations to
/// `alacritty_terminal::Term` while accurately maintaining Kitty keyboard stacks,
/// `modifyOtherKeys`, and DEC 2026 sync state.
struct FostermAnsiHandler<'a> {
    term: &'a mut Term<TermEventProxy>,
    extra: &'a mut ExtraProtocolState,
}

impl<'a> Handler for FostermAnsiHandler<'a> {
    fn set_title(&mut self, title: Option<String>) {
        self.term.set_title(title);
    }
    fn set_cursor_style(&mut self, style: Option<CursorStyle>) {
        self.term.set_cursor_style(style);
    }
    fn set_cursor_shape(&mut self, shape: CursorShape) {
        self.term.set_cursor_shape(shape);
    }
    fn input(&mut self, c: char) {
        self.term.input(c);
    }
    fn goto(&mut self, line: i32, col: usize) {
        self.term.goto(line, col);
    }
    fn goto_line(&mut self, line: i32) {
        self.term.goto_line(line);
    }
    fn goto_col(&mut self, col: usize) {
        self.term.goto_col(col);
    }
    fn insert_blank(&mut self, n: usize) {
        self.term.insert_blank(n);
    }
    fn move_up(&mut self, n: usize) {
        self.term.move_up(n);
    }
    fn move_down(&mut self, n: usize) {
        self.term.move_down(n);
    }
    fn identify_terminal(&mut self, intermediate: Option<char>) {
        self.term.identify_terminal(intermediate);
    }
    fn device_status(&mut self, arg: usize) {
        self.term.device_status(arg);
    }
    fn move_forward(&mut self, col: usize) {
        self.term.move_forward(col);
    }
    fn move_backward(&mut self, col: usize) {
        self.term.move_backward(col);
    }
    fn move_down_and_cr(&mut self, row: usize) {
        self.term.move_down_and_cr(row);
    }
    fn move_up_and_cr(&mut self, row: usize) {
        self.term.move_up_and_cr(row);
    }
    fn put_tab(&mut self, count: u16) {
        self.term.put_tab(count);
    }
    fn backspace(&mut self) {
        self.term.backspace();
    }
    fn carriage_return(&mut self) {
        self.term.carriage_return();
    }
    fn linefeed(&mut self) {
        self.term.linefeed();
    }
    fn bell(&mut self) {
        self.term.bell();
    }
    fn substitute(&mut self) {
        self.term.substitute();
    }
    fn newline(&mut self) {
        self.term.newline();
    }
    fn set_horizontal_tabstop(&mut self) {
        self.term.set_horizontal_tabstop();
    }
    fn scroll_up(&mut self, n: usize) {
        self.term.scroll_up(n);
    }
    fn scroll_down(&mut self, n: usize) {
        self.term.scroll_down(n);
    }
    fn insert_blank_lines(&mut self, n: usize) {
        self.term.insert_blank_lines(n);
    }
    fn delete_lines(&mut self, n: usize) {
        self.term.delete_lines(n);
    }
    fn erase_chars(&mut self, n: usize) {
        self.term.erase_chars(n);
    }
    fn delete_chars(&mut self, n: usize) {
        self.term.delete_chars(n);
    }
    fn move_backward_tabs(&mut self, count: u16) {
        self.term.move_backward_tabs(count);
    }
    fn move_forward_tabs(&mut self, count: u16) {
        self.term.move_forward_tabs(count);
    }
    fn save_cursor_position(&mut self) {
        self.term.save_cursor_position();
    }
    fn restore_cursor_position(&mut self) {
        self.term.restore_cursor_position();
    }
    fn clear_line(&mut self, mode: LineClearMode) {
        self.term.clear_line(mode);
    }
    fn clear_screen(&mut self, mode: ClearMode) {
        self.term.clear_screen(mode);
    }
    fn clear_tabs(&mut self, mode: TabulationClearMode) {
        self.term.clear_tabs(mode);
    }
    fn set_tabs(&mut self, interval: u16) {
        self.term.set_tabs(interval);
    }
    fn reset_state(&mut self) {
        self.extra.reset();
        self.term.reset_state();
    }
    fn reverse_index(&mut self) {
        self.term.reverse_index();
    }
    fn terminal_attribute(&mut self, attr: Attr) {
        self.term.terminal_attribute(attr);
    }
    fn set_mode(&mut self, mode: Mode) {
        self.term.set_mode(mode);
    }
    fn unset_mode(&mut self, mode: Mode) {
        self.term.unset_mode(mode);
    }
    fn report_mode(&mut self, mode: Mode) {
        self.term.report_mode(mode);
    }
    fn set_private_mode(&mut self, mode: PrivateMode) {
        match mode {
            PrivateMode::Named(NamedPrivateMode::SwapScreenAndSetRestoreCursor) => {
                if !self.term.mode().contains(TermMode::ALT_SCREEN) {
                    self.extra.swap_alt_stacks();
                }
            }
            PrivateMode::Named(NamedPrivateMode::SyncUpdate) => {
                self.extra.sync_active = true;
            }
            _ => {}
        }
        self.term.set_private_mode(mode);
    }
    fn unset_private_mode(&mut self, mode: PrivateMode) {
        match mode {
            PrivateMode::Named(NamedPrivateMode::SwapScreenAndSetRestoreCursor) => {
                if self.term.mode().contains(TermMode::ALT_SCREEN) {
                    self.extra.swap_alt_stacks();
                }
            }
            PrivateMode::Named(NamedPrivateMode::SyncUpdate) => {
                self.extra.sync_active = false;
            }
            _ => {}
        }
        self.term.unset_private_mode(mode);
    }
    fn report_private_mode(&mut self, mode: PrivateMode) {
        if matches!(mode, PrivateMode::Named(NamedPrivateMode::SyncUpdate)) {
            let state = if self.extra.sync_active { 1 } else { 2 };
            self.extra
                .extra_replies
                .push(format!("\x1b[?2026;{state}$y").into_bytes());
            return;
        }
        self.term.report_private_mode(mode);
    }
    fn set_scrolling_region(&mut self, top: usize, bottom: Option<usize>) {
        self.term.set_scrolling_region(top, bottom);
    }
    fn set_keypad_application_mode(&mut self) {
        self.term.set_keypad_application_mode();
    }
    fn unset_keypad_application_mode(&mut self) {
        self.term.unset_keypad_application_mode();
    }
    fn set_active_charset(&mut self, idx: CharsetIndex) {
        self.term.set_active_charset(idx);
    }
    fn configure_charset(&mut self, idx: CharsetIndex, cs: StandardCharset) {
        self.term.configure_charset(idx, cs);
    }
    fn set_color(&mut self, idx: usize, color: Rgb) {
        self.term.set_color(idx, color);
    }
    fn dynamic_color_sequence(&mut self, prefix: String, idx: usize, terminator: &str) {
        self.term.dynamic_color_sequence(prefix, idx, terminator);
    }
    fn reset_color(&mut self, idx: usize) {
        self.term.reset_color(idx);
    }
    fn clipboard_store(&mut self, clipboard: u8, base64: &[u8]) {
        self.term.clipboard_store(clipboard, base64);
    }
    fn clipboard_load(&mut self, clipboard: u8, terminator: &str) {
        self.term.clipboard_load(clipboard, terminator);
    }
    fn decaln(&mut self) {
        self.term.decaln();
    }
    fn push_title(&mut self) {
        self.term.push_title();
    }
    fn pop_title(&mut self) {
        self.term.pop_title();
    }
    fn text_area_size_pixels(&mut self) {
        self.term.text_area_size_pixels();
    }
    fn text_area_size_chars(&mut self) {
        self.term.text_area_size_chars();
    }
    fn set_hyperlink(&mut self, hyperlink: Option<Hyperlink>) {
        self.term.set_hyperlink(hyperlink);
    }
    fn report_keyboard_mode(&mut self) {
        let flags = self.extra.active_kitty_flags();
        self.extra
            .extra_replies
            .push(format!("\x1b[?{flags}u").into_bytes());
    }
    fn push_keyboard_mode(&mut self, mode: KeyboardModes) {
        self.extra.push_kitty(mode.bits());
    }
    fn pop_keyboard_modes(&mut self, to_pop: u16) {
        self.extra.pop_kitty(to_pop);
    }
    fn set_keyboard_mode(&mut self, mode: KeyboardModes, behavior: KeyboardModesApplyBehavior) {
        self.extra.set_kitty(mode.bits(), behavior);
    }
    fn set_modify_other_keys(&mut self, mode: ModifyOtherKeys) {
        self.extra.modify_other_keys = match mode {
            ModifyOtherKeys::Reset => 0,
            ModifyOtherKeys::EnableExceptWellDefined => 1,
            ModifyOtherKeys::EnableAll => 2,
        };
    }
    fn report_modify_other_keys(&mut self) {
        let m = self.extra.modify_other_keys;
        self.extra
            .extra_replies
            .push(format!("\x1b[>4;{m}m").into_bytes());
    }
    fn set_scp(&mut self, char_path: ScpCharPath, update_mode: ScpUpdateMode) {
        self.term.set_scp(char_path, update_mode);
    }
}

/// Core terminal state machine wrapping `alacritty_terminal` + `FostermAnsiHandler`.
pub struct TerminalEngine {
    term: Term<TermEventProxy>,
    parser: Processor,
    events: TermEventProxy,
    extra: ExtraProtocolState,
    path_state: SshPathState,
    osc_parser: osc::OscStreamParser,
    cols: usize,
    rows: usize,
    highlighter: OutputHighlighter,
}

impl TerminalEngine {
    pub fn new(cols: usize, rows: usize, scrollback_lines: usize) -> Self {
        let cols = cols.max(2);
        let rows = rows.max(1);
        let mut cfg = TermConfig::default();
        cfg.scrolling_history = scrollback_lines;
        let events = TermEventProxy::default();
        if let Ok(mut g) = events.shared.lock() {
            g.cols = cols as u16;
            g.rows = rows as u16;
        }
        let term = Term::new(cfg, &TermDimensions { cols, lines: rows }, events.clone());
        Self {
            term,
            parser: Processor::new(),
            events,
            extra: ExtraProtocolState::default(),
            path_state: SshPathState::default(),
            osc_parser: osc::OscStreamParser::default(),
            cols,
            rows,
            highlighter: OutputHighlighter::new(),
        }
    }

    pub fn cols(&self) -> usize {
        self.cols
    }

    pub fn rows(&self) -> usize {
        self.rows
    }

    pub fn set_cell_metrics(&mut self, cell_width: u16, cell_height: u16) {
        if let Ok(mut g) = self.events.shared.lock() {
            g.cell_width = cell_width.max(1);
            g.cell_height = cell_height.max(1);
        }
    }

    pub fn resize(&mut self, cols: usize, rows: usize) {
        let cols = cols.max(2);
        let rows = rows.max(1);
        if cols == self.cols && rows == self.rows {
            return;
        }
        self.cols = cols;
        self.rows = rows;
        if let Ok(mut g) = self.events.shared.lock() {
            g.cols = cols as u16;
            g.rows = rows as u16;
        }
        self.term.resize(TermDimensions { cols, lines: rows });
    }

    /// Feed raw bytes received from SSH / Serial / Local PTY into the VT emulator.
    /// Returns protocol replies, OSC 52 clipboard store payloads, desktop notifications,
    /// and any DEC 2026 sync deadline.
    pub fn feed_with_events(&mut self, bytes: &[u8]) -> TerminalFeedResult {
        let resets_before = self.extra.reset_count;
        self.osc_parser
            .feed(bytes, &mut self.path_state, Instant::now());
        {
            let mut handler = FostermAnsiHandler {
                term: &mut self.term,
                extra: &mut self.extra,
            };
            self.parser.advance(&mut handler, bytes);
        }
        if self.extra.reset_count != resets_before {
            self.osc_parser.reset_pending();
        }
        self.update_prompt_cwd_heuristic();
        self.drain_feed_result()
    }

    /// Convenience wrapper returning only PTY protocol replies.
    pub fn feed(&mut self, bytes: &[u8]) -> Vec<Vec<u8>> {
        self.feed_with_events(bytes).pty_writes
    }

    /// Returns the instant at which an active DEC 2026 synchronized update should be force-flushed.
    pub fn sync_deadline(&self) -> Option<Instant> {
        self.parser.sync_timeout().sync_timeout()
    }

    /// Check whether an in-flight DEC 2026 synchronized frame has exceeded its timeout and, if so,
    /// call `parser.stop_sync()` so the terminal never stays stuck when `\x1b[?2026l` is lost.
    pub fn flush_sync_if_expired(&mut self, now: Instant) -> Option<TerminalFeedResult> {
        let deadline = self.sync_deadline()?;
        if now >= deadline {
            Some(self.force_stop_sync())
        } else {
            None
        }
    }

    /// Immediately terminate an active DEC 2026 synchronized frame and flush buffered output.
    pub fn force_stop_sync(&mut self) -> TerminalFeedResult {
        {
            let mut handler = FostermAnsiHandler {
                term: &mut self.term,
                extra: &mut self.extra,
            };
            self.parser.stop_sync(&mut handler);
        }
        self.extra.sync_active = false;
        self.update_prompt_cwd_heuristic();
        self.drain_feed_result()
    }

    fn drain_feed_result(&mut self) -> TerminalFeedResult {
        let mut pty_writes = std::mem::take(&mut self.extra.extra_replies);
        let mut clipboard_writes = Vec::new();
        if let Ok(mut guard) = self.events.shared.lock() {
            pty_writes.extend(guard.pty_writes.drain(..));
            clipboard_writes.extend(guard.clipboard_writes.drain(..));
        }
        let notifications = self.osc_parser.drain_notifications();
        TerminalFeedResult {
            pty_writes,
            clipboard_writes,
            notifications,
            sync_deadline: self.sync_deadline(),
        }
    }

    pub fn scroll_display(&mut self, delta_lines: i32) {
        if delta_lines != 0 {
            self.term.scroll_display(Scroll::Delta(delta_lines));
        }
    }

    pub fn scroll_to_bottom(&mut self) {
        self.term.scroll_display(Scroll::Bottom);
    }

    pub fn mode(&self) -> TermMode {
        *self.term.mode()
    }

    pub fn mode_snapshot(&self) -> TerminalModeSnapshot {
        let m = *self.term.mode();
        let mouse_tracking = if m.contains(TermMode::MOUSE_MOTION) {
            MouseTrackingMode::Any1003
        } else if m.contains(TermMode::MOUSE_DRAG) {
            MouseTrackingMode::Drag1002
        } else if m.contains(TermMode::MOUSE_REPORT_CLICK) {
            MouseTrackingMode::Click1000
        } else {
            MouseTrackingMode::None
        };
        let mouse_encoding = if m.contains(TermMode::SGR_MOUSE) {
            MouseEncoding::Sgr1006
        } else if m.contains(TermMode::UTF8_MOUSE) {
            MouseEncoding::Utf8_1005
        } else {
            MouseEncoding::LegacyX10
        };
        TerminalModeSnapshot {
            alt_screen: m.contains(TermMode::ALT_SCREEN),
            app_cursor: m.contains(TermMode::APP_CURSOR),
            app_keypad: m.contains(TermMode::APP_KEYPAD),
            bracketed_paste: m.contains(TermMode::BRACKETED_PASTE),
            focus_in_out: m.contains(TermMode::FOCUS_IN_OUT),
            mouse_tracking,
            mouse_encoding,
            alternate_scroll: m.contains(TermMode::ALTERNATE_SCROLL),
            kitty_flags: self.extra.active_kitty_flags(),
            modify_other_keys: self.extra.modify_other_keys,
            sync_active: self.extra.sync_active || self.sync_deadline().is_some(),
        }
    }

    pub fn is_alt_screen(&self) -> bool {
        self.term.mode().contains(TermMode::ALT_SCREEN)
    }

    pub fn is_bracketed_paste(&self) -> bool {
        self.term.mode().contains(TermMode::BRACKETED_PASTE)
    }

    pub fn is_app_cursor(&self) -> bool {
        self.term.mode().contains(TermMode::APP_CURSOR)
    }

    pub fn current_cwd(&self) -> Option<&str> {
        SshPathResolver::current_dir(&self.path_state)
    }

    pub fn title(&self) -> Option<String> {
        self.events.shared.lock().ok().and_then(|g| g.title.clone())
    }

    pub fn clear_screen_and_history(&mut self) {
        self.term.clear_screen(ClearMode::All);
        self.term.clear_screen(ClearMode::Saved);
        self.term.goto(0, 0);
        self.term.scroll_display(Scroll::Bottom);
    }

    /// Copy all scrollback history + visible screen lines as a single newline-joined string.
    pub fn copy_all_text(&self) -> String {
        let grid = self.term.grid();
        let hist = grid.history_size() as i32;
        let mut lines = Vec::with_capacity((hist as usize) + self.rows);
        for line_num in (-hist)..(self.rows as i32) {
            let line_idx = Line(line_num);
            let mut s = String::with_capacity(self.cols);
            for c in 0..self.cols {
                let cell = &grid[Point::new(line_idx, Column(c))];
                if !cell.flags.contains(CellFlags::WIDE_CHAR_SPACER) {
                    s.push(cell.c);
                }
            }
            lines.push(s.trim_end().to_string());
        }
        while lines.last().map(|l| l.is_empty()).unwrap_or(false) {
            lines.pop();
        }
        lines.join("\r\n")
    }

    /// Search across full scrollback history and visible screen.
    pub fn search_all(&self, query: &str, case_sensitive: bool) -> Vec<SearchMatch> {
        if query.is_empty() {
            return Vec::new();
        }
        let needle = if case_sensitive {
            query.to_string()
        } else {
            query.to_lowercase()
        };
        let needle_chars: Vec<char> = needle.chars().collect();
        if needle_chars.is_empty() {
            return Vec::new();
        }

        let grid = self.term.grid();
        let hist = grid.history_size() as i32;
        let mut matches = Vec::new();

        for line_num in (-hist)..(self.rows as i32) {
            let line_idx = Line(line_num);
            let mut chars: Vec<char> = Vec::with_capacity(self.cols);
            let mut col_starts: Vec<usize> = Vec::with_capacity(self.cols);
            let mut col_ends: Vec<usize> = Vec::with_capacity(self.cols);

            for c in 0..self.cols {
                let cell = &grid[Point::new(line_idx, Column(c))];
                if cell.flags.contains(CellFlags::WIDE_CHAR_SPACER) {
                    continue;
                }
                let ch = if cell.c == '\0' { ' ' } else { cell.c };
                let norm = if case_sensitive {
                    ch
                } else {
                    ch.to_lowercase().next().unwrap_or(ch)
                };
                chars.push(norm);
                col_starts.push(c);
                col_ends.push(c + if cell.flags.contains(CellFlags::WIDE_CHAR) { 2 } else { 1 });
            }

            if chars.len() < needle_chars.len() {
                continue;
            }
            let mut i = 0;
            while i + needle_chars.len() <= chars.len() {
                if chars[i..i + needle_chars.len()] == needle_chars[..] {
                    matches.push(SearchMatch {
                        grid_line: line_num,
                        col_start: col_starts[i],
                        col_end: col_ends[i + needle_chars.len() - 1],
                    });
                    i += needle_chars.len();
                } else {
                    i += 1;
                }
            }
        }
        matches
    }

    /// Scroll the viewport so `grid_line` is comfortably visible.
    pub fn scroll_to_line(&mut self, grid_line: i32) {
        let grid = self.term.grid();
        let hist = grid.history_size() as i32;
        let cur_offset = grid.display_offset() as i32;
        let desired_vis_row = (self.rows as i32) / 3;
        let target_offset = (desired_vis_row - grid_line).clamp(0, hist);
        let delta = target_offset - cur_offset;
        if delta != 0 {
            self.term.scroll_display(Scroll::Delta(delta));
        }
    }

    /// Project search matches into visible viewport coordinates (`0..rows`) for rendering.
    pub fn visible_search_highlights(
        &self,
        matches: &[SearchMatch],
        active_idx: Option<usize>,
    ) -> Vec<VisibleSearchHighlight> {
        let display_offset = self.term.grid().display_offset() as i32;
        let mut out = Vec::new();
        for (i, m) in matches.iter().enumerate() {
            let vis = m.grid_line + display_offset;
            if vis >= 0 && (vis as usize) < self.rows {
                out.push(VisibleSearchHighlight {
                    row: vis as usize,
                    col_start: m.col_start,
                    col_end: m.col_end,
                    is_active: active_idx == Some(i),
                });
            }
        }
        out
    }

    /// Extract visible screen text for a given visible row (`0..rows`).
    pub fn visible_row_text(&self, vis_row: usize) -> String {
        if vis_row >= self.rows {
            return String::new();
        }
        let grid = self.term.grid();
        let display_offset = grid.display_offset();
        let line_idx = Line(vis_row as i32 - display_offset as i32);
        let mut s = String::with_capacity(self.cols);
        for c in 0..self.cols {
            let cell = &grid[Point::new(line_idx, Column(c))];
            if !cell.flags.contains(CellFlags::WIDE_CHAR_SPACER) {
                s.push(cell.c);
            }
        }
        s.trim_end().to_string()
    }

    /// Extract the full visible screen text as newline-joined rows.
    pub fn visible_text(&self) -> String {
        let mut lines = Vec::with_capacity(self.rows);
        for r in 0..self.rows {
            lines.push(self.visible_row_text(r));
        }
        lines.join("\n")
    }

    /// Capture a complete renderable snapshot (with optional semantic output highlighting
    /// applied ONLY on the primary screen, never inside alt-screen TUI apps like Herdr/vim/htop).
    pub fn snapshot(&self, highlight_enabled: bool) -> TerminalSnapshot {
        let grid = self.term.grid();
        let display_offset = grid.display_offset();
        let mode = *self.term.mode();
        let alt_screen = mode.contains(TermMode::ALT_SCREEN);
        let cursor_point = grid.cursor.point;
        let cursor_vis_row = cursor_point.line.0 + display_offset as i32;
        let cursor_visible = mode.contains(TermMode::SHOW_CURSOR)
            && cursor_vis_row >= 0
            && (cursor_vis_row as usize) < self.rows;

        let mut cells = Vec::with_capacity(self.rows);
        for r in 0..self.rows {
            let line_idx = Line(r as i32 - display_offset as i32);
            let mut row_cells = Vec::with_capacity(self.cols);
            let mut plain_chars: Vec<char> = Vec::with_capacity(self.cols);
            let mut char_to_col: Vec<usize> = Vec::with_capacity(self.cols);

            for c in 0..self.cols {
                let cell = &grid[Point::new(line_idx, Column(c))];
                let mut fg = resolve_color(cell.fg, true);
                let mut bg = resolve_color(cell.bg, false);
                if cell.flags.contains(CellFlags::INVERSE) {
                    std::mem::swap(&mut fg, &mut bg);
                }
                let bold = cell.flags.contains(CellFlags::BOLD);
                let italic = cell.flags.contains(CellFlags::ITALIC);
                let underline = cell.flags.contains(CellFlags::UNDERLINE);
                let dim = cell.flags.contains(CellFlags::DIM);
                let wide = cell.flags.contains(CellFlags::WIDE_CHAR);
                let wide_spacer = cell.flags.contains(CellFlags::WIDE_CHAR_SPACER);

                if !wide_spacer {
                    plain_chars.push(cell.c);
                    char_to_col.push(c);
                }

                row_cells.push(StyledCell {
                    c: cell.c,
                    fg,
                    bg,
                    bold,
                    italic,
                    underline,
                    dim,
                    wide,
                    wide_spacer,
                });
            }

            // Apply semantic output highlighting ONLY on default-colored cells on primary screen.
            if highlight_enabled && !alt_screen {
                let line_str: String = plain_chars.iter().collect();
                for span in self.highlighter.find_spans(&line_str) {
                    let color = span.kind.rgb();
                    for ch_idx in span.char_start..span.char_end {
                        if let Some(&col) = char_to_col.get(ch_idx) {
                            if let Some(cell) = row_cells.get_mut(col) {
                                if cell.fg == DEFAULT_FG && cell.bg == DEFAULT_BG {
                                    cell.fg = color;
                                    if matches!(span.kind, HighlightKind::Error) {
                                        cell.bold = true;
                                    }
                                }
                            }
                        }
                    }
                }
            }

            cells.push(row_cells);
        }

        TerminalSnapshot {
            cols: self.cols,
            rows: self.rows,
            cells,
            cursor_col: cursor_point.column.0.min(self.cols.saturating_sub(1)),
            cursor_row: cursor_vis_row.clamp(0, self.rows.saturating_sub(1) as i32) as usize,
            cursor_visible,
            alt_screen,
            bracketed_paste: mode.contains(TermMode::BRACKETED_PASTE),
            app_cursor: mode.contains(TermMode::APP_CURSOR),
            display_offset,
            history_size: grid.history_size(),
            title: self.title(),
        }
    }

    fn update_prompt_cwd_heuristic(&mut self) {
        if self.mode_snapshot().is_tui_active() || self.path_state.osc7_cwd.is_some() {
            return;
        }
        let cursor_row = self.term.grid().cursor.point.line.0;
        if cursor_row >= 0 && (cursor_row as usize) < self.rows {
            let line = self.visible_row_text(cursor_row as usize);
            if let Some(p) = SshPathResolver::extract_prompt_path(&line) {
                if self.path_state.current_cwd.as_deref() != Some(p.as_str()) {
                    self.path_state.previous_cwd = self.path_state.current_cwd.clone();
                    self.path_state.current_cwd = Some(p);
                }
            }
        }
    }
}

fn resolve_color(color: AnsiColor, is_fg: bool) -> [u8; 3] {
    match color {
        AnsiColor::Spec(Rgb { r, g, b }) => [r, g, b],
        AnsiColor::Named(named) => match named {
            NamedColor::Black | NamedColor::DimBlack => ANSI_16[0],
            NamedColor::Red | NamedColor::DimRed => ANSI_16[1],
            NamedColor::Green | NamedColor::DimGreen => ANSI_16[2],
            NamedColor::Yellow | NamedColor::DimYellow => ANSI_16[3],
            NamedColor::Blue | NamedColor::DimBlue => ANSI_16[4],
            NamedColor::Magenta | NamedColor::DimMagenta => ANSI_16[5],
            NamedColor::Cyan | NamedColor::DimCyan => ANSI_16[6],
            NamedColor::White | NamedColor::DimWhite => ANSI_16[7],
            NamedColor::BrightBlack => ANSI_16[8],
            NamedColor::BrightRed => ANSI_16[9],
            NamedColor::BrightGreen => ANSI_16[10],
            NamedColor::BrightYellow => ANSI_16[11],
            NamedColor::BrightBlue => ANSI_16[12],
            NamedColor::BrightMagenta => ANSI_16[13],
            NamedColor::BrightCyan => ANSI_16[14],
            NamedColor::BrightWhite => ANSI_16[15],
            NamedColor::Foreground | NamedColor::BrightForeground | NamedColor::DimForeground => {
                DEFAULT_FG
            }
            NamedColor::Background => DEFAULT_BG,
            NamedColor::Cursor => [255, 255, 255],
        },
        AnsiColor::Indexed(idx) => indexed_color(idx, is_fg),
    }
}

fn indexed_color(idx: u8, _is_fg: bool) -> [u8; 3] {
    if (idx as usize) < 16 {
        return ANSI_16[idx as usize];
    }
    if idx < 232 {
        let v = idx - 16;
        let r = v / 36;
        let g = (v % 36) / 6;
        let b = v % 6;
        let scale = |c: u8| if c == 0 { 0 } else { 55 + c * 40 };
        return [scale(r), scale(g), scale(b)];
    }
    let gray = 8 + (idx - 232) * 10;
    [gray, gray, gray]
}

#[cfg(test)]
mod tests {
    use super::*;
    use fosterm_core::{InputSettings, TuiRightClickMode};
    use std::time::Duration;

    #[test]
    fn reflow_at_exact_column_boundary_preserves_last_char() {
        let mut engine = TerminalEngine::new(80, 24, 1000);
        let mut line = "A".repeat(39);
        line.push('B');
        engine.feed(line.as_bytes());
        engine.resize(40, 24);
        engine.feed(b"!");
        let row0 = engine.visible_row_text(0);
        let row1 = engine.visible_row_text(1);
        assert!(row0.ends_with("AAAB"), "row0 was: {row0}");
        assert_eq!(row1, "!");
    }

    #[test]
    fn alt_screen_disables_output_highlighting_while_decckm_keeps_it() {
        let mut engine = TerminalEngine::new(80, 24, 1000);
        engine.feed(b"\x1b[?1hERROR failed at 10.0.0.1");
        let snap = engine.snapshot(true);
        assert!(!snap.alt_screen);
        assert!(snap.app_cursor);
        assert_eq!(snap.cells[0][0].fg, HighlightKind::Error.rgb());

        engine.feed(b"\x1b[?1049hERROR inside vim");
        let snap_alt = engine.snapshot(true);
        assert!(snap_alt.alt_screen);
        assert_eq!(snap_alt.cells[0][0].fg, DEFAULT_FG);
    }

    #[test]
    fn osc7_updates_cwd_with_percent_decoding_and_byte_by_byte_streaming() {
        let mut engine = TerminalEngine::new(80, 24, 1000);
        let seq = b"\x1b]7;file://devbox/srv/my%20app\x1b\\";
        for b in seq {
            engine.feed(std::slice::from_ref(b));
        }
        assert_eq!(engine.current_cwd(), Some("/srv/my app"));
    }

    // ==================== Section 6 Acceptance Matrix Tests ====================

    #[test]
    fn matrix_1_mouse_1000_1006_middle_and_alt_right_click() {
        let mut engine = TerminalEngine::new(80, 24, 1000);
        engine.feed(b"\x1b[?1000h\x1b[?1006h");
        let modes = engine.mode_snapshot();
        let settings = InputSettings::default(); // paste_middle_menu
        let mut input = PaneInputState::new();
        let cell = GridCell { col: 9, row: 4 }; // 1-based (10, 5)

        let down = input.mouse.handle_event(
            MouseEvent {
                action: MouseAction::Down(MouseButton::Middle),
                cell,
                modifiers: InputModifiers::none(),
            },
            &modes,
            &settings,
        );
        let up = input.mouse.handle_event(
            MouseEvent {
                action: MouseAction::Up(MouseButton::Middle),
                cell,
                modifiers: InputModifiers::none(),
            },
            &modes,
            &settings,
        );
        assert_eq!(down, MouseDecision::SendBytes(b"\x1b[<2;10;5M".to_vec()));
        assert_eq!(up, MouseDecision::SendBytes(b"\x1b[<2;10;5m".to_vec()));

        // Alt+Right-click even if Alt is released before button release: strips Alt bit (+8)!
        let alt_down = input.mouse.handle_event(
            MouseEvent {
                action: MouseAction::Down(MouseButton::Right),
                cell,
                modifiers: InputModifiers { shift: false, alt: true, ctrl: false },
            },
            &modes,
            &settings,
        );
        let alt_up = input.mouse.handle_event(
            MouseEvent {
                action: MouseAction::Up(MouseButton::Right),
                cell,
                modifiers: InputModifiers::none(),
            },
            &modes,
            &settings,
        );
        assert_eq!(alt_down, MouseDecision::SendBytes(b"\x1b[<2;10;5M".to_vec()));
        assert_eq!(alt_up, MouseDecision::SendBytes(b"\x1b[<2;10;5m".to_vec()));
    }

    #[test]
    fn matrix_2_mouse_1002_1006_drag_and_shift_local_override() {
        let mut engine = TerminalEngine::new(80, 24, 1000);
        engine.feed(b"\x1b[?1002h\x1b[?1006h");
        let modes = engine.mode_snapshot();
        let settings = InputSettings::default();
        let mut input = PaneInputState::new();

        let d = input.mouse.handle_event(
            MouseEvent {
                action: MouseAction::Down(MouseButton::Left),
                cell: GridCell { col: 9, row: 4 },
                modifiers: InputModifiers::none(),
            },
            &modes,
            &settings,
        );
        let m = input.mouse.handle_event(
            MouseEvent {
                action: MouseAction::Move,
                cell: GridCell { col: 12, row: 4 },
                modifiers: InputModifiers::none(),
            },
            &modes,
            &settings,
        );
        let u = input.mouse.handle_event(
            MouseEvent {
                action: MouseAction::Up(MouseButton::Left),
                cell: GridCell { col: 12, row: 4 },
                modifiers: InputModifiers::none(),
            },
            &modes,
            &settings,
        );
        assert_eq!(d, MouseDecision::SendBytes(b"\x1b[<0;10;5M".to_vec()));
        assert_eq!(m, MouseDecision::SendBytes(b"\x1b[<32;13;5M".to_vec()));
        assert_eq!(u, MouseDecision::SendBytes(b"\x1b[<0;13;5m".to_vec()));

        // Shift+Drag stays strictly local selection.
        let sd = input.mouse.handle_event(
            MouseEvent {
                action: MouseAction::Down(MouseButton::Left),
                cell: GridCell { col: 1, row: 1 },
                modifiers: InputModifiers { shift: true, alt: false, ctrl: false },
            },
            &modes,
            &settings,
        );
        assert_eq!(sd, MouseDecision::LocalStartSelection(GridCell { col: 1, row: 1 }));
    }

    #[test]
    fn matrix_3_sgr_only_and_alt_screen_without_tracking_stay_local_plus_alt_scroll() {
        let mut engine = TerminalEngine::new(80, 24, 1000);
        // Only ?1006h (encoding) and ?1049h (alt screen), NO tracking mode -> clicks stay local!
        engine.feed(b"\x1b[?1006h\x1b[?1049h");
        let modes = engine.mode_snapshot();
        assert_eq!(modes.mouse_tracking, MouseTrackingMode::None);
        assert_eq!(modes.mouse_encoding, MouseEncoding::Sgr1006);
        assert!(modes.alt_screen);

        let settings = InputSettings::default();
        let mut input = PaneInputState::new();
        let down = input.mouse.handle_event(
            MouseEvent {
                action: MouseAction::Down(MouseButton::Left),
                cell: GridCell { col: 3, row: 2 },
                modifiers: InputModifiers::none(),
            },
            &modes,
            &settings,
        );
        assert_eq!(down, MouseDecision::LocalStartSelection(GridCell { col: 3, row: 2 }));

        // Wheel on alt-screen with ALTERNATE_SCROLL (1007 default on) translates to Up arrows.
        let wheel = input.mouse.handle_event(
            MouseEvent {
                action: MouseAction::Wheel(120),
                cell: GridCell { col: 3, row: 2 },
                modifiers: InputModifiers::none(),
            },
            &modes,
            &settings,
        );
        assert_eq!(wheel, MouseDecision::SendBytes(b"\x1b[A\x1b[A\x1b[A".to_vec()));
    }

    #[test]
    fn matrix_4_single_paste_double_app_timer_and_cancellation() {
        let mut engine = TerminalEngine::new(80, 24, 1000);
        engine.feed(b"\x1b[?1000h\x1b[?1006h");
        let modes = engine.mode_snapshot();
        let mut settings = InputSettings::default();
        settings.tui_right_click_mode = TuiRightClickMode::SinglePasteDoubleApp;

        let mut input = PaneInputState::new();
        let cell = GridCell { col: 4, row: 4 };

        // Single right-click schedules timer, then timer fires -> paste once.
        assert_eq!(
            input.mouse.handle_event(
                MouseEvent { action: MouseAction::Down(MouseButton::Right), cell, modifiers: InputModifiers::none() },
                &modes,
                &settings,
            ),
            MouseDecision::None
        );
        let sched = input.mouse.handle_event(
            MouseEvent { action: MouseAction::Up(MouseButton::Right), cell, modifiers: InputModifiers::none() },
            &modes,
            &settings,
        );
        let seq = match sched {
            MouseDecision::ScheduleRightClickPaste { seq, .. } => seq,
            other => panic!("expected timer schedule, got {other:?}"),
        };
        assert_eq!(input.mouse.on_right_click_timer(seq), MouseDecision::LocalPaste);
        assert_eq!(input.mouse.on_right_click_timer(seq), MouseDecision::None);

        // Double right-click cancels pending timer and sends app right-click pair!
        input.mouse.handle_event(
            MouseEvent { action: MouseAction::Down(MouseButton::Right), cell, modifiers: InputModifiers::none() },
            &modes,
            &settings,
        );
        let sched2 = input.mouse.handle_event(
            MouseEvent { action: MouseAction::Up(MouseButton::Right), cell, modifiers: InputModifiers::none() },
            &modes,
            &settings,
        );
        let seq2 = match sched2 {
            MouseDecision::ScheduleRightClickPaste { seq, .. } => seq,
            _ => panic!("expected second timer"),
        };
        let dbl = input.mouse.handle_event(
            MouseEvent { action: MouseAction::DoubleClick(MouseButton::Right), cell, modifiers: InputModifiers::none() },
            &modes,
            &settings,
        );
        let dbl_up = input.mouse.handle_event(
            MouseEvent { action: MouseAction::Up(MouseButton::Right), cell, modifiers: InputModifiers::none() },
            &modes,
            &settings,
        );
        assert_eq!(dbl, MouseDecision::SendBytes(b"\x1b[<2;5;5M".to_vec()));
        assert_eq!(dbl_up, MouseDecision::SendBytes(b"\x1b[<2;5;5m".to_vec()));
        // Old timer MUST be cancelled!
        assert_eq!(input.mouse.on_right_click_timer(seq2), MouseDecision::None);
    }

    #[test]
    fn matrix_5_focus_1004_kitty_push_set_query_pop_ris_and_modify_other_keys() {
        let mut engine = TerminalEngine::new(80, 24, 1000);
        let mut input = PaneInputState::new();
        let settings = InputSettings::herdr_priority();

        // Focus reporting (?1004h) deduplicates repeated focus changes.
        engine.feed(b"\x1b[?1004h");
        let m = engine.mode_snapshot();
        assert_eq!(input.on_focus_change(true, &m), Some(b"\x1b[I".to_vec()));
        assert_eq!(input.on_focus_change(true, &m), None);
        assert_eq!(input.on_focus_change(false, &m), Some(b"\x1b[O".to_vec()));

        // Kitty push (>1), query (?), set (=5;1), query (?), pop (<), query (?) — fixes upstream bug!
        let r1 = engine.feed(b"\x1b[>1u\x1b[?u");
        assert_eq!(r1, vec![b"\x1b[?1u".to_vec()]);
        let m1 = engine.mode_snapshot();
        let (k_ctrl_c, _) = input.handle_key(
            KeyEvent {
                code: KeyCode::Char('c'),
                modifiers: InputModifiers { shift: false, alt: false, ctrl: true },
                kind: KeyEventKind::Press,
                text: None,
            },
            &m1,
            &settings,
            false,
        );
        assert_eq!(k_ctrl_c, KeyDecision::SendBytes(b"\x1b[99;5u".to_vec()));

        // `CSI = 5;1 u` MUST synchronize stack top so `CSI ? u` returns `CSI ? 5 u`!
        let r2 = engine.feed(b"\x1b[=5;1u\x1b[?u");
        assert_eq!(r2, vec![b"\x1b[?5u".to_vec()]);

        // Pop returns to 0 and Ctrl+C returns to legacy 0x03!
        let r3 = engine.feed(b"\x1b[<u\x1b[?u");
        assert_eq!(r3, vec![b"\x1b[?0u".to_vec()]);
        let m0 = engine.mode_snapshot();
        let (k_legacy, _) = input.handle_key(
            KeyEvent {
                code: KeyCode::Char('c'),
                modifiers: InputModifiers { shift: false, alt: false, ctrl: true },
                kind: KeyEventKind::Press,
                text: None,
            },
            &m0,
            &settings,
            false,
        );
        assert_eq!(k_legacy, KeyDecision::SendBytes(vec![0x03]));

        // Kitty flags=3 (report event types) pairs press & release, and swallows release of locally consumed shortcut!
        engine.feed(b"\x1b[>3u");
        let m3 = engine.mode_snapshot();
        let (p3, _) = input.handle_key(
            KeyEvent {
                code: KeyCode::Char('c'),
                modifiers: InputModifiers { shift: false, alt: false, ctrl: true },
                kind: KeyEventKind::Press,
                text: None,
            },
            &m3,
            &settings,
            false,
        );
        let (u3, _) = input.handle_key(
            KeyEvent {
                code: KeyCode::Char('c'),
                modifiers: InputModifiers { shift: false, alt: false, ctrl: true },
                kind: KeyEventKind::Release,
                text: None,
            },
            &m3,
            &settings,
            false,
        );
        assert_eq!(p3, KeyDecision::SendBytes(b"\x1b[99;5u".to_vec()));
        assert_eq!(u3, KeyDecision::SendBytes(b"\x1b[99;5:3u".to_vec()));

        // Local Ctrl+Shift+V paste -> Press consumed locally, Release MUST NOT leak to app!
        let (pv, _) = input.handle_key(
            KeyEvent {
                code: KeyCode::Char('v'),
                modifiers: InputModifiers { shift: true, alt: false, ctrl: true },
                kind: KeyEventKind::Press,
                text: None,
            },
            &m3,
            &settings,
            false,
        );
        let (uv, _) = input.handle_key(
            KeyEvent {
                code: KeyCode::Char('v'),
                modifiers: InputModifiers { shift: true, alt: false, ctrl: true },
                kind: KeyEventKind::Release,
                text: None,
            },
            &m3,
            &settings,
            false,
        );
        assert_eq!(pv, KeyDecision::LocalPaste);
        assert_eq!(uv, KeyDecision::None);

        // RIS (`ESC c`) clears Kitty stack & modifyOtherKeys cleanly.
        engine.feed(b"\x1b[>4;2m\x1bc");
        let after_ris = engine.mode_snapshot();
        assert_eq!(after_ris.kitty_flags, 0);
        assert_eq!(after_ris.modify_other_keys, 0);

        // modifyOtherKeys active alone encodes Shift+Enter as CSI 27;2;13~ (and is shadowed when Kitty > 0).
        engine.feed(b"\x1b[>4;2m");
        let mmok = engine.mode_snapshot();
        let (se, _) = input.handle_key(
            KeyEvent {
                code: KeyCode::Enter,
                modifiers: InputModifiers { shift: true, alt: false, ctrl: false },
                kind: KeyEventKind::Press,
                text: None,
            },
            &mmok,
            &settings,
            false,
        );
        assert_eq!(se, KeyDecision::SendBytes(b"\x1b[27;2;13~".to_vec()));
    }

    #[test]
    fn matrix_6_osc52_write_allowed_read_blocked_and_dec2026_timeout_flush() {
        let mut engine = TerminalEngine::new(80, 24, 1000);

        // OSC 52 write emits clipboard payload; OSC 52 `?` read produces ZERO PTY writes!
        let res_w = engine.feed_with_events(b"\x1b]52;c;SGVsbG8gSGVyZHI=\x07");
        assert_eq!(res_w.clipboard_writes, vec!["Hello Herdr".to_string()]);
        let res_r = engine.feed_with_events(b"\x1b]52;c;?\x07");
        assert!(res_r.pty_writes.is_empty(), "OSC 52 read must be blocked");

        // DEC 2026 with missing end marker stays buffered until deadline, then flushes cleanly!
        let res_sync = engine.feed_with_events(b"\x1b[?2026hPENDING_SYNC_FRAME");
        assert!(res_sync.sync_deadline.is_some());
        assert_eq!(engine.visible_row_text(0), "");

        let future = Instant::now() + Duration::from_secs(1);
        let flushed = engine.flush_sync_if_expired(future);
        assert!(flushed.is_some());
        assert_eq!(engine.visible_row_text(0), "PENDING_SYNC_FRAME");
        assert!(engine.sync_deadline().is_none());
    }

    #[test]
    fn utf16_surrogate_pair_assembly_handles_emoji() {
        let mut input = PaneInputState::new();
        // 🤖 (U+1F916) = 0xD83E, 0xDD16
        assert_eq!(input.feed_utf16_unit(0xD83E), None);
        assert_eq!(input.feed_utf16_unit(0xDD16), Some('🤖'));
    }

    #[test]
    fn search_and_scroll_finds_matches_in_scrollback_and_viewport() {
        let mut engine = TerminalEngine::new(40, 4, 100);
        for i in 0..10 {
            let line = format!("line-{i} ERROR_TOKEN\r\n");
            engine.feed(line.as_bytes());
        }
        let matches = engine.search_all("error_token", false);
        assert_eq!(matches.len(), 10);
        assert!(engine.search_all("error_token", true).is_empty());

        // Scroll to the very first match in scrollback and verify it projects into visible viewport!
        engine.scroll_to_line(matches[0].grid_line);
        let vis = engine.visible_search_highlights(&matches, Some(0));
        assert!(vis.iter().any(|h| h.is_active));

        let all = engine.copy_all_text();
        assert!(all.contains("line-0 ERROR_TOKEN"));
        assert!(all.contains("line-9 ERROR_TOKEN"));
    }

    #[test]
    fn m9_1_libvterm_ai_agent_sequences_emoji_combining_and_sync_decrqm() {
        let mut engine = TerminalEngine::new(96, 24, 1000);
        // Exact startup probe from tests/test_libvterm.cpp test #1
        let res = engine.feed_with_events(concat!(
            "START|",
            "\x1b[?2026$p",
            "\x1b[?2004$p",
            "\x1b[?1004$p",
            "\x1b[?2027$p",
            "\x1b[2 q",
            "\x1b[6 q",
            "\x1b[>1u",
            "\x1b[=5;1u",
            "\x1b[?u",
            "\x1b[<u",
            "\x1b[>0c",
            "\x1b[>4;2m",
            "\x1b[4:3m",
            "\x1b[38:2::255:128:64m",
            "\x1b[58:2::0:255:0m",
            "\x1b[2m",
            "\x1b[9m",
            "CLEAN",
            "\x1b[0m",
            "|END"
        ).as_bytes());
        assert_eq!(engine.visible_row_text(0), "START|CLEAN|END");
        let joined: String = res
            .pty_writes
            .iter()
            .map(|b| String::from_utf8_lossy(b).into_owned())
            .collect();
        assert!(joined.contains("\x1b[?2026;2$y"), "DECRQM ?2026 inactive: {joined:?}");
        assert!(joined.contains("\x1b[?2004;2$y"), "DECRQM ?2004 inactive: {joined:?}");
        assert!(joined.contains("\x1b[?5u"), "Kitty query after set=5: {joined:?}");
        assert!(joined.contains("\x1b[>"), "Secondary DA response: {joined:?}");

        // Byte-by-byte UTF-8 Emoji + CJK + box drawing from test_libvterm.cpp test #2
        engine.clear_screen_and_history();
        let rich = "┌─ 🤖 AI Agent ✨ 中文测试 🔧 📁 ─┐";
        for b in rich.as_bytes() {
            engine.feed(&[*b]);
        }
        assert_eq!(engine.visible_row_text(0), rich);

        // DEC 2026 sync active query reports ?2026;1$y and renders cleanly on ?2026l
        engine.clear_screen_and_history();
        let sync_res = engine.feed_with_events(b"\x1b[?2026hSYNC_FRAME_1\x1b[?2026$p\x1b[?2026l");
        let sync_joined: String = sync_res
            .pty_writes
            .iter()
            .map(|b| String::from_utf8_lossy(b).into_owned())
            .collect();
        assert!(sync_joined.contains("\x1b[?2026;1$y"), "DECRQM ?2026 active: {sync_joined:?}");
        assert_eq!(engine.visible_row_text(0), "SYNC_FRAME_1");
    }

    #[test]
    fn m9_1_osc99_multipart_cap_and_ris_cleanup_through_engine() {
        let mut engine = TerminalEngine::new(80, 24, 100);
        // Byte-by-byte split OSC 99 multipart notification
        let part1 = b"\x1b]99;i=job1:d=0:p=title;Build\x07";
        for &b in part1 {
            let r = engine.feed_with_events(&[b]);
            assert!(r.notifications.is_empty());
        }
        let r2 = engine.feed_with_events(b"\x1b]99;i=job1:d=1:p=body;Passed\x1b\\");
        assert_eq!(r2.notifications.len(), 1);
        assert_eq!(r2.notifications[0].title, "Build");
        assert_eq!(r2.notifications[0].body, "Passed");

        // RIS (ESC c) must clear any pending partial OSC 99 fragment
        engine.feed_with_events(b"\x1b]99;i=aborted:d=0:p=title;StaleTitle\x07");
        engine.feed_with_events(b"\x1bc");
        let after_ris = engine.feed_with_events(b"\x1b]99;i=aborted:d=1:p=body;OnlyBody\x07");
        assert_eq!(after_ris.notifications.len(), 1);
        assert_eq!(after_ris.notifications[0].title, "");
        assert_eq!(after_ris.notifications[0].body, "OnlyBody");
    }

    #[test]
    fn m9_1_reflow_narrow_restore_and_alt_screen_preservation() {
        let mut engine = TerminalEngine::new(88, 16, 1000);
        let long_ascii = "ABCDEFGHIJ0123456789abcdefghij0123456789KLMNOPQRST0123456789klmnopqrst";
        let long_cjk = "你好世界测试终端放大自动换行重排功能是否完全正常工作";
        engine.feed(format!("{long_ascii}\r\n{long_cjk}\r\n").as_bytes());

        // Shrink to 40 cols, then 20 cols, then restore to 88 cols
        engine.resize(40, 16);
        engine.resize(20, 16);
        engine.resize(88, 16);
        let restored = engine.copy_all_text();
        assert!(restored.contains(long_ascii), "ASCII survived reflow: {restored}");
        assert!(restored.contains(long_cjk), "CJK survived reflow: {restored}");

        // Resize while in alt screen preserves primary screen content
        engine.feed(b"\x1b[?1049h\x1b[HALT_SCREEN_CONTENT");
        engine.resize(50, 16);
        engine.feed(b"\x1b[?1049l");
        engine.resize(88, 16);
        let after_alt = engine.copy_all_text();
        assert!(after_alt.contains(long_ascii) && after_alt.contains(long_cjk));
    }
}
