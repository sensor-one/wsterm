//! SecureCRT-style compact Win32 Tab Strip (`FOSTermTabStrip`).
//!
//! Features:
//! - Connection status dot (green/amber/red) + elided title within `[min_w, max_w]`
//! - Close (`×`) button on each tab + `+` button to open a local shell
//! - Click to activate, middle-click to close, horizontal drag to reorder

#![allow(unsafe_code)]

use crate::win_util::{create_ui_font, rgb, scale_px, to_wide, window_dpi};
use std::ptr;
use windows_sys::Win32::Foundation::{HINSTANCE, HWND, LPARAM, LRESULT, RECT, WPARAM};
use windows_sys::Win32::Graphics::Gdi::{
    BeginPaint, BitBlt, CreateCompatibleBitmap, CreateCompatibleDC, CreateSolidBrush, DeleteDC,
    DeleteObject, DrawTextW, EndPaint, FillRect, InvalidateRect, MoveToEx, LineTo, CreatePen,
    SelectObject, SetBkMode, SetTextColor, DT_CENTER, DT_END_ELLIPSIS, DT_LEFT, DT_NOPREFIX,
    DT_SINGLELINE, DT_VCENTER, HFONT, PAINTSTRUCT, PS_SOLID, SRCCOPY, TRANSPARENT,
};
use windows_sys::Win32::UI::Input::KeyboardAndMouse::{ReleaseCapture, SetCapture};
use windows_sys::Win32::UI::WindowsAndMessaging::{
    CreateWindowExW, DefWindowProcW, GetClientRect, GetWindowLongPtrW, LoadCursorW, PostMessageW,
    RegisterClassW, SetWindowLongPtrW, CS_HREDRAW, CS_VREDRAW, GWLP_USERDATA, IDC_ARROW, WM_APP,
    WM_DESTROY, WM_ERASEBKGND, WM_LBUTTONDOWN, WM_LBUTTONUP, WM_MBUTTONUP, WM_MOUSEMOVE, WM_PAINT,
    WM_RBUTTONUP, WNDCLASSW, WS_CHILD, WS_VISIBLE,
};

pub const TAB_STRIP_CLASS: &str = "FOSTermTabStrip";

pub const WM_TAB_ACTIVATE: u32 = WM_APP + 30;
pub const WM_TAB_CLOSE: u32 = WM_APP + 31;
pub const WM_TAB_NEW: u32 = WM_APP + 32;
pub const WM_TAB_REORDER: u32 = WM_APP + 33;
pub const WM_TAB_CONTEXT_MENU: u32 = WM_APP + 34;

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum TabStatus {
    Connecting,
    Connected,
    Disconnected,
}

#[derive(Debug, Clone)]
pub struct TabItemInfo {
    pub title: String,
    pub status: TabStatus,
    pub has_unread: bool,
}

pub struct TabStripState {
    pub parent_hwnd: HWND,
    pub items: Vec<TabItemInfo>,
    pub active_index: usize,
    pub min_tab_w: i32,
    pub max_tab_w: i32,
    pub dark: bool,
    pub font: HFONT,
    pub hover_index: Option<usize>,
    pub hover_close: Option<usize>,
    pub dragging_index: Option<usize>,
    tab_rects: Vec<RECT>,
    close_rects: Vec<RECT>,
    add_rect: RECT,
}

impl TabStripState {
    pub fn new(parent_hwnd: HWND, min_tab_w: i32, max_tab_w: i32, dark: bool) -> Self {
        Self {
            parent_hwnd,
            items: Vec::new(),
            active_index: 0,
            min_tab_w: min_tab_w.clamp(64, 300),
            max_tab_w: max_tab_w.clamp(96, 420),
            dark,
            font: ptr::null_mut(),
            hover_index: None,
            hover_close: None,
            dragging_index: None,
            tab_rects: Vec::new(),
            close_rects: Vec::new(),
            add_rect: RECT { left: 0, top: 0, right: 0, bottom: 0 },
        }
    }

    pub fn rebuild_font(&mut self, hwnd: HWND) {
        unsafe {
            if !self.font.is_null() {
                DeleteObject(self.font);
            }
            self.font = create_ui_font(window_dpi(hwnd), 9, false);
        }
    }

