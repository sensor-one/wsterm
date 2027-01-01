//! A floating frame hosts the original child canvas. Its event sink remains
//! the main window, which owns the transport, workspace tree and snapshot.
use crate::app::*;
use windows_sys::Win32::UI::WindowsAndMessaging::{
    GetWindow, SetForegroundWindow, SetParent, GW_OWNER, SIZE_MINIMIZED, SWP_NOACTIVATE,
    SWP_NOZORDER, SW_RESTORE, WM_SETFOCUS, WS_CLIPCHILDREN, WS_OVERLAPPEDWINDOW,
};

impl MainApp {
    pub(in crate::app) fn float_pane_to_new_window(&mut self, id: PaneId) {
        if let Some(&host) = self.floating.get(&id) {
            unsafe {
                ShowWindow(host, SW_RESTORE);
                SetForegroundWindow(host);
            }
            return;
        }
        let Some(pane) = self.pane_by_id(id) else {
            return;
        };
        let canvas = pane.canvas_hwnd;
        let title = to_wide(&format!("{} — FOSTerm", pane.title));
        let class = to_wide("FOSTermFloatingPane");
        unsafe {
            let wc = WNDCLASSW {
                lpfnWndProc: Some(frame_proc),
                hInstance: self.hinst,
                lpszClassName: class.as_ptr(),
                hCursor: LoadCursorW(ptr::null_mut(), IDC_ARROW),
                ..std::mem::zeroed()
            };
            RegisterClassW(&wc);
            let mut rect = std::mem::zeroed::<RECT>();
            GetWindowRect(canvas, &mut rect);
            let host = CreateWindowExW(
                0,
                class.as_ptr(),
                title.as_ptr(),
                WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
                rect.left,
                rect.top,
                (rect.right - rect.left).max(480),
                (rect.bottom - rect.top).max(320),
                self.hwnd,
                ptr::null_mut(),
                self.hinst,
                ptr::null(),
            );
            if host.is_null() || SetParent(canvas, host).is_null() {
                if !host.is_null() {
                    DestroyWindow(host);
                }
                self.toast_msg = "无法浮动当前窗格".into();
                self.update_status_bar();
                return;
            }
            self.floating.insert(id, host);
            SetWindowLongPtrW(host, GWLP_USERDATA, canvas as isize);
            self.layout_visible_canvases();
            fit_canvas(host, canvas);
            ShowWindow(canvas, SW_SHOW);
            ShowWindow(host, SW_SHOW);
            SetFocus(canvas);
        }
        self.sync_pane_snapshot(id);
    }

    pub(in crate::app) fn dock_canvas(&mut self, host: HWND) {
        let Some((&id, _)) = self.floating.iter().find(|(_, h)| **h == host) else {
            return;
        };
        let Some(pane) = self.pane_by_id(id) else {
            return;
        };
        let canvas = pane.canvas_hwnd;
        unsafe {
            if SetParent(canvas, self.hwnd).is_null() {
                return;
            }
            self.floating.remove(&id);
            SetWindowLongPtrW(host, GWLP_USERDATA, 0);
            DestroyWindow(host);
            if let Some(cs) = canvas_state_mut(canvas) {
                cs.rebuild_fonts(canvas);
            }
        }
        if let Some(tab) = self.workspace_index_of_pane(id) {
            self.workspaces[tab].focused_pane = id;
            self.activate_tab(tab);
        }
    }
}

unsafe fn fit_canvas(host: HWND, canvas: HWND) {
    let mut r = std::mem::zeroed::<RECT>();
    if GetClientRect(host, &mut r) != 0 && r.right > 0 && r.bottom > 0 {
        MoveWindow(canvas, 0, 0, r.right, r.bottom, 1);
    }
}

unsafe extern "system" fn frame_proc(hwnd: HWND, msg: u32, wp: WPARAM, lp: LPARAM) -> LRESULT {
    let canvas = GetWindowLongPtrW(hwnd, GWLP_USERDATA) as HWND;
    if canvas.is_null() {
        return DefWindowProcW(hwnd, msg, wp, lp);
    }
    match msg {
        WM_CLOSE => {
            PostMessageW(GetWindow(hwnd, GW_OWNER), WM_DOCK_CANVAS, hwnd as usize, 0);
        }
        WM_SIZE => {
            if wp != SIZE_MINIMIZED as usize {
                fit_canvas(hwnd, canvas);
            }
        }
        WM_SETFOCUS => {
            SetFocus(canvas);
        }
        WM_DPICHANGED => {
            let rect = &*(lp as *const RECT);
            if let Some(cs) = canvas_state_mut(canvas) {
                cs.rebuild_fonts(canvas);
            }
            SetWindowPos(
                hwnd,
                ptr::null_mut(),
                rect.left,
                rect.top,
                rect.right - rect.left,
                rect.bottom - rect.top,
                SWP_NOZORDER | SWP_NOACTIVATE,
            );
        }
        _ => return DefWindowProcW(hwnd, msg, wp, lp),
    }
    0
}

