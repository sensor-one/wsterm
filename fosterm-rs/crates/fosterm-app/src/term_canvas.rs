//! Pure Win32 GDI double-buffered ClearType terminal renderer & input adapter (`FOSTermCanvas`).
//!
//! Architecture constraints enforced:
//! - Holds ZERO mutable raw pointers to `TerminalEngine` (renders strictly from an immutable
//!   `TerminalSnapshot` pushed by the pane controller).
//! - Holds ZERO shared cross-tab byte/command buffers; every Win32 input/mouse/wheel/focus/resize
//!   event is dispatched synchronously (`SendMessageW`) to the parent main window so target
//!   ownership is locked at the exact instant the event occurs.
//! - Properly handles `WM_SYSKEYDOWN`/`WM_SYSKEYUP` (Alt+key without triggering menu bar),
//!   `WM_CHAR` raw UTF-16 units (for surrogate pair assembly), `WM_CONTEXTMENU` suppression,
//!   `WM_MOUSEWHEEL` screen-to-client coordinate conversion, and `WM_CAPTURECHANGED`.

#![allow(unsafe_code)]

use crate::win_util::{create_mono_font, rgb, rgb_arr, to_wide, window_dpi};
use fosterm_term::{
    GridCell, InputModifiers, KeyCode, KeyEvent, KeyEventKind, MouseAction, MouseButton,
    MouseEvent, TerminalSnapshot, VisibleSearchHighlight, DEFAULT_BG,
};
use std::ptr;
use windows_sys::Win32::Foundation::{HINSTANCE, HWND, LPARAM, LRESULT, POINT, RECT, WPARAM};
use windows_sys::Win32::Graphics::Gdi::{
    BeginPaint, BitBlt, ClientToScreen, CreateCompatibleBitmap, CreateCompatibleDC,
    CreateSolidBrush, DeleteDC, DeleteObject, EndPaint, ExtTextOutW, FillRect, FrameRect, GetDC,
    GetTextMetricsW, InvalidateRect, ReleaseDC, ScreenToClient, SelectObject, SetBkColor,
    SetBkMode, SetTextColor, ETO_OPAQUE, HFONT, OPAQUE, PAINTSTRUCT, SRCCOPY, TEXTMETRICW,
};
use windows_sys::Win32::UI::Input::Ime::{
    ImmGetContext, ImmReleaseContext, ImmSetCompositionWindow, CFS_POINT, COMPOSITIONFORM,
};
use windows_sys::Win32::UI::Input::KeyboardAndMouse::{
    GetKeyState, ReleaseCapture, SetCapture, SetFocus, VK_BACK, VK_CONTROL, VK_DELETE, VK_DOWN,
    VK_END, VK_ESCAPE, VK_F1, VK_F10, VK_F11, VK_F12, VK_F2, VK_F3, VK_F4, VK_F5, VK_F6, VK_F7,
    VK_F8, VK_F9, VK_HOME, VK_INSERT, VK_LEFT, VK_MENU, VK_NEXT, VK_PRIOR, VK_RETURN, VK_RIGHT,
    VK_SHIFT, VK_TAB, VK_UP,
};
use windows_sys::Win32::UI::WindowsAndMessaging::{
    CreateWindowExW, DefWindowProcW, GetClientRect, GetWindowLongPtrW, LoadCursorW, RegisterClassW,
    SendMessageW, SetWindowLongPtrW, CS_DBLCLKS, GWLP_USERDATA, IDC_IBEAM, WM_APP,
    WM_CAPTURECHANGED, WM_CHAR, WM_CONTEXTMENU, WM_DESTROY, WM_ERASEBKGND,
    WM_IME_STARTCOMPOSITION, WM_KEYDOWN, WM_KEYUP, WM_KILLFOCUS, WM_LBUTTONDBLCLK, WM_LBUTTONDOWN,
    WM_LBUTTONUP, WM_MBUTTONDOWN, WM_MBUTTONUP, WM_MOUSEMOVE, WM_MOUSEWHEEL, WM_PAINT,
    WM_RBUTTONDBLCLK, WM_RBUTTONDOWN, WM_RBUTTONUP, WM_SETFOCUS, WM_SIZE, WM_SYSCHAR,
    WM_SYSKEYDOWN, WM_SYSKEYUP, WNDCLASSW, WS_CHILD, WS_TABSTOP, WS_VISIBLE,
};