    fn compute_layout(&mut self, rc: &RECT, dpi: u32) {
        self.tab_rects.clear();
        self.close_rects.clear();
        let h = rc.bottom - rc.top;
        let add_w = scale_px(26, dpi);
        let pad_x = scale_px(4, dpi);
        let close_sz = scale_px(16, dpi);
        let avail_w = (rc.right - rc.left - add_w - pad_x * 2).max(40);
        let count = self.items.len();

        let tab_w = if count == 0 {
            scale_px(self.min_tab_w, dpi)
        } else {
            let min_w = scale_px(self.min_tab_w, dpi);
            let max_w = scale_px(self.max_tab_w, dpi);
            (avail_w / count as i32).clamp(min_w.min(avail_w / count as i32).max(48), max_w)
        };

        let mut x = pad_x;
        for _ in 0..count {
            let tr = RECT {
                left: x,
                top: 2,
                right: (x + tab_w - 2).min(rc.right - add_w - 2),
                bottom: h,
            };
            let cr = RECT {
                left: (tr.right - close_sz - 4).max(tr.left + 4),
                top: tr.top + (tr.bottom - tr.top - close_sz) / 2,
                right: tr.right - 4,
                bottom: tr.top + (tr.bottom - tr.top + close_sz) / 2,
            };
            self.tab_rects.push(tr);
            self.close_rects.push(cr);
            x += tab_w;
        }

        self.add_rect = RECT {
            left: (x + 2).min(rc.right - add_w),
            top: 3,
            right: (x + add_w).min(rc.right - 2),
            bottom: h - 3,
        };
    }

    fn hit_test_tab(&self, x: i32, y: i32) -> Option<usize> {
        for (i, r) in self.tab_rects.iter().enumerate() {
            if x >= r.left && x <= r.right && y >= r.top && y <= r.bottom {
                return Some(i);
            }
        }
        None
    }

    fn hit_test_close(&self, x: i32, y: i32) -> Option<usize> {
        for (i, r) in self.close_rects.iter().enumerate() {
            if x >= r.left && x <= r.right && y >= r.top && y <= r.bottom {
                return Some(i);
            }
        }
        None
    }

    fn hit_test_add(&self, x: i32, y: i32) -> bool {
        x >= self.add_rect.left
            && x <= self.add_rect.right
            && y >= self.add_rect.top
            && y <= self.add_rect.bottom
    }

