//! Scrollback + visible-screen text search for `TerminalEngine` (Task 2.2).

/// Single match located inside the terminal grid.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub struct SearchMatch {
    /// Grid `Line` index (`-(history_size as i32) .. (rows as i32)`).
    pub grid_line: i32,
    /// Inclusive 0-based start column.
    pub col_start: usize,
    /// Exclusive 0-based end column.
    pub col_end: usize,
}

/// Match projected into the currently visible viewport (`0..rows`) for GDI highlight rendering.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub struct VisibleSearchHighlight {
    pub row: usize,
    pub col_start: usize,
    pub col_end: usize,
    pub is_active: bool,
}