pub const CANVAS_CLASS: &str = "FOSTermCanvas";

/// Synchronous notification sent to `parent_hwnd` (`lparam` = `*const CanvasEvent`).
pub const WM_CANVAS_EVENT: u32 = WM_APP + 20;

#[derive(Debug, Clone)]
pub enum CanvasEvent {
    Resize { cols: u16, rows: u16, cell_w: u16, cell_h: u16 },
    FocusChanged(bool),
    CaptureLost,
    Key(KeyEvent),
    Utf16Char { unit: u16 },
    Mouse(MouseEvent),
    /// Ctrl+MouseWheel zoom delta (`+1` zoom in, `-1` zoom out).
    Zoom(i32),
}

pub struct CanvasState {
    pub parent_hwnd: HWND,
    pub pane_id: u64,
    pub is_focused_split: bool,
    pub font_family: String,
    pub font_pt: i32,
    pub font_normal: HFONT,
    pub font_bold: HFONT,
    pub cell_w: i32,
    pub cell_h: i32,
    pub snapshot: Option<TerminalSnapshot>,
    pub selection: Option<(GridCell, GridCell)>,
    pub search_highlights: Vec<VisibleSearchHighlight>,
    pub last_cols: u16,
    pub last_rows: u16,
}

impl CanvasState {
    pub fn new(parent_hwnd: HWND, pane_id: u64, font_family: String, font_pt: i32) -> Self {
        Self {
            parent_hwnd,
            pane_id,
            is_focused_split: false,
            font_family,
            font_pt,
            font_normal: ptr::null_mut(),
            font_bold: ptr::null_mut(),
            cell_w: 8,
            cell_h: 16,
            snapshot: None,
            selection: None,
            search_highlights: Vec::new(),
            last_cols: 80,
            last_rows: 24,
        }
    }

    pub fn set_snapshot(
        &mut self,
        snap: Option<TerminalSnapshot>,
        selection: Option<(GridCell, GridCell)>,
        search_highlights: Vec<VisibleSearchHighlight>,
    ) {
        self.snapshot = snap;
        self.selection = selection;
        self.search_highlights = search_highlights;
    }

    /// Screen coordinates right below the terminal cursor for anchoring the autocomplete popup.
    pub fn cursor_screen_pos(&self, hwnd: HWND) -> Option<(i32, i32)> {
        let snap = self.snapshot.as_ref()?;
        let mut pt = POINT {
            x: 4 + snap.cursor_col as i32 * self.cell_w,
            y: 4 + (snap.cursor_row as i32 + 1) * self.cell_h + 2,
        };
        unsafe {
            ClientToScreen(hwnd, &mut pt);
        }
        Some((pt.x, pt.y))
    }

    pub fn rebuild_fonts(&mut self, hwnd: HWND) {
        unsafe {
            if !self.font_normal.is_null() {
                DeleteObject(self.font_normal);
            }
            if !self.font_bold.is_null() {
                DeleteObject(self.font_bold);
            }
            let dpi = window_dpi(hwnd);
            self.font_normal = create_mono_font(dpi, self.font_pt, false, &self.font_family);
            self.font_bold = create_mono_font(dpi, self.font_pt, true, &self.font_family);

            let hdc = GetDC(hwnd);
            let old = SelectObject(hdc, self.font_normal);
            let mut tm: TEXTMETRICW = std::mem::zeroed();
            GetTextMetricsW(hdc, &mut tm);
            SelectObject(hdc, old);
            ReleaseDC(hwnd, hdc);

            self.cell_w = tm.tmAveCharWidth.max(6);
            self.cell_h = (tm.tmHeight + tm.tmExternalLeading).max(12);
        }
    }

    pub fn measure_grid(&mut self, hwnd: HWND) -> (u16, u16) {
        let mut rc = RECT { left: 0, top: 0, right: 0, bottom: 0 };
        unsafe { GetClientRect(hwnd, &mut rc) };
        let pad = 4;
        let w = (rc.right - rc.left - pad * 2).max(self.cell_w * 2);
        let h = (rc.bottom - rc.top - pad * 2).max(self.cell_h);
        let cols = (w / self.cell_w.max(1)).clamp(2, 500) as u16;
        let rows = (h / self.cell_h.max(1)).clamp(1, 200) as u16;
        self.last_cols = cols;
        self.last_rows = rows;
        (cols, rows)
    }

