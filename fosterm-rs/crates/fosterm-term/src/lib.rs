//! Terminal emulation, output highlighting, and command-line tracking for FOSTerm.

pub mod highlight;

use alacritty_terminal::event::{Event, EventListener};
use alacritty_terminal::grid::{Dimensions, Scroll};
use alacritty_terminal::index::{Column, Line, Point};
use alacritty_terminal::term::cell::Flags as CellFlags;
use alacritty_terminal::term::{Config as TermConfig, Term, TermMode};
use alacritty_terminal::vte::ansi::{Color as AnsiColor, NamedColor, Processor, Rgb};
use fosterm_core::{SshPathResolver, SshPathState};
use std::sync::{Arc, Mutex};

pub use highlight::{HighlightKind, HighlightSpan, OutputHighlighter};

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

#[derive(Default)]
struct SharedEvents {
    pty_writes: Vec<Vec<u8>>,
    title: Option<String>,
    bell: bool,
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
                _ => {}
            }
        }
    }
}

/// Default dark terminal 16-color ANSI palette (WindTerm / VS Code aligned).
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

/// Core terminal state machine wrapping `alacritty_terminal`.
pub struct TerminalEngine {
    term: Term<TermEventProxy>,
    parser: Processor,
    events: TermEventProxy,
    path_state: SshPathState,
    osc7_buffer: Vec<u8>,
    in_osc7: bool,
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
        let term = Term::new(cfg, &TermDimensions { cols, lines: rows }, events.clone());
        Self {
            term,
            parser: Processor::new(),
            events,
            path_state: SshPathState::default(),
            osc7_buffer: Vec::new(),
            in_osc7: false,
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

    pub fn resize(&mut self, cols: usize, rows: usize) {
        let cols = cols.max(2);
        let rows = rows.max(1);
        if cols == self.cols && rows == self.rows {
            return;
        }
        self.cols = cols;
        self.rows = rows;
        self.term.resize(TermDimensions { cols, lines: rows });
    }

    /// Feed raw bytes received from SSH / Serial / Local PTY into the VT emulator.
    /// Returns any automatic terminal replies (e.g., DA/DSR) that should be written back.
    pub fn feed(&mut self, bytes: &[u8]) -> Vec<Vec<u8>> {
        self.sniff_osc7(bytes);
        self.parser.advance(&mut self.term, bytes);
        self.update_prompt_cwd_heuristic();
        if let Ok(mut guard) = self.events.shared.lock() {
            std::mem::take(&mut guard.pty_writes)
        } else {
            Vec::new()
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
    /// applied ONLY on the primary screen, never inside alt-screen TUI apps like vim/htop).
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

    fn sniff_osc7(&mut self, bytes: &[u8]) {
        // Lightweight streaming scanner for `ESC ] 7 ; <uri> BEL` or `ESC ] 7 ; <uri> ESC \`.
        let mut i = 0;
        while i < bytes.len() {
            let b = bytes[i];
            if !self.in_osc7 {
                if b == 0x1b && i + 3 < bytes.len() && bytes[i + 1] == b']' && bytes[i + 2] == b'7' && bytes[i + 3] == b';' {
                    self.in_osc7 = true;
                    self.osc7_buffer.clear();
                    i += 4;
                    continue;
                }
            } else {
                if b == 0x07 {
                    let uri = String::from_utf8_lossy(&self.osc7_buffer).into_owned();
                    SshPathResolver::apply_osc7(&mut self.path_state, &uri);
                    self.osc7_buffer.clear();
                    self.in_osc7 = false;
                } else if b == 0x1b && i + 1 < bytes.len() && bytes[i + 1] == b'\\' {
                    let uri = String::from_utf8_lossy(&self.osc7_buffer).into_owned();
                    SshPathResolver::apply_osc7(&mut self.path_state, &uri);
                    self.osc7_buffer.clear();
                    self.in_osc7 = false;
                    i += 2;
                    continue;
                } else if self.osc7_buffer.len() < 4096 {
                    self.osc7_buffer.push(b);
                } else {
                    self.osc7_buffer.clear();
                    self.in_osc7 = false;
                }
            }
            i += 1;
        }
    }

    fn update_prompt_cwd_heuristic(&mut self) {
        if self.is_alt_screen() || self.path_state.osc7_cwd.is_some() {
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
            NamedColor::Foreground | NamedColor::BrightForeground | NamedColor::DimForeground => DEFAULT_FG,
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
        // Enable DECCKM (ESC[?1h) on primary screen -> highlighting MUST remain active!
        engine.feed(b"\x1b[?1hERROR failed at 10.0.0.1");
        let snap = engine.snapshot(true);
        assert!(!snap.alt_screen);
        assert!(snap.app_cursor);
        assert_eq!(snap.cells[0][0].fg, HighlightKind::Error.rgb());

        // Enter alt screen -> highlighting MUST be suppressed.
        engine.feed(b"\x1b[?1049hERROR inside vim");
        let snap_alt = engine.snapshot(true);
        assert!(snap_alt.alt_screen);
        assert_eq!(snap_alt.cells[0][0].fg, DEFAULT_FG);
    }

    #[test]
    fn osc7_updates_cwd_with_percent_decoding() {
        let mut engine = TerminalEngine::new(80, 24, 1000);
        engine.feed(b"\x1b]7;file://devbox/srv/my%20app\x07");
        assert_eq!(engine.current_cwd(), Some("/srv/my app"));
    }
}
