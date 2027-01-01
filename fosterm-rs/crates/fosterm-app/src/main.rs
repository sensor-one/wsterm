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
use windows_sys::Win32::UI::WindowsAndMessaging::{
    DispatchMessageW, GetMessageW, ShowWindow, TranslateMessage, MSG, SW_SHOW,
};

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

        let mut keys = app::shortcuts::KeyFilter::default();
        let mut msg: MSG = std::mem::zeroed();
        while GetMessageW(&mut msg, ptr::null_mut(), 0, 0) > 0 {
            if keys.consume(hwnd, &msg) {
                continue;
            }
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
}
