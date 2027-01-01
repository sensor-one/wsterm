//! Low-level Win32 UI utilities: UTF-16 conversion, DPI scaling, ClearType GDI fonts,
//! native clipboard, monitor-clamped panel centering, and dark titlebar support.

#![allow(unsafe_code)]

use fosterm_core::sftp_policy::{compute_centered_rect, Rect2D};
use std::ffi::OsStr;
use std::os::windows::ffi::OsStrExt;
use std::ptr;
use windows_sys::Win32::Foundation::{GetLastError, GlobalFree, HWND, RECT};
use windows_sys::Win32::Graphics::Dwm::{DwmSetWindowAttribute, DWMWA_USE_IMMERSIVE_DARK_MODE};
use windows_sys::Win32::Graphics::Gdi::{
    CreateFontW, GetMonitorInfoW, MonitorFromWindow, CLEARTYPE_QUALITY, CLIP_DEFAULT_PRECIS,
    DEFAULT_CHARSET, FF_DONTCARE, FF_MODERN, FIXED_PITCH, FW_BOLD, FW_NORMAL, HFONT,
    MONITORINFO, MONITOR_DEFAULTTONEAREST, OUT_DEFAULT_PRECIS, VARIABLE_PITCH,
};
use windows_sys::Win32::System::DataExchange::{
    CloseClipboard, EmptyClipboard, GetClipboardData, OpenClipboard, SetClipboardData,
};
use windows_sys::Win32::System::Memory::{GlobalAlloc, GlobalLock, GlobalUnlock, GMEM_MOVEABLE};
use windows_sys::Win32::UI::HiDpi::GetDpiForWindow;
use windows_sys::Win32::UI::WindowsAndMessaging::{
    GetWindowRect, GetWindowTextLengthW, GetWindowTextW, SetWindowTextW,
};

const CF_UNICODETEXT: u32 = 13;

pub fn to_wide(s: &str) -> Vec<u16> {
    OsStr::new(s).encode_wide().chain(Some(0)).collect()
}

pub fn rgb(r: u8, g: u8, b: u8) -> u32 {
    (r as u32) | ((g as u32) << 8) | ((b as u32) << 16)
}

pub fn rgb_arr(c: [u8; 3]) -> u32 {
    rgb(c[0], c[1], c[2])
}

pub fn window_dpi(hwnd: HWND) -> u32 {
    unsafe {
        let d = GetDpiForWindow(hwnd);
        if d == 0 { 96 } else { d }
    }
}

pub fn scale_px(px_at_96: i32, dpi: u32) -> i32 {
    ((px_at_96 as i64 * dpi as i64 + 48) / 96) as i32
}

pub fn set_window_text(hwnd: HWND, text: &str) {
    let w = to_wide(text);
    unsafe {
        SetWindowTextW(hwnd, w.as_ptr());
    }
}

pub fn get_window_text(hwnd: HWND) -> String {
    unsafe {
        let len = GetWindowTextLengthW(hwnd);
        if len <= 0 {
            return String::new();
        }
        let mut buf = vec![0u16; (len as usize) + 1];
        let copied = GetWindowTextW(hwnd, buf.as_mut_ptr(), buf.len() as i32);
        if copied <= 0 {
            return String::new();
        }
        String::from_utf16_lossy(&buf[..copied as usize])
    }
}

pub fn create_ui_font(dpi: u32, pt_size: i32, bold: bool) -> HFONT {
    let height = -((pt_size * dpi as i32 + 36) / 72);
    let face = to_wide("Microsoft YaHei UI");
    unsafe {
        CreateFontW(
            height,
            0,
            0,
            0,
            if bold { FW_BOLD as i32 } else { FW_NORMAL as i32 },
            0,
            0,
            0,
            DEFAULT_CHARSET as u32,
            OUT_DEFAULT_PRECIS as u32,
            CLIP_DEFAULT_PRECIS as u32,
            CLEARTYPE_QUALITY as u32,
            (VARIABLE_PITCH | FF_DONTCARE) as u32,
            face.as_ptr(),
        )
    }
}