    fn paint(&mut self, hwnd: HWND) {
        unsafe {
            let mut ps: PAINTSTRUCT = std::mem::zeroed();
            let hdc = BeginPaint(hwnd, &mut ps);
            let mut rc = RECT { left: 0, top: 0, right: 0, bottom: 0 };
            GetClientRect(hwnd, &mut rc);
            let w = (rc.right - rc.left).max(1);
            let h = (rc.bottom - rc.top).max(1);
            let dpi = window_dpi(hwnd);
            self.compute_layout(&rc, dpi);

            let mem_dc = CreateCompatibleDC(hdc);
            let bmp = CreateCompatibleBitmap(hdc, w, h);
            let old_bmp = SelectObject(mem_dc, bmp);

            let (strip_bg, active_bg, inactive_bg, hover_bg, border_col, active_fg, inactive_fg) =
                if self.dark {
                    (
                        rgb(24, 24, 26),
                        rgb(30, 30, 30),
                        rgb(43, 45, 49),
                        rgb(56, 59, 66),
                        rgb(64, 68, 76),
                        rgb(240, 240, 240),
                        rgb(175, 180, 188),
                    )
                } else {
                    (
                        rgb(232, 235, 240),
                        rgb(255, 255, 255),
                        rgb(218, 222, 228),
                        rgb(238, 241, 246),
                        rgb(185, 190, 198),
                        rgb(20, 20, 20),
                        rgb(75, 80, 88),
                    )
                };

            let strip_br = CreateSolidBrush(strip_bg);
            FillRect(mem_dc, &rc, strip_br);
            DeleteObject(strip_br);

            let old_font = SelectObject(mem_dc, self.font);
            SetBkMode(mem_dc, TRANSPARENT as i32);

            let border_pen = CreatePen(PS_SOLID as i32, 1, border_col);
            let accent_pen = CreatePen(PS_SOLID as i32, 2, rgb(0, 122, 204));
            let old_pen = SelectObject(mem_dc, border_pen);

            // Bottom separator line.
            MoveToEx(mem_dc, 0, h - 1, ptr::null_mut());
            LineTo(mem_dc, w, h - 1);

            for (i, item) in self.items.iter().enumerate() {
                let tr = self.tab_rects[i];
                let cr = self.close_rects[i];
                let is_active = i == self.active_index;
                let bg = if is_active {
                    active_bg
                } else if self.hover_index == Some(i) {
                    hover_bg
                } else {
                    inactive_bg
                };

                let br = CreateSolidBrush(bg);
                FillRect(mem_dc, &tr, br);
                DeleteObject(br);

                // Tab border (top, left, right).
                SelectObject(mem_dc, border_pen);
                MoveToEx(mem_dc, tr.left, tr.bottom - 1, ptr::null_mut());
                LineTo(mem_dc, tr.left, tr.top);
                LineTo(mem_dc, tr.right - 1, tr.top);
                LineTo(mem_dc, tr.right - 1, tr.bottom);

                // Blue top accent bar on active tab.
                if is_active {
                    SelectObject(mem_dc, accent_pen);
                    MoveToEx(mem_dc, tr.left + 1, tr.top + 1, ptr::null_mut());
                    LineTo(mem_dc, tr.right - 1, tr.top + 1);
                }

                // Connection status dot (pulsed bright cyan when background tab has unread output).
                let dot_col = if item.has_unread && !is_active {
                    rgb(56, 189, 248)
                } else {
                    match item.status {
                        TabStatus::Connected => rgb(78, 201, 176),
                        TabStatus::Connecting => rgb(229, 192, 123),
                        TabStatus::Disconnected => rgb(244, 71, 71),
                    }
                };
                let dot_sz = scale_px(6, dpi);
                let dot_rc = RECT {
                    left: tr.left + scale_px(7, dpi),
                    top: tr.top + (tr.bottom - tr.top - dot_sz) / 2,
                    right: tr.left + scale_px(7, dpi) + dot_sz,
                    bottom: tr.top + (tr.bottom - tr.top + dot_sz) / 2,
                };
                let dot_br = CreateSolidBrush(dot_col);
                FillRect(mem_dc, &dot_rc, dot_br);
                DeleteObject(dot_br);

                // Elided tab title.
                let mut text_rc = RECT {
                    left: dot_rc.right + scale_px(5, dpi),
                    top: tr.top,
                    right: cr.left - 2,
                    bottom: tr.bottom,
                };
                SetTextColor(mem_dc, if is_active { active_fg } else { inactive_fg });
                let wide = to_wide(&item.title);
                DrawTextW(
                    mem_dc,
                    wide.as_ptr(),
                    (wide.len() - 1) as i32,
                    &mut text_rc,
                    DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX,
                );

                // Close `×` button.
                if self.hover_close == Some(i) {
                    let cbr = CreateSolidBrush(rgb(196, 43, 28));
                    FillRect(mem_dc, &cr, cbr);
                    DeleteObject(cbr);
                    SetTextColor(mem_dc, rgb(255, 255, 255));
                } else {
                    SetTextColor(mem_dc, inactive_fg);
                }
                let mut cr_mut = cr;
                let x_lbl = to_wide("×");
                DrawTextW(
                    mem_dc,
                    x_lbl.as_ptr(),
                    1,
                    &mut cr_mut,
                    DT_CENTER | DT_VCENTER | DT_SINGLELINE,
                );
            }

            // `+` button.
            let mut add_rc = self.add_rect;
            SetTextColor(mem_dc, active_fg);
            let plus = to_wide("+");
            DrawTextW(
                mem_dc,
                plus.as_ptr(),
                1,
                &mut add_rc,
                DT_CENTER | DT_VCENTER | DT_SINGLELINE,
            );

            SelectObject(mem_dc, old_pen);
            DeleteObject(border_pen);
            DeleteObject(accent_pen);
            SelectObject(mem_dc, old_font);

            BitBlt(hdc, 0, 0, w, h, mem_dc, 0, 0, SRCCOPY);
            SelectObject(mem_dc, old_bmp);
            DeleteObject(bmp);
            DeleteDC(mem_dc);
            EndPaint(hwnd, &ps);
        }
    }
}

impl Drop for TabStripState {
    fn drop(&mut self) {
        unsafe {
            if !self.font.is_null() {
                DeleteObject(self.font);
            }
        }
    }
}

pub fn register_tab_strip_class(hinst: HINSTANCE) {
    let name = to_wide(TAB_STRIP_CLASS);
    unsafe {
        let wc = WNDCLASSW {
            style: CS_HREDRAW | CS_VREDRAW,
            lpfnWndProc: Some(tab_strip_wnd_proc),
            cbClsExtra: 0,
            cbWndExtra: 0,
            hInstance: hinst,
            hIcon: ptr::null_mut(),
            hCursor: LoadCursorW(ptr::null_mut(), IDC_ARROW),
            hbrBackground: ptr::null_mut(),
            lpszMenuName: ptr::null(),
            lpszClassName: name.as_ptr(),
        };
        RegisterClassW(&wc);
    }
}