    fn point_to_cell(&self, x: i32, y: i32) -> GridCell {
        let pad = 4;
        let max_col = self.last_cols.saturating_sub(1) as usize;
        let max_row = self.last_rows.saturating_sub(1) as usize;
        let col = (((x - pad).max(0) / self.cell_w.max(1)) as usize).min(max_col);
        let row = (((y - pad).max(0) / self.cell_h.max(1)) as usize).min(max_row);
        GridCell { col, row }
    }

    fn is_selected(&self, row: usize, col: usize) -> bool {
        let Some((s, e)) = self.selection else {
            return false;
        };
        if row < s.row || row > e.row {
            return false;
        }
        if s.row == e.row {
            col >= s.col && col <= e.col
        } else if row == s.row {
            col >= s.col
        } else if row == e.row {
            col <= e.col
        } else {
            true
        }
    }

    fn search_highlight_at(&self, row: usize, col: usize) -> Option<bool> {
        for h in &self.search_highlights {
            if h.row == row && col >= h.col_start && col < h.col_end {
                return Some(h.is_active);
            }
        }
        None
    }

    fn emit_sync(&self, ev: CanvasEvent) {
        unsafe {
            SendMessageW(
                self.parent_hwnd,
                WM_CANVAS_EVENT,
                self.pane_id as usize,
                &ev as *const CanvasEvent as isize,
            );
        }
    }

