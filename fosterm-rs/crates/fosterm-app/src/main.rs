//! FOSTerm — Pure Rust + Win32 Native + GDI ClearType SSH / SFTP / Serial / Local Terminal.
//!
//! Zero GPU / OpenGL / Direct3D dependency: fast startup, crisp ClearType rendering,
//! and minimal memory footprint even inside GPU-less Windows VMs.

#![cfg_attr(not(debug_assertions), windows_subsystem = "windows")]
#![allow(unsafe_code)]

mod app;
mod autocomplete;
mod broadcast;
mod dialogs;
mod ext_launch;
mod i18n;
mod logger;
mod pane;
mod shells;
mod split_layout;
mod tab_strip;
mod term_canvas;
mod transfer_queue;
mod win_util;

use std::ptr;
use windows_sys::Win32::System::LibraryLoader::GetModuleHandleW;
use windows_sys::Win32::UI::Controls::{
    InitCommonControlsEx, ICC_BAR_CLASSES, ICC_LISTVIEW_CLASSES, ICC_PROGRESS_CLASS,
    ICC_STANDARD_CLASSES, ICC_TREEVIEW_CLASSES, INITCOMMONCONTROLSEX,
};
use windows_sys::Win32::UI::Input::KeyboardAndMouse::{
    GetKeyState, VK_CONTROL, VK_F11, VK_OEM_MINUS, VK_OEM_PLUS, VK_SHIFT, VK_TAB,
};
use windows_sys::Win32::UI::WindowsAndMessaging::{
    DispatchMessageW, GetMessageW, PostMessageW, ShowWindow, TranslateMessage, MSG, SW_SHOW,
    WM_KEYDOWN,
};

fn key_held(vk: u16) -> bool {
    unsafe { (GetKeyState(vk as i32) as u16 & 0x8000) != 0 }
}

fn main() {
    let _ = tracing_subscriber::fmt()
        .with_env_filter(
            tracing_subscriber::EnvFilter::try_from_default_env()
                .unwrap_or_else(|_| tracing_subscriber::EnvFilter::new("info")),
        )
        .try_init();

    unsafe {
        let icc = INITCOMMONCONTROLSEX {
            dwSize: std::mem::size_of::<INITCOMMONCONTROLSEX>() as u32,
            dwICC: ICC_TREEVIEW_CLASSES
                | ICC_LISTVIEW_CLASSES
                | ICC_BAR_CLASSES
                | ICC_PROGRESS_CLASS
                | ICC_STANDARD_CLASSES,
        };
        InitCommonControlsEx(&icc);

        let hinst = GetModuleHandleW(ptr::null());
        term_canvas::register_canvas_class(hinst);
        tab_strip::register_tab_strip_class(hinst);
        dialogs::register_modal_class(hinst);
        autocomplete::register_autocomplete_class(hinst);
        app::register_main_classes(hinst);

        let hwnd = app::create_main_window(hinst);
        if hwnd.is_null() {
            return;
        }
        ShowWindow(hwnd, SW_SHOW);

        let mut msg: MSG = std::mem::zeroed();
        while GetMessageW(&mut msg, ptr::null_mut(), 0, 0) > 0 {
            if msg.message == WM_KEYDOWN {
                let vk = msg.wParam as u16;
                if vk == VK_F11 {
                    PostMessageW(hwnd, app::WM_APP_SHORTCUT, 6, 0);
                    continue;
                }
                if key_held(VK_CONTROL) {
                    let shift = key_held(VK_SHIFT);
                    if vk == VK_TAB {
                        PostMessageW(hwnd, app::WM_APP_SHORTCUT, if shift { 2 } else { 1 }, 0);
                        continue;
                    }
                    if shift && vk == b'T' as u16 {
                        PostMessageW(hwnd, app::WM_APP_SHORTCUT, 3, 0);
                        continue;
                    }
                    if shift && vk == b'W' as u16 {
                        PostMessageW(hwnd, app::WM_APP_SHORTCUT, 4, 0);
                        continue;
                    }
                    if shift && vk == b'F' as u16 {
                        PostMessageW(hwnd, app::WM_APP_SHORTCUT, 5, 0);
                        continue;
                    }
                    if shift && vk == b'B' as u16 {
                        PostMessageW(hwnd, app::WM_APP_SHORTCUT, 10, 0);
                        continue;
                    }
                    if !shift && vk == VK_OEM_PLUS {
                        PostMessageW(hwnd, app::WM_APP_SHORTCUT, 7, 0);
                        continue;
                    }
                    if !shift && vk == VK_OEM_MINUS {
                        PostMessageW(hwnd, app::WM_APP_SHORTCUT, 8, 0);
                        continue;
                    }
                    if !shift && vk == b'0' as u16 {
                        PostMessageW(hwnd, app::WM_APP_SHORTCUT, 9, 0);
                        continue;
                    }
                }
            }
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
}