#[cfg(test)]
#[test]
#[ignore = "requires a desktop and an empty FOSTERM_DATA_DIR"]
fn native_float_redock_keeps_canvas_transport_and_workspace() {
    use windows_sys::Win32::UI::Controls::*;
    use windows_sys::Win32::UI::WindowsAndMessaging::{
        DispatchMessageW, IsWindow, PeekMessageW, PM_REMOVE, WM_CHAR,
    };
    let profile = std::env::var("FOSTERM_DATA_DIR").expect("use a new temporary test profile");
    assert!(!profile.trim().is_empty() && !Storage::default_db_path().exists());
    let db = Storage::open_default().unwrap();
    let mut settings = db.load_settings().unwrap();
    settings.auto_check_updates = false;
    db.save_settings(&settings).unwrap();
    drop(db);

    unsafe {
        InitCommonControlsEx(&INITCOMMONCONTROLSEX {
            dwSize: std::mem::size_of::<INITCOMMONCONTROLSEX>() as u32,
            dwICC: ICC_TREEVIEW_CLASSES
                | ICC_LISTVIEW_CLASSES
                | ICC_BAR_CLASSES
                | ICC_PROGRESS_CLASS
                | ICC_STANDARD_CLASSES,
        });
        let inst = windows_sys::Win32::System::LibraryLoader::GetModuleHandleW(ptr::null());
        crate::term_canvas::register_canvas_class(inst);
        crate::tab_strip::register_tab_strip_class(inst);
        crate::dialogs::register_modal_class(inst);
        crate::autocomplete::register_autocomplete_class(inst);
        register_main_classes(inst);
        let main = create_main_window(inst);
        assert!(!main.is_null());
        let app = GetWindowLongPtrW(main, GWLP_USERDATA) as *mut MainApp;
        let id = (*app).active_pane_id().unwrap();
        let pane = (*app).pane_by_id_mut(id).unwrap();
        let canvas = pane.canvas_hwnd;
        let epoch = pane.epoch;
        let (transport, mut rx) = fosterm_net::TransportHandle::channel();
        if let Some(old) = pane.transport.replace(transport) {
            old.close();
        }
        pane.status = TabStatus::Connected;
        let before = (*app).capture_workspace_snapshot();
        (*app).float_pane_to_new_window(id);
        let host = *(*app).floating.get(&id).unwrap();
        assert_eq!(GetParent(canvas), host);
        assert_eq!((*app).capture_workspace_snapshot(), before);
        MoveWindow(host, 50, 50, 740, 510, 1);
        SendMessageW(canvas, WM_CHAR, 'v' as usize, 0);
        SendMessageW(host, WM_CLOSE, 0, 0);
        let mut msg = std::mem::zeroed();
        assert_ne!(
            PeekMessageW(&mut msg, main, WM_DOCK_CANVAS, WM_DOCK_CANVAS, PM_REMOVE),
            0
        );
        DispatchMessageW(&msg);
        assert_eq!(IsWindow(host), 0);
        assert_eq!(GetParent(canvas), main);
        assert_eq!((*app).active_pane_id(), Some(id));
        assert_eq!((*app).pane_by_id(id).unwrap().epoch, epoch);
        assert_eq!((*app).capture_workspace_snapshot(), before);
        // Read before WM_CLOSE revokes queued user input.
        (*app).rt.block_on(async {
            tokio::time::timeout(std::time::Duration::from_secs(2), async {
                while let Some(cmd) = rx.recv().await {
                    if let fosterm_net::TransportCommand::SendBytes(bytes) = cmd {
                        assert_eq!(bytes, b"v");
                        return;
                    }
                }
                panic!("original transport closed");
            })
            .await
            .expect("typed input must reach the same transport");
        });
        SendMessageW(main, WM_CLOSE, 0, 0);
        assert_eq!(
            Storage::open_default()
                .unwrap()
                .load_workspace_snapshot()
                .unwrap(),
            before
        );
    }
}