pub fn create_mono_font(dpi: u32, pt_size: i32, bold: bool, family: &str) -> HFONT {
    let height = -((pt_size * dpi as i32 + 36) / 72);
    let name = if family.trim().is_empty() {
        "Consolas"
    } else {
        family.trim()
    };
    let face = to_wide(name);
    unsafe {
        CreateFontW(
            height,
            0,
            0,
            0,
            if bold { FW_BOLD as i32 } else { FW_NORMAL as i32 },
            0,
            0,
            0,
            DEFAULT_CHARSET as u32,
            OUT_DEFAULT_PRECIS as u32,
            CLIP_DEFAULT_PRECIS as u32,
            CLEARTYPE_QUALITY as u32,
            (FIXED_PITCH | FF_MODERN) as u32,
            face.as_ptr(),
        )
    }
}

pub fn apply_dark_titlebar(hwnd: HWND, dark: bool) {
    let val: i32 = if dark { 1 } else { 0 };
    unsafe {
        let _ = DwmSetWindowAttribute(
            hwnd,
            DWMWA_USE_IMMERSIVE_DARK_MODE as u32,
            &val as *const i32 as *const _,
            std::mem::size_of::<i32>() as u32,
        );
    }
}

pub fn clipboard_set_text(owner: HWND, text: &str) -> bool {
    let wide = to_wide(text);
    let byte_len = wide.len() * std::mem::size_of::<u16>();
    unsafe {
        if OpenClipboard(owner) == 0 {
            return false;
        }
        EmptyClipboard();
        let hmem = GlobalAlloc(GMEM_MOVEABLE, byte_len);
        if hmem.is_null() {
            CloseClipboard();
            return false;
        }
        let ptr_mem = GlobalLock(hmem) as *mut u16;
        if ptr_mem.is_null() {
            GlobalFree(hmem);
            CloseClipboard();
            return false;
        }
        ptr::copy_nonoverlapping(wide.as_ptr(), ptr_mem, wide.len());
        GlobalUnlock(hmem);
        if SetClipboardData(CF_UNICODETEXT, hmem).is_null() {
            let _ = GetLastError();
            GlobalFree(hmem);
            CloseClipboard();
            return false;
        }
        CloseClipboard();
        true
    }
}

pub fn clipboard_get_text(owner: HWND) -> Option<String> {
    unsafe {
        if OpenClipboard(owner) == 0 {
            return None;
        }
        let handle = GetClipboardData(CF_UNICODETEXT);
        if handle.is_null() {
            CloseClipboard();
            return None;
        }
        let ptr_mem = GlobalLock(handle) as *const u16;
        if ptr_mem.is_null() {
            CloseClipboard();
            return None;
        }
        let mut len = 0usize;
        while *ptr_mem.add(len) != 0 {
            len += 1;
        }
        let slice = std::slice::from_raw_parts(ptr_mem, len);
        let text = String::from_utf16_lossy(slice);
        GlobalUnlock(handle);
        CloseClipboard();
        Some(text)
    }
}

/// Compute effective modal DPI and physical `(w, h)` so tall dialogs (e.g. Session Editor
/// at 1366×768 @ 150% DPI) never overflow the monitor work area and clip Save/Cancel buttons.
pub fn fit_modal_dpi(w_96: i32, h_96: i32, dpi: u32, work_w: i32, work_h: i32) -> (u32, i32, i32) {
    let raw_w = scale_px(w_96, dpi);
    let raw_h = scale_px(h_96, dpi);
    let max_w = (work_w - 24).max(320);
    let max_h = (work_h - 24).max(240);
    if raw_w <= max_w && raw_h <= max_h {
        return (dpi, raw_w, raw_h);
    }
    let rx = max_w as f64 / raw_w.max(1) as f64;
    let ry = max_h as f64 / raw_h.max(1) as f64;
    let eff_dpi = ((dpi as f64 * rx.min(ry)).floor() as u32).clamp(80, dpi);
    (
        eff_dpi,
        scale_px(w_96, eff_dpi).min(max_w),
        scale_px(h_96, eff_dpi).min(max_h),
    )
}