    fn paint(&self, hwnd: HWND) {
        unsafe {
            let mut ps: PAINTSTRUCT = std::mem::zeroed();
            let hdc = BeginPaint(hwnd, &mut ps);
            let mut rc = RECT { left: 0, top: 0, right: 0, bottom: 0 };
            GetClientRect(hwnd, &mut rc);
            let width = (rc.right - rc.left).max(1);
            let height = (rc.bottom - rc.top).max(1);

            let mem_dc = CreateCompatibleDC(hdc);
            let mem_bmp = CreateCompatibleBitmap(hdc, width, height);
            let old_bmp = SelectObject(mem_dc, mem_bmp);

            let default_bg = rgb_arr(DEFAULT_BG);
            let bg_brush = CreateSolidBrush(default_bg);
            FillRect(mem_dc, &rc, bg_brush);
            DeleteObject(bg_brush);

            if let Some(snap) = self.snapshot.as_ref() {
                let pad = 4i32;
                let sel_bg = rgb(38, 79, 120);
                let sel_fg = rgb(255, 255, 255);

                SetBkMode(mem_dc, OPAQUE as i32);
                let old_font = SelectObject(mem_dc, self.font_normal);
                let mut cur_bold = false;

                for (r, row) in snap.cells.iter().enumerate() {
                    let y = pad + r as i32 * self.cell_h;
                    if y >= height {
                        break;
                    }
                    let mut c = 0usize;
                    while c < row.len() {
                        let cell = &row[c];
                        if cell.wide_spacer {
                            c += 1;
                            continue;
                        }
                        let selected = self.is_selected(r, c);
                        let search_hl = self.search_highlight_at(r, c);
                        let (fg, bg) = if selected {
                            (sel_fg, sel_bg)
                        } else if let Some(is_active) = search_hl {
                            (
                                rgb(255, 255, 255),
                                if is_active { rgb(208, 108, 22) } else { rgb(120, 90, 20) },
                            )
                        } else {
                            let fg = if cell.dim {
                                rgb(
                                    (cell.fg[0] as u16 * 65 / 100) as u8,
                                    (cell.fg[1] as u16 * 65 / 100) as u8,
                                    (cell.fg[2] as u16 * 65 / 100) as u8,
                                )
                            } else {
                                rgb_arr(cell.fg)
                            };
                            (fg, rgb_arr(cell.bg))
                        };
                        let bold = cell.bold;

                        let run_start_col = c;
                        let mut utf16_run: Vec<u16> = Vec::with_capacity(64);
                        let mut dx_run: Vec<i32> = Vec::with_capacity(64);
                        let mut run_cols = 0i32;

                        while c < row.len() {
                            let cur = &row[c];
                            if cur.wide_spacer {
                                c += 1;
                                continue;
                            }
                            let cur_sel = self.is_selected(r, c);
                            let cur_shl = self.search_highlight_at(r, c);
                            let (cur_fg, cur_bg) = if cur_sel {
                                (sel_fg, sel_bg)
                            } else if let Some(is_active) = cur_shl {
                                (
                                    rgb(255, 255, 255),
                                    if is_active { rgb(208, 108, 22) } else { rgb(120, 90, 20) },
                                )
                            } else {
                                let cf = if cur.dim {
                                    rgb(
                                        (cur.fg[0] as u16 * 65 / 100) as u8,
                                        (cur.fg[1] as u16 * 65 / 100) as u8,
                                        (cur.fg[2] as u16 * 65 / 100) as u8,
                                    )
                                } else {
                                    rgb_arr(cur.fg)
                                };
                                (cf, rgb_arr(cur.bg))
                            };
                            if cur_fg != fg || cur_bg != bg || cur.bold != bold {
                                break;
                            }

                            let ch = if cur.c == '\0' { ' ' } else { cur.c };
                            let col_span = if cur.wide { 2 } else { 1 };
                            let mut enc = [0u16; 2];
                            let units = ch.encode_utf16(&mut enc);
                            if units.len() == 1 {
                                utf16_run.push(units[0]);
                                dx_run.push(self.cell_w * col_span);
                            } else {
                                utf16_run.push(units[0]);
                                utf16_run.push(units[1]);
                                dx_run.push(self.cell_w * col_span);
                                dx_run.push(0);
                            }
                            run_cols += col_span;
                            c += if cur.wide { 2 } else { 1 };
                        }

                        if !utf16_run.is_empty() {
                            if bold != cur_bold {
                                SelectObject(
                                    mem_dc,
                                    if bold { self.font_bold } else { self.font_normal },
                                );
                                cur_bold = bold;
                            }
                            let x = pad + run_start_col as i32 * self.cell_w;
                            let run_rc = RECT {
                                left: x,
                                top: y,
                                right: x + run_cols * self.cell_w,
                                bottom: y + self.cell_h,
                            };
                            SetTextColor(mem_dc, fg);
                            SetBkColor(mem_dc, bg);
                            ExtTextOutW(
                                mem_dc,
                                x,
                                y,
                                ETO_OPAQUE,
                                &run_rc,
                                utf16_run.as_ptr(),
                                utf16_run.len() as u32,
                                dx_run.as_ptr(),
                            );
                        }
                    }
                }

                if snap.cursor_visible {
                    let cx = pad + snap.cursor_col as i32 * self.cell_w;
                    let cy = pad + snap.cursor_row as i32 * self.cell_h;
                    let cur_rc = RECT {
                        left: cx,
                        top: cy,
                        right: cx + self.cell_w,
                        bottom: cy + self.cell_h,
                    };
                    let cur_brush = CreateSolidBrush(rgb(212, 212, 212));
                    FrameRect(mem_dc, &cur_rc, cur_brush);
                    let bar_rc = RECT {
                        left: cx,
                        top: (cy + self.cell_h - 3).max(cy),
                        right: cx + self.cell_w,
                        bottom: cy + self.cell_h,
                    };
                    FillRect(mem_dc, &bar_rc, cur_brush);
                    DeleteObject(cur_brush);
                }

                SelectObject(mem_dc, old_font);
            }

            if self.is_focused_split {
                let focus_br = CreateSolidBrush(rgb(0, 122, 204));
                FrameRect(mem_dc, &rc, focus_br);
                let inner = RECT {
                    left: rc.left + 1,
                    top: rc.top + 1,
                    right: (rc.right - 1).max(rc.left + 1),
                    bottom: (rc.bottom - 1).max(rc.top + 1),
                };
                FrameRect(mem_dc, &inner, focus_br);
                DeleteObject(focus_br);
            }

            BitBlt(hdc, 0, 0, width, height, mem_dc, 0, 0, SRCCOPY);
            SelectObject(mem_dc, old_bmp);
            DeleteObject(mem_bmp);
            DeleteDC(mem_dc);
            EndPaint(hwnd, &ps);
        }
    }
}

impl Drop for CanvasState {
    fn drop(&mut self) {
        unsafe {
            if !self.font_normal.is_null() {
                DeleteObject(self.font_normal);
            }
            if !self.font_bold.is_null() {
                DeleteObject(self.font_bold);
            }
        }
    }
}