pub fn create_tab_strip(hinst: HINSTANCE, parent: HWND, state: Box<TabStripState>) -> HWND {
    let name = to_wide(TAB_STRIP_CLASS);
    let raw = Box::into_raw(state);
    unsafe {
        let hwnd = CreateWindowExW(
            0,
            name.as_ptr(),
            ptr::null(),
            WS_CHILD | WS_VISIBLE,
            0,
            0,
            600,
            28,
            parent,
            ptr::null_mut(),
            hinst,
            ptr::null(),
        );
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, raw as isize);
        (*raw).rebuild_font(hwnd);
        hwnd
    }
}

pub fn tab_strip_state_mut(hwnd: HWND) -> Option<&'static mut TabStripState> {
    unsafe {
        let p = GetWindowLongPtrW(hwnd, GWLP_USERDATA) as *mut TabStripState;
        if p.is_null() { None } else { Some(&mut *p) }
    }
}

unsafe extern "system" fn tab_strip_wnd_proc(
    hwnd: HWND,
    msg: u32,
    wparam: WPARAM,
    lparam: LPARAM,
) -> LRESULT {
    let ptr_st = GetWindowLongPtrW(hwnd, GWLP_USERDATA) as *mut TabStripState;
    if ptr_st.is_null() {
        return DefWindowProcW(hwnd, msg, wparam, lparam);
    }
    let st = &mut *ptr_st;

    match msg {
        WM_ERASEBKGND => 1,
        WM_PAINT => {
            st.paint(hwnd);
            0
        }
        WM_MOUSEMOVE => {
            let x = (lparam as i32 & 0xFFFF) as i16 as i32;
            let y = ((lparam as i32 >> 16) & 0xFFFF) as i16 as i32;
            if let Some(drag_idx) = st.dragging_index {
                if let Some(target) = st.hit_test_tab(x, y) {
                    if target != drag_idx {
                        st.dragging_index = Some(target);
                        PostMessageW(st.parent_hwnd, WM_TAB_REORDER, drag_idx, target as isize);
                    }
                }
                return 0;
            }
            let hc = st.hit_test_close(x, y);
            let ht = st.hit_test_tab(x, y);
            if hc != st.hover_close || ht != st.hover_index {
                st.hover_close = hc;
                st.hover_index = ht;
                InvalidateRect(hwnd, ptr::null(), 0);
            }
            0
        }
        WM_LBUTTONDOWN => {
            let x = (lparam as i32 & 0xFFFF) as i16 as i32;
            let y = ((lparam as i32 >> 16) & 0xFFFF) as i16 as i32;
            if let Some(idx) = st.hit_test_close(x, y) {
                PostMessageW(st.parent_hwnd, WM_TAB_CLOSE, idx, 0);
                return 0;
            }
            if st.hit_test_add(x, y) {
                PostMessageW(st.parent_hwnd, WM_TAB_NEW, 0, 0);
                return 0;
            }
            if let Some(idx) = st.hit_test_tab(x, y) {
                st.dragging_index = Some(idx);
                SetCapture(hwnd);
                PostMessageW(st.parent_hwnd, WM_TAB_ACTIVATE, idx, 0);
            }
            0
        }
        WM_LBUTTONUP => {
            if st.dragging_index.is_some() {
                st.dragging_index = None;
                ReleaseCapture();
            }
            0
        }
        WM_MBUTTONUP => {
            let x = (lparam as i32 & 0xFFFF) as i16 as i32;
            let y = ((lparam as i32 >> 16) & 0xFFFF) as i16 as i32;
            if let Some(idx) = st.hit_test_tab(x, y) {
                PostMessageW(st.parent_hwnd, WM_TAB_CLOSE, idx, 0);
            }
            0
        }
        WM_RBUTTONUP => {
            let x = (lparam as i32 & 0xFFFF) as i16 as i32;
            let y = ((lparam as i32 >> 16) & 0xFFFF) as i16 as i32;
            if let Some(idx) = st.hit_test_tab(x, y) {
                PostMessageW(st.parent_hwnd, WM_TAB_CONTEXT_MENU, idx, 0);
            }
            0
        }
        WM_DESTROY => {
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
            drop(Box::from_raw(ptr_st));
            0
        }
        _ => DefWindowProcW(hwnd, msg, wparam, lparam),
    }
}