/// Return the monitor work area `(width, height)` for the monitor containing `hwnd`.
pub fn monitor_work_size(hwnd: HWND) -> (i32, i32) {
    unsafe {
        let mut mi = MONITORINFO {
            cbSize: std::mem::size_of::<MONITORINFO>() as u32,
            rcMonitor: RECT { left: 0, top: 0, right: 1920, bottom: 1080 },
            rcWork: RECT { left: 0, top: 0, right: 1920, bottom: 1040 },
            dwFlags: 0,
        };
        let hmon = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
        if !hmon.is_null() {
            GetMonitorInfoW(hmon, &mut mi);
        }
        (
            (mi.rcWork.right - mi.rcWork.left).max(640),
            (mi.rcWork.bottom - mi.rcWork.top).max(480),
        )
    }
}

/// Compute screen coordinates `(x, y)` to center a dialog of `(dlg_w, dlg_h)` strictly
/// inside `anchor_hwnd` (e.g., the SFTP side panel), clamped to the monitor work area.
pub fn center_pos_in_hwnd(anchor_hwnd: HWND, dlg_w: i32, dlg_h: i32) -> (i32, i32) {
    unsafe {
        let mut r = RECT {
            left: 0,
            top: 0,
            right: 0,
            bottom: 0,
        };
        let has_anchor = !anchor_hwnd.is_null() && GetWindowRect(anchor_hwnd, &mut r) != 0;
        let anchor = if has_anchor {
            Rect2D {
                x: r.left as f32,
                y: r.top as f32,
                w: (r.right - r.left).max(1) as f32,
                h: (r.bottom - r.top).max(1) as f32,
            }
        } else {
            Rect2D {
                x: 0.0,
                y: 0.0,
                w: 0.0,
                h: 0.0,
            }
        };

        let mut mi = MONITORINFO {
            cbSize: std::mem::size_of::<MONITORINFO>() as u32,
            rcMonitor: RECT { left: 0, top: 0, right: 1920, bottom: 1080 },
            rcWork: RECT { left: 0, top: 0, right: 1920, bottom: 1040 },
            dwFlags: 0,
        };
        let hmon = MonitorFromWindow(anchor_hwnd, MONITOR_DEFAULTTONEAREST);
        if !hmon.is_null() {
            GetMonitorInfoW(hmon, &mut mi);
        }
        let work = Rect2D {
            x: mi.rcWork.left as f32,
            y: mi.rcWork.top as f32,
            w: (mi.rcWork.right - mi.rcWork.left).max(1) as f32,
            h: (mi.rcWork.bottom - mi.rcWork.top).max(1) as f32,
        };
        let out = compute_centered_rect(anchor, dlg_w as f32, dlg_h as f32, work);
        (out.x.round() as i32, out.y.round() as i32)
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn m11_modal_dpi_fits_1366x768_and_1920x1080_at_100_and_150_percent() {
        // Session editor is 460x610 @ 96 DPI; Options dialog is 435x488 @ 96 DPI.
        let cases = [
            ("1366x768@100%", 1366, 728, 96u32),
            ("1366x768@150%", 1366, 728, 144u32),
            ("1920x1080@100%", 1920, 1040, 96u32),
            ("1920x1080@150%", 1920, 1040, 144u32),
        ];
        for (label, work_w, work_h, dpi) in cases {
            for (w96, h96) in [(460, 610), (435, 488), (640, 440)] {
                let (eff_dpi, w, h) = fit_modal_dpi(w96, h96, dpi, work_w, work_h);
                assert!(
                    w <= work_w - 24 && h <= work_h - 24,
                    "{label} modal {w96}x{h96} overflowed work area: {w}x{h} (eff_dpi={eff_dpi})"
                );
            }
        }
        // Negative-coordinate secondary monitor clamping check
        let left_monitor = Rect2D { x: -1920.0, y: 0.0, w: 1920.0, h: 1040.0 };
        let anchor = Rect2D { x: -1900.0, y: 100.0, w: 300.0, h: 500.0 };
        let centered = compute_centered_rect(anchor, 420.0, 260.0, left_monitor);
        assert!(centered.x >= -1920.0 && centered.x + centered.w <= 0.0);
        assert!(centered.y >= 0.0 && centered.y + centered.h <= 1040.0);
    }
}