pub fn register_canvas_class(hinst: HINSTANCE) {
    let class_name = to_wide(CANVAS_CLASS);
    unsafe {
        let wc = WNDCLASSW {
            style: CS_DBLCLKS,
            lpfnWndProc: Some(canvas_wnd_proc),
            cbClsExtra: 0,
            cbWndExtra: 0,
            hInstance: hinst,
            hIcon: ptr::null_mut(),
            hCursor: LoadCursorW(ptr::null_mut(), IDC_IBEAM),
            hbrBackground: ptr::null_mut(),
            lpszMenuName: ptr::null(),
            lpszClassName: class_name.as_ptr(),
        };
        RegisterClassW(&wc);
    }
}

pub fn create_canvas_window(hinst: HINSTANCE, parent: HWND, state: Box<CanvasState>) -> HWND {
    let class_name = to_wide(CANVAS_CLASS);
    let raw = Box::into_raw(state);
    unsafe {
        let hwnd = CreateWindowExW(
            0,
            class_name.as_ptr(),
            ptr::null(),
            WS_CHILD | WS_VISIBLE | WS_TABSTOP,
            0,
            0,
            640,
            400,
            parent,
            ptr::null_mut(),
            hinst,
            ptr::null(),
        );
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, raw as isize);
        (*raw).rebuild_fonts(hwnd);
        hwnd
    }
}

pub fn canvas_state_mut(hwnd: HWND) -> Option<&'static mut CanvasState> {
    unsafe {
        let ptr = GetWindowLongPtrW(hwnd, GWLP_USERDATA) as *mut CanvasState;
        if ptr.is_null() { None } else { Some(&mut *ptr) }
    }
}

pub fn invalidate_canvas(hwnd: HWND) {
    unsafe {
        InvalidateRect(hwnd, ptr::null(), 0);
    }
}

fn key_down(vk: u16) -> bool {
    unsafe { (GetKeyState(vk as i32) as u16 & 0x8000) != 0 }
}

fn current_modifiers() -> InputModifiers {
    InputModifiers {
        shift: key_down(VK_SHIFT),
        alt: key_down(VK_MENU),
        ctrl: key_down(VK_CONTROL),
    }
}

fn vk_to_keycode(vk: u16, mods: InputModifiers) -> Option<KeyCode> {
    match vk {
        VK_RETURN => Some(KeyCode::Enter),
        VK_TAB => Some(KeyCode::Tab),
        VK_BACK => Some(KeyCode::Backspace),
        VK_ESCAPE => Some(KeyCode::Escape),
        VK_UP => Some(KeyCode::Up),
        VK_DOWN => Some(KeyCode::Down),
        VK_LEFT => Some(KeyCode::Left),
        VK_RIGHT => Some(KeyCode::Right),
        VK_HOME => Some(KeyCode::Home),
        VK_END => Some(KeyCode::End),
        VK_INSERT => Some(KeyCode::Insert),
        VK_DELETE => Some(KeyCode::Delete),
        VK_PRIOR => Some(KeyCode::PageUp),
        VK_NEXT => Some(KeyCode::PageDown),
        VK_F1 => Some(KeyCode::F(1)),
        VK_F2 => Some(KeyCode::F(2)),
        VK_F3 => Some(KeyCode::F(3)),
        VK_F4 => Some(KeyCode::F(4)),
        VK_F5 => Some(KeyCode::F(5)),
        VK_F6 => Some(KeyCode::F(6)),
        VK_F7 => Some(KeyCode::F(7)),
        VK_F8 => Some(KeyCode::F(8)),
        VK_F9 => Some(KeyCode::F(9)),
        VK_F10 => Some(KeyCode::F(10)),
        VK_F11 => Some(KeyCode::F(11)),
        VK_F12 => Some(KeyCode::F(12)),
        // Map ASCII letter/digit keys directly when Ctrl or Alt is held (so Ctrl+B / Alt+X never rely on WM_CHAR).
        0x41..=0x5A if mods.ctrl || mods.alt => {
            let c = if mods.shift { vk as u8 as char } else { (vk as u8 as char).to_ascii_lowercase() };
            Some(KeyCode::Char(c))
        }
        0x30..=0x39 if mods.ctrl || mods.alt => Some(KeyCode::Char(vk as u8 as char)),
        0xDB if mods.ctrl || mods.alt => Some(KeyCode::Char('[')),
        0xDC if mods.ctrl || mods.alt => Some(KeyCode::Char('\\')),
        0xDD if mods.ctrl || mods.alt => Some(KeyCode::Char(']')),
        0x20 if mods.ctrl || mods.alt => Some(KeyCode::Char(' ')),
        _ => None,
    }
}

