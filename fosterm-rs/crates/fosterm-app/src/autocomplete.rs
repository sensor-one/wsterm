//! Non-activating Win32 floating command-history autocomplete popup (Task 2.3).
//!
//! Strictly capped at top 5 candidates, positioned right below the active terminal cursor,
//! and never steals keyboard focus from `FOSTermCanvas`. Automatically suppressed in TUI/alt-screen.

#![allow(unsafe_code)]

use crate::win_util::{scale_px, to_wide, window_dpi};
use std::ptr;
use windows_sys::Win32::Foundation::{HINSTANCE, HWND, LPARAM, LRESULT, WPARAM};
use windows_sys::Win32::Graphics::Gdi::HFONT;
use windows_sys::Win32::UI::WindowsAndMessaging::{
    CreateWindowExW, DefWindowProcW, DestroyWindow, GetWindowLongPtrW, LoadCursorW, MoveWindow,
    PostMessageW, RegisterClassW, SendMessageW, SetWindowLongPtrW, SetWindowPos, ShowWindow,
    GWLP_USERDATA, HWND_TOPMOST, IDC_ARROW, LBN_DBLCLK, LBS_NOINTEGRALHEIGHT, LBS_NOTIFY,
    LB_ADDSTRING, LB_GETCURSEL, LB_RESETCONTENT, LB_SETCURSEL, SWP_NOACTIVATE, SWP_SHOWWINDOW,
    SW_HIDE, WM_APP, WM_COMMAND, WM_SETFONT, WNDCLASSW, WS_BORDER, WS_CHILD, WS_EX_NOACTIVATE,
    WS_EX_TOOLWINDOW, WS_EX_TOPMOST, WS_POPUP, WS_VISIBLE,
};

const AC_CLASS: &str = "FOSTermAutoCompletePopup";
const IDC_AC_LIST: u16 = 6101;
pub const WM_AUTOCOMPLETE_ACCEPT: u32 = WM_APP + 40;

pub struct AutoCompletePopup {
    popup_hwnd: HWND,
    list_hwnd: HWND,
    candidates: Vec<String>,
    visible: bool,
}

pub fn register_autocomplete_class(hinst: HINSTANCE) {
    let cls = to_wide(AC_CLASS);
    unsafe {
        let wc = WNDCLASSW {
            style: 0,
            lpfnWndProc: Some(ac_wnd_proc),
            cbClsExtra: 0,
            cbWndExtra: 0,
            hInstance: hinst,
            hIcon: ptr::null_mut(),
            hCursor: LoadCursorW(ptr::null_mut(), IDC_ARROW),
            hbrBackground: ptr::null_mut(),
            lpszMenuName: ptr::null(),
            lpszClassName: cls.as_ptr(),
        };
        RegisterClassW(&wc);
    }
}

unsafe extern "system" fn ac_wnd_proc(
    hwnd: HWND,
    msg: u32,
    wparam: WPARAM,
    lparam: LPARAM,
) -> LRESULT {
    if msg == WM_COMMAND {
        let id = (wparam & 0xFFFF) as u16;
        let notify = ((wparam >> 16) & 0xFFFF) as u16;
        if id == IDC_AC_LIST && notify == LBN_DBLCLK as u16 {
            let parent_raw = GetWindowLongPtrW(hwnd, GWLP_USERDATA) as usize;
            if parent_raw != 0 {
                PostMessageW(parent_raw as HWND, WM_AUTOCOMPLETE_ACCEPT, 0, 0);
            }
            return 0;
        }
    }
    DefWindowProcW(hwnd, msg, wparam, lparam)
}

impl AutoCompletePopup {
    pub fn new(hinst: HINSTANCE, owner: HWND, font: HFONT) -> Self {
        let cls = to_wide(AC_CLASS);
        let lb_cls = to_wide("LISTBOX");
        unsafe {
            let popup_hwnd = CreateWindowExW(
                WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TOPMOST,
                cls.as_ptr(),
                ptr::null(),
                WS_POPUP | WS_BORDER,
                0,
                0,
                320,
                110,
                owner,
                ptr::null_mut(),
                hinst,
                ptr::null(),
            );
            SetWindowLongPtrW(popup_hwnd, GWLP_USERDATA, owner as usize as isize);

            let list_hwnd = CreateWindowExW(
                0,
                lb_cls.as_ptr(),
                ptr::null(),
                WS_CHILD | WS_VISIBLE | (LBS_NOTIFY | LBS_NOINTEGRALHEIGHT) as u32,
                0,
                0,
                318,
                108,
                popup_hwnd,
                IDC_AC_LIST as usize as _,
                hinst,
                ptr::null(),
            );
            SendMessageW(list_hwnd, WM_SETFONT, font as usize, 1);

            Self {
                popup_hwnd,
                list_hwnd,
                candidates: Vec::new(),
                visible: false,
            }
        }
    }

    pub fn is_visible(&self) -> bool {
        self.visible && !self.candidates.is_empty()
    }

    pub fn show_at(&mut self, screen_x: i32, screen_y: i32, items: Vec<String>) {
        if items.is_empty() {
            self.hide();
            return;
        }
        // Strictly cap at top 5 candidates per roadmap 2.3.
        self.candidates = items.into_iter().take(5).collect();
        let dpi = window_dpi(self.popup_hwnd);
        let row_h = scale_px(20, dpi);
        let h = (self.candidates.len() as i32 * row_h + scale_px(6, dpi)).max(row_h + 6);
        let max_chars = self
            .candidates
            .iter()
            .map(|s| s.chars().count())
            .max()
            .unwrap_or(16) as i32;
        let w = scale_px((max_chars * 8 + 28).clamp(200, 440), dpi);

        unsafe {
            SendMessageW(self.list_hwnd, LB_RESETCONTENT, 0, 0);
            for item in &self.candidates {
                let wide = to_wide(item);
                SendMessageW(self.list_hwnd, LB_ADDSTRING, 0, wide.as_ptr() as isize);
            }
            SendMessageW(self.list_hwnd, LB_SETCURSEL, 0, 0);
            MoveWindow(self.list_hwnd, 0, 0, w - 2, h - 2, 1);
            SetWindowPos(
                self.popup_hwnd,
                HWND_TOPMOST,
                screen_x,
                screen_y,
                w,
                h,
                SWP_NOACTIVATE | SWP_SHOWWINDOW,
            );
        }
        self.visible = true;
    }

    pub fn hide(&mut self) {
        if self.visible {
            unsafe { ShowWindow(self.popup_hwnd, SW_HIDE) };
            self.visible = false;
        }
        self.candidates.clear();
    }

    pub fn move_selection(&self, delta: i32) {
        if !self.is_visible() {
            return;
        }
        let len = self.candidates.len() as i32;
        if len == 0 {
            return;
        }
        unsafe {
            let cur = SendMessageW(self.list_hwnd, LB_GETCURSEL, 0, 0) as i32;
            let next = (cur.max(0) + delta).rem_euclid(len) as usize;
            SendMessageW(self.list_hwnd, LB_SETCURSEL, next, 0);
        }
    }

    pub fn selected_candidate(&self) -> Option<String> {
        if !self.is_visible() {
            return None;
        }
        let idx = unsafe { SendMessageW(self.list_hwnd, LB_GETCURSEL, 0, 0) };
        if idx < 0 {
            self.candidates.first().cloned()
        } else {
            self.candidates.get(idx as usize).cloned()
        }
    }
}

impl Drop for AutoCompletePopup {
    fn drop(&mut self) {
        unsafe {
            if !self.popup_hwnd.is_null() {
                DestroyWindow(self.popup_hwnd);
            }
        }
    }
}