unsafe extern "system" fn canvas_wnd_proc(
    hwnd: HWND,
    msg: u32,
    wparam: WPARAM,
    lparam: LPARAM,
) -> LRESULT {
    let state_ptr = GetWindowLongPtrW(hwnd, GWLP_USERDATA) as *mut CanvasState;
    if state_ptr.is_null() {
        return DefWindowProcW(hwnd, msg, wparam, lparam);
    }
    let state = &mut *state_ptr;

    match msg {
        WM_ERASEBKGND => 1,
        WM_PAINT => {
            state.paint(hwnd);
            0
        }
        WM_SIZE => {
            let (cols, rows) = state.measure_grid(hwnd);
            state.emit_sync(CanvasEvent::Resize {
                cols,
                rows,
                cell_w: state.cell_w.max(1) as u16,
                cell_h: state.cell_h.max(1) as u16,
            });
            InvalidateRect(hwnd, ptr::null(), 0);
            0
        }
        WM_SETFOCUS => {
            state.emit_sync(CanvasEvent::FocusChanged(true));
            InvalidateRect(hwnd, ptr::null(), 0);
            0
        }
        WM_KILLFOCUS => {
            state.emit_sync(CanvasEvent::FocusChanged(false));
            InvalidateRect(hwnd, ptr::null(), 0);
            0
        }
        WM_CAPTURECHANGED => {
            state.emit_sync(CanvasEvent::CaptureLost);
            0
        }
        WM_CONTEXTMENU => {
            // Suppress default Windows context menu; all right-click actions go through MouseInputState.
            0
        }
        WM_IME_STARTCOMPOSITION => {
            if let Some(snap) = state.snapshot.as_ref() {
                let himc = ImmGetContext(hwnd);
                if !himc.is_null() {
                    let cf = COMPOSITIONFORM {
                        dwStyle: CFS_POINT,
                        ptCurrentPos: POINT {
                            x: 4 + snap.cursor_col as i32 * state.cell_w,
                            y: 4 + snap.cursor_row as i32 * state.cell_h,
                        },
                        rcArea: RECT { left: 0, top: 0, right: 0, bottom: 0 },
                    };
                    ImmSetCompositionWindow(himc, &cf);
                    ImmReleaseContext(hwnd, himc);
                }
            }
            DefWindowProcW(hwnd, msg, wparam, lparam)
        }
        WM_LBUTTONDOWN | WM_RBUTTONDOWN | WM_MBUTTONDOWN => {
            SetFocus(hwnd);
            SetCapture(hwnd);
            let x = (lparam as i32 & 0xFFFF) as i16 as i32;
            let y = ((lparam as i32 >> 16) & 0xFFFF) as i16 as i32;
            let btn = match msg {
                WM_LBUTTONDOWN => MouseButton::Left,
                WM_RBUTTONDOWN => MouseButton::Right,
                _ => MouseButton::Middle,
            };
            state.emit_sync(CanvasEvent::Mouse(MouseEvent {
                action: MouseAction::Down(btn),
                cell: state.point_to_cell(x, y),
                modifiers: current_modifiers(),
            }));
            0
        }
        WM_LBUTTONDBLCLK | WM_RBUTTONDBLCLK => {
            SetFocus(hwnd);
            let x = (lparam as i32 & 0xFFFF) as i16 as i32;
            let y = ((lparam as i32 >> 16) & 0xFFFF) as i16 as i32;
            let btn = if msg == WM_LBUTTONDBLCLK {
                MouseButton::Left
            } else {
                MouseButton::Right
            };
            state.emit_sync(CanvasEvent::Mouse(MouseEvent {
                action: MouseAction::DoubleClick(btn),
                cell: state.point_to_cell(x, y),
                modifiers: current_modifiers(),
            }));
            0
        }
        WM_MOUSEMOVE => {
            let x = (lparam as i32 & 0xFFFF) as i16 as i32;
            let y = ((lparam as i32 >> 16) & 0xFFFF) as i16 as i32;
            state.emit_sync(CanvasEvent::Mouse(MouseEvent {
                action: MouseAction::Move,
                cell: state.point_to_cell(x, y),
                modifiers: current_modifiers(),
            }));
            0
        }
        WM_LBUTTONUP | WM_RBUTTONUP | WM_MBUTTONUP => {
            ReleaseCapture();
            let x = (lparam as i32 & 0xFFFF) as i16 as i32;
            let y = ((lparam as i32 >> 16) & 0xFFFF) as i16 as i32;
            let btn = match msg {
                WM_LBUTTONUP => MouseButton::Left,
                WM_RBUTTONUP => MouseButton::Right,
                _ => MouseButton::Middle,
            };
            state.emit_sync(CanvasEvent::Mouse(MouseEvent {
                action: MouseAction::Up(btn),
                cell: state.point_to_cell(x, y),
                modifiers: current_modifiers(),
            }));
            0
        }
        WM_MOUSEWHEEL => {
            let delta = ((wparam >> 16) & 0xFFFF) as i16 as i32;
            let mods = current_modifiers();
            if mods.ctrl && !mods.alt && !mods.shift {
                let step = if delta > 0 { 1 } else if delta < 0 { -1 } else { 0 };
                if step != 0 {
                    state.emit_sync(CanvasEvent::Zoom(step));
                }
                return 0;
            }
            // WM_MOUSEWHEEL delivers screen coordinates; convert to client coordinates before cell hit-test!
            let mut pt = POINT {
                x: (lparam as i32 & 0xFFFF) as i16 as i32,
                y: ((lparam as i32 >> 16) & 0xFFFF) as i16 as i32,
            };
            ScreenToClient(hwnd, &mut pt);
            state.emit_sync(CanvasEvent::Mouse(MouseEvent {
                action: MouseAction::Wheel(delta),
                cell: state.point_to_cell(pt.x, pt.y),
                modifiers: mods,
            }));
            0
        }
        WM_KEYDOWN | WM_SYSKEYDOWN => {
            let vk = wparam as u16;
            let mods = current_modifiers();
            // Let Alt+F4 close window normally.
            if msg == WM_SYSKEYDOWN && vk == VK_F4 {
                return DefWindowProcW(hwnd, msg, wparam, lparam);
            }
            let is_repeat = (lparam & (1 << 30)) != 0;
            if let Some(code) = vk_to_keycode(vk, mods) {
                state.emit_sync(CanvasEvent::Key(KeyEvent {
                    code,
                    modifiers: mods,
                    kind: if is_repeat { KeyEventKind::Repeat } else { KeyEventKind::Press },
                    text: None,
                }));
                return 0;
            }
            // Swallow plain Alt press/syskey to avoid menu-bar focus hijack while inside terminal.
            if msg == WM_SYSKEYDOWN && vk != VK_MENU {
                return 0;
            }
            DefWindowProcW(hwnd, msg, wparam, lparam)
        }
        WM_KEYUP | WM_SYSKEYUP => {
            let vk = wparam as u16;
            let mods = current_modifiers();
            if let Some(code) = vk_to_keycode(vk, mods) {
                state.emit_sync(CanvasEvent::Key(KeyEvent {
                    code,
                    modifiers: mods,
                    kind: KeyEventKind::Release,
                    text: None,
                }));
                return 0;
            }
            DefWindowProcW(hwnd, msg, wparam, lparam)
        }
        WM_CHAR => {
            let unit = (wparam & 0xFFFF) as u16;
            // Control chars (< 0x20) & DEL (0x7F) are handled deterministically in WM_KEYDOWN.
            if unit >= 0x20 && unit != 0x7F {
                let mods = current_modifiers();
                // Avoid double-sending Ctrl+key / Alt+key already emitted by WM_KEYDOWN (allow AltGr = Ctrl+Alt).
                if !(mods.ctrl ^ mods.alt) {
                    state.emit_sync(CanvasEvent::Utf16Char { unit });
                }
            }
            0
        }
        WM_SYSCHAR => {
            // Suppress menu beep on Alt+<key> already handled in WM_SYSKEYDOWN.
            0
        }
        WM_DESTROY => {
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
            drop(Box::from_raw(state_ptr));
            0
        }
        _ => DefWindowProcW(hwnd, msg, wparam, lparam),
    }
}
