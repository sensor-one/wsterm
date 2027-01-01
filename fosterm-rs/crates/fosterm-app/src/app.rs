//! Pure Win32 native main window (`FOSTermMainWnd`) for FOSTerm.
//!
//! Architecture:
//! - Zero GPU / OpenGL / Direct3D: pure Win32 Common Controls v6 + GDI ClearType canvas.
//! - Per-pane identity (`PaneId`, `ConnectionEpoch`, `alive_token`): zero raw engine pointers,
//!   zero cross-tab leakage, coalesced `WM_APP_NET_WAKE`, bounded backpressure channels.
//! - Full Herdr / TUI compatibility: 1000/1002/1003/1006/1007 mouse arbitration, 3 TUI right-click
//!   policies, Kitty & `modifyOtherKeys` keyboard negotiation, DEC 1004 focus, DEC 2004 bracketed
//!   paste, OSC 52 write (read blocked), and Win32 timer-driven DEC 2026 sync frame expiry.

#![allow(unsafe_code)]

use crate::dialogs::{
    show_quick_cmd_dialog, show_session_editor_dialog, show_settings_dialog,
    show_sftp_conflict_dialog,
};
use crate::pane::{
    ConnectionEpoch, PaneId, PaneSelection, PendingPasteTimer, SftpAsyncMsg, TabSftpState,
    TerminalPane,
};
use crate::tab_strip::{
    create_tab_strip, tab_strip_state_mut, TabItemInfo, TabStatus, TabStripState, WM_TAB_ACTIVATE,
    WM_TAB_CLOSE, WM_TAB_NEW, WM_TAB_REORDER,
};
use crate::term_canvas::{
    canvas_state_mut, create_canvas_window, invalidate_canvas, CanvasEvent, CanvasState,
    WM_CANVAS_EVENT,
};
use crate::win_util::{
    apply_dark_titlebar, clipboard_get_text, clipboard_set_text, create_ui_font, get_window_text,
    rgb, scale_px, set_window_text, to_wide, window_dpi,
};
use fosterm_core::sftp_policy::{
    format_byte_size, format_transfer_progress, join_remote_path, resolve_transfer_batch,
    ExistingEntry, TransferCandidate, TransferDirection,
};
use fosterm_core::{
    normalize_term_type, parse_quick_command_steps, parse_quick_connect, AppSettings, AppTheme,
    EscapeMode, Protocol, QuickCommand, SessionConfig,
};
use fosterm_import::{
    import_securecrt_sessions_dir, parse_securecrt_buttonbar_ini, parse_windterm_sessions_json,
};
use fosterm_net::local_pty::spawn_local_shell;
use fosterm_net::serial::spawn_serial;
use fosterm_net::ssh::{spawn_ssh, SshConnectParams};
use fosterm_net::TransportEvent;
use fosterm_storage::Storage;
use fosterm_term::{
    encode_paste_bytes, KeyDecision, MouseDecision, PaneInputState, TerminalEngine,
};
use fosterm_vault::unprotect_secret;
use std::collections::{BTreeMap, HashMap};
use std::path::PathBuf;
use std::ptr;
use std::sync::atomic::{AtomicBool, Ordering};
use std::sync::Arc;
use std::time::Instant;
use tokio::sync::mpsc;
use uuid::Uuid;
use windows_sys::Win32::Foundation::{
    GetLastError, HINSTANCE, HWND, LPARAM, LRESULT, POINT, RECT, WPARAM,
};
use windows_sys::Win32::Graphics::Gdi::{
    BeginPaint, CreatePen, CreateSolidBrush, DeleteObject, DrawTextW, EndPaint, FillRect,
    InvalidateRect, LineTo, MoveToEx, ScreenToClient, SelectObject, SetBkColor, SetBkMode,
    SetTextColor, DT_END_ELLIPSIS, DT_LEFT, DT_NOPREFIX, DT_SINGLELINE, DT_VCENTER, HBRUSH, HDC,
    HFONT, PAINTSTRUCT, PS_SOLID, TRANSPARENT,
};
use windows_sys::Win32::UI::Controls::{
    LVCF_SUBITEM, LVCF_TEXT, LVCF_WIDTH, LVCOLUMNW, LVIF_TEXT, LVITEMW, LVM_DELETEALLITEMS,
    LVM_GETNEXTITEM, LVM_INSERTCOLUMNW, LVM_INSERTITEMW, LVM_SETEXTENDEDLISTVIEWSTYLE,
    LVM_SETITEMTEXTW, LVNI_SELECTED, LVS_EX_FULLROWSELECT, LVS_REPORT, LVS_SHOWSELALWAYS,
    LVS_SINGLESEL, NMHDR, NM_DBLCLK, NM_RCLICK, PBM_SETPOS, PBM_SETRANGE, SB_SETTEXTW, TVE_EXPAND,
    TVGN_CARET, TVHITTESTINFO, TVIF_TEXT, TVINSERTSTRUCTW, TVITEMW, TVI_LAST, TVI_ROOT,
    TVM_DELETEITEM, TVM_EXPAND, TVM_GETNEXTITEM, TVM_HITTEST, TVM_INSERTITEMW, TVM_SELECTITEM,
    TVS_HASBUTTONS, TVS_HASLINES, TVS_LINESATROOT, TVS_SHOWSELALWAYS,
};
use windows_sys::Win32::UI::Input::KeyboardAndMouse::{ReleaseCapture, SetCapture, SetFocus};
use windows_sys::Win32::UI::Shell::{DragAcceptFiles, DragFinish, DragQueryFileW, HDROP};
use windows_sys::Win32::UI::WindowsAndMessaging::{
    AppendMenuW, CheckMenuItem, CreateMenu, CreatePopupMenu, CreateWindowExW, DefWindowProcW,
    DestroyMenu, DestroyWindow, GetClientRect, GetCursorPos, GetParent, GetWindowLongPtrW,
    KillTimer, LoadCursorW, MessageBoxW, MoveWindow, PostMessageW, PostQuitMessage, RegisterClassW,
    SendMessageW, SetCursor, SetMenu, SetTimer, SetWindowLongPtrW, ShowWindow, TrackPopupMenu,
    BS_PUSHBUTTON, CBN_SELCHANGE, CBS_DROPDOWNLIST, CB_ADDSTRING, CB_GETCURSEL, CB_RESETCONTENT,
    CB_SETCURSEL, CS_HREDRAW, CS_VREDRAW, CW_USEDEFAULT, EN_CHANGE, ES_AUTOHSCROLL, ES_PASSWORD,
    GWLP_USERDATA, IDC_ARROW, IDC_SIZEWE, IDYES, MB_ICONINFORMATION, MB_ICONWARNING, MB_OK,
    MB_YESNO, MF_BYCOMMAND, MF_CHECKED, MF_POPUP, MF_SEPARATOR, MF_STRING, MF_UNCHECKED, SW_HIDE,
    SW_SHOW, TPM_LEFTALIGN, TPM_RETURNCMD, TPM_RIGHTBUTTON, TPM_TOPALIGN, WM_APP, WM_CLOSE,
    WM_COMMAND, WM_CREATE, WM_CTLCOLORSTATIC, WM_DESTROY, WM_DPICHANGED, WM_DROPFILES,
    WM_LBUTTONDOWN, WM_LBUTTONUP, WM_MOUSEMOVE, WM_NOTIFY, WM_PAINT, WM_SETCURSOR, WM_SETFONT,
    WM_SIZE, WM_TIMER, WNDCLASSW, WS_BORDER, WS_CHILD, WS_CLIPCHILDREN, WS_OVERLAPPEDWINDOW,
    WS_TABSTOP, WS_VISIBLE, WS_VSCROLL,
};

pub const MAIN_CLASS: &str = "FOSTermMainWnd";
const PANEL_HOST_CLASS: &str = "FOSTermPanelHost";

/// Coalesced wake message posted from background Tokio / PTY threads.
const WM_APP_NET_WAKE: u32 = WM_APP + 10;

/// Win32 Timer IDs
const TIMER_ID_SYNC_FLUSH: usize = 9001;
const TIMER_ID_RIGHT_CLICK_PASTE: usize = 9002;

// Menu command IDs
const IDM_NEW_SSH: u16 = 1001;
const IDM_NEW_SERIAL: u16 = 1002;
const IDM_NEW_LOCAL: u16 = 1003;
const IDM_IMPORT_CRT_SESSIONS: u16 = 1004;
const IDM_IMPORT_CRT_BUTTONS: u16 = 1005;
const IDM_IMPORT_WINDTERM: u16 = 1006;
const IDM_EXIT: u16 = 1007;

const IDM_TOGGLE_LEFT: u16 = 1101;
const IDM_TOGGLE_RIGHT: u16 = 1102;
const IDM_SWAP_SIDES: u16 = 1103;
const IDM_TOGGLE_QUICK_BAR: u16 = 1104;

const IDM_CONNECT_SFTP: u16 = 1201;
const IDM_LOCATE_SFTP_CWD: u16 = 1202;
const IDM_SETTINGS: u16 = 1203;
const IDM_ABOUT: u16 = 1301;

// Context menu IDs
const IDM_CTX_SESS_CONNECT: u16 = 1501;
const IDM_CTX_SESS_EDIT: u16 = 1502;
const IDM_CTX_SESS_DELETE: u16 = 1503;

const IDM_CTX_SFTP_DOWNLOAD: u16 = 1601;
const IDM_CTX_SFTP_DELETE: u16 = 1602;

const IDM_CTX_TERM_COPY: u16 = 1701;
const IDM_CTX_TERM_PASTE: u16 = 1702;

// Child control IDs
const IDC_QC_TARGET: u16 = 2001;
const IDC_QC_PASSWORD: u16 = 2002;
const IDC_QC_CONNECT: u16 = 2003;
const IDC_QC_LOCAL: u16 = 2004;

const IDC_SESS_NEW: u16 = 2101;
const IDC_SESS_SWAP: u16 = 2102;
const IDC_SESS_FILTER: u16 = 2103;
const IDC_SESS_TREE: u16 = 2104;

const IDC_SFTP_HOME: u16 = 2201;
const IDC_SFTP_UP: u16 = 2202;
const IDC_SFTP_REFRESH: u16 = 2203;
const IDC_SFTP_LOCATE: u16 = 2204;
const IDC_SFTP_UPLOAD: u16 = 2205;
const IDC_SFTP_DOWNLOAD: u16 = 2206;
const IDC_SFTP_MKDIR: u16 = 2207;
const IDC_SFTP_CONNECT: u16 = 2208;
const IDC_SFTP_SWAP: u16 = 2209;
const IDC_SFTP_PATH: u16 = 2210;
const IDC_SFTP_GO: u16 = 2211;
const IDC_SFTP_LIST: u16 = 2212;
const IDC_SFTP_PROG_LABEL: u16 = 2213;
const IDC_SFTP_PROG_BAR: u16 = 2214;
const IDC_SFTP_CANCEL: u16 = 2215;

const IDC_QCMD_GROUP: u16 = 2301;
const IDC_QCMD_ADD: u16 = 2302;
const IDC_QCMD_OVERFLOW: u16 = 2303;
const IDC_QCMD_BTN_BASE: u16 = 2400;
const MAX_VISIBLE_QCMD_BTNS: usize = 20;

const IDC_STATUSBAR: u16 = 2500;

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
enum SidePanelKind {
    Sessions,
    Sftp,
}

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
enum DragMode {
    None,
    ResizeLeft,
    ResizeRight,
    SwapHeader(SidePanelKind),
}

struct MainApp {
    hinst: HINSTANCE,
    hwnd: HWND,
    hmenu: windows_sys::Win32::UI::WindowsAndMessaging::HMENU,
    rt: tokio::runtime::Runtime,
    storage: Storage,
    settings: AppSettings,
    sessions: Vec<SessionConfig>,
    quick_commands: Vec<QuickCommand>,

    /// Coalesces rapid background `PostMessageW(WM_APP_NET_WAKE)` notifications into at most 1 queued message.
    wake_pending: Arc<AtomicBool>,
    next_pane_id: u64,
    next_epoch: u64,
    sync_timer_active: bool,
    pending_paste_timer: Option<PendingPasteTimer>,

    // Fonts & theme brushes
    ui_font: HFONT,
    ui_font_bold: HFONT,
    bg_brush: HBRUSH,
    panel_brush: HBRUSH,
    dark_mode: bool,

    // Layout state (flexible, resizable & swappable sidebars)
    left_panel: SidePanelKind,
    right_panel: SidePanelKind,
    show_left: bool,
    show_right: bool,
    left_w: i32,
    right_w: i32,
    drag_mode: DragMode,
    left_splitter_rc: RECT,
    right_splitter_rc: RECT,
    session_header_rc: RECT,
    sftp_header_rc: RECT,

    // Top Quick Connect bar controls
    qc_lbl_target: HWND,
    qc_target: HWND,
    qc_lbl_pwd: HWND,
    qc_pwd: HWND,
    qc_btn_connect: HWND,
    qc_btn_local: HWND,
    last_qc_target: String,

    // Session Manager controls
    sess_host: HWND,
    sess_btn_new: HWND,
    sess_btn_swap: HWND,
    sess_filter: HWND,
    sess_tree: HWND,
    tree_item_to_session: HashMap<isize, String>,

    // SFTP controls
    sftp_host: HWND,
    sftp_btn_home: HWND,
    sftp_btn_up: HWND,
    sftp_btn_refresh: HWND,
    sftp_btn_locate: HWND,
    sftp_btn_upload: HWND,
    sftp_btn_download: HWND,
    sftp_btn_mkdir: HWND,
    sftp_btn_connect: HWND,
    sftp_btn_swap: HWND,
    sftp_path_edit: HWND,
    sftp_btn_go: HWND,
    sftp_list: HWND,
    sftp_prog_lbl: HWND,
    sftp_prog_bar: HWND,
    sftp_btn_cancel: HWND,

    // Center terminal workspace
    tab_strip: HWND,
    canvas: HWND,
    panes: Vec<TerminalPane>,
    active_tab: usize,

    // Bottom Quick Command Bar + Status Bar
    qcmd_group_combo: HWND,
    qcmd_btn_add: HWND,
    qcmd_btns: Vec<HWND>,
    qcmd_btn_overflow: HWND,
    qcmd_visible_ids: Vec<String>,
    qcmd_overflow_ids: Vec<String>,
    qcmd_groups: Vec<String>,
    active_qcmd_group: String,
    status_bar: HWND,
    toast_msg: String,
}

impl MainApp {
    fn new(hinst: HINSTANCE, hwnd: HWND) -> Self {
        let rt = tokio::runtime::Builder::new_multi_thread()
            .enable_all()
            .thread_name("fosterm-net")
            .build()
            .expect("failed to build Tokio runtime");

        let storage = Storage::open_default()
            .or_else(|_| Storage::open_in_memory())
            .expect("failed to initialize FOSTerm SQLite storage");
        let settings = storage.load_settings().unwrap_or_default();
        let sessions = storage.list_sessions().unwrap_or_default();
        let quick_commands = storage.list_quick_commands().unwrap_or_default();
        let dark_mode = !matches!(settings.theme, AppTheme::Light);

        let dpi = window_dpi(hwnd);
        let ui_font = create_ui_font(dpi, 9, false);
        let ui_font_bold = create_ui_font(dpi, 9, true);
        let (bg_col, panel_col) = Self::palette_colors(dark_mode);
        let bg_brush = unsafe { CreateSolidBrush(bg_col) };
        let panel_brush = unsafe { CreateSolidBrush(panel_col) };

        Self {
            hinst,
            hwnd,
            hmenu: ptr::null_mut(),
            rt,
            storage,
            show_left: settings.show_session_sidebar,
            show_right: settings.show_sftp_sidebar,
            settings,
            sessions,
            quick_commands,
            wake_pending: Arc::new(AtomicBool::new(false)),
            next_pane_id: 1,
            next_epoch: 1,
            sync_timer_active: false,
            pending_paste_timer: None,
            ui_font,
            ui_font_bold,
            bg_brush,
            panel_brush,
            dark_mode,
            left_panel: SidePanelKind::Sessions,
            right_panel: SidePanelKind::Sftp,
            left_w: 225,
            right_w: 295,
            drag_mode: DragMode::None,
            left_splitter_rc: zero_rect(),
            right_splitter_rc: zero_rect(),
            session_header_rc: zero_rect(),
            sftp_header_rc: zero_rect(),
            qc_lbl_target: ptr::null_mut(),
            qc_target: ptr::null_mut(),
            qc_lbl_pwd: ptr::null_mut(),
            qc_pwd: ptr::null_mut(),
            qc_btn_connect: ptr::null_mut(),
            qc_btn_local: ptr::null_mut(),
            last_qc_target: String::new(),
            sess_host: ptr::null_mut(),
            sess_btn_new: ptr::null_mut(),
            sess_btn_swap: ptr::null_mut(),
            sess_filter: ptr::null_mut(),
            sess_tree: ptr::null_mut(),
            tree_item_to_session: HashMap::new(),
            sftp_host: ptr::null_mut(),
            sftp_btn_home: ptr::null_mut(),
            sftp_btn_up: ptr::null_mut(),
            sftp_btn_refresh: ptr::null_mut(),
            sftp_btn_locate: ptr::null_mut(),
            sftp_btn_upload: ptr::null_mut(),
            sftp_btn_download: ptr::null_mut(),
            sftp_btn_mkdir: ptr::null_mut(),
            sftp_btn_connect: ptr::null_mut(),
            sftp_btn_swap: ptr::null_mut(),
            sftp_path_edit: ptr::null_mut(),
            sftp_btn_go: ptr::null_mut(),
            sftp_list: ptr::null_mut(),
            sftp_prog_lbl: ptr::null_mut(),
            sftp_prog_bar: ptr::null_mut(),
            sftp_btn_cancel: ptr::null_mut(),
            tab_strip: ptr::null_mut(),
            canvas: ptr::null_mut(),
            panes: Vec::new(),
            active_tab: 0,
            qcmd_group_combo: ptr::null_mut(),
            qcmd_btn_add: ptr::null_mut(),
            qcmd_btns: Vec::new(),
            qcmd_btn_overflow: ptr::null_mut(),
            qcmd_visible_ids: Vec::new(),
            qcmd_overflow_ids: Vec::new(),
            qcmd_groups: vec!["Default".to_string()],
            active_qcmd_group: "Default".to_string(),
            status_bar: ptr::null_mut(),
            toast_msg: "FOSTerm 就绪 (纯 Rust + Win32 原生引擎)".to_string(),
        }
    }

    fn palette_colors(dark: bool) -> (u32, u32) {
        if dark {
            (rgb(30, 32, 36), rgb(37, 39, 44))
        } else {
            (rgb(240, 242, 245), rgb(247, 248, 250))
        }
    }

    /// Coalesced wake callback: posts at most ONE `WM_APP_NET_WAKE` until the UI thread drains it.
    fn wake_callback(&self) -> Arc<dyn Fn() + Send + Sync> {
        let hwnd_raw = self.hwnd as usize;
        let pending = self.wake_pending.clone();
        Arc::new(move || {
            if !pending.swap(true, Ordering::AcqRel) {
                unsafe {
                    PostMessageW(hwnd_raw as HWND, WM_APP_NET_WAKE, 0, 0);
                }
            }
        })
    }

    fn build_menu(&mut self) {
        unsafe {
            let menu = CreateMenu();

            let file_menu = CreatePopupMenu();
            append_menu_item(file_menu, IDM_NEW_SSH, "新建 SSH 会话(&S)...");
            append_menu_item(file_menu, IDM_NEW_SERIAL, "新建串口会话(&R)...");
            append_menu_item(file_menu, IDM_NEW_LOCAL, "新建本地终端(&L)");
            AppendMenuW(file_menu, MF_SEPARATOR, 0, ptr::null());
            append_menu_item(file_menu, IDM_IMPORT_CRT_SESSIONS, "导入 SecureCRT 会话目录...");
            append_menu_item(file_menu, IDM_IMPORT_CRT_BUTTONS, "导入 SecureCRT 快捷按钮 (.ini)...");
            append_menu_item(file_menu, IDM_IMPORT_WINDTERM, "导入 WindTerm 会话 (.sessions)...");
            AppendMenuW(file_menu, MF_SEPARATOR, 0, ptr::null());
            append_menu_item(file_menu, IDM_EXIT, "退出(&X)");
            append_submenu(menu, file_menu, "文件(&F)");

            let view_menu = CreatePopupMenu();
            append_menu_item(view_menu, IDM_TOGGLE_LEFT, "显示左侧栏");
            append_menu_item(view_menu, IDM_TOGGLE_RIGHT, "显示右侧栏");
            append_menu_item(view_menu, IDM_SWAP_SIDES, "互换左右侧栏位置 (会话 ↔ SFTP)");
            AppendMenuW(view_menu, MF_SEPARATOR, 0, ptr::null());
            append_menu_item(view_menu, IDM_TOGGLE_QUICK_BAR, "显示底部快捷命令栏");
            append_submenu(menu, view_menu, "视图(&V)");

            let tools_menu = CreatePopupMenu();
            append_menu_item(tools_menu, IDM_CONNECT_SFTP, "连接当前会话 SFTP");
            append_menu_item(tools_menu, IDM_LOCATE_SFTP_CWD, "定位 SFTP 到 SSH 当前目录");
            AppendMenuW(tools_menu, MF_SEPARATOR, 0, ptr::null());
            append_menu_item(tools_menu, IDM_SETTINGS, "系统选项(&O)...");
            append_submenu(menu, tools_menu, "工具(&T)");

            let help_menu = CreatePopupMenu();
            append_menu_item(help_menu, IDM_ABOUT, "关于 FOSTerm(&A)");
            append_submenu(menu, help_menu, "帮助(&H)");

            SetMenu(self.hwnd, menu);
            self.hmenu = menu;
            self.sync_menu_checks();
        }
    }

    fn sync_menu_checks(&self) {
        if self.hmenu.is_null() {
            return;
        }
        unsafe {
            let chk = |b: bool| MF_BYCOMMAND | if b { MF_CHECKED } else { MF_UNCHECKED };
            CheckMenuItem(self.hmenu, IDM_TOGGLE_LEFT as u32, chk(self.show_left));
            CheckMenuItem(self.hmenu, IDM_TOGGLE_RIGHT as u32, chk(self.show_right));
            CheckMenuItem(
                self.hmenu,
                IDM_TOGGLE_QUICK_BAR as u32,
                chk(self.settings.show_quick_cmd_bar),
            );
        }
    }

    fn build_controls(&mut self) {
        apply_dark_titlebar(self.hwnd, self.dark_mode);
        self.build_menu();

        self.qc_lbl_target = mk_child(self.hinst, self.hwnd, self.ui_font, "STATIC", "快速连接:", 0, 0);
        self.qc_target = mk_child(
            self.hinst,
            self.hwnd,
            self.ui_font,
            "EDIT",
            "",
            WS_BORDER | ES_AUTOHSCROLL as u32 | WS_TABSTOP,
            IDC_QC_TARGET,
        );
        self.qc_lbl_pwd = mk_child(self.hinst, self.hwnd, self.ui_font, "STATIC", "密码:", 0, 0);
        self.qc_pwd = mk_child(
            self.hinst,
            self.hwnd,
            self.ui_font,
            "EDIT",
            "",
            WS_BORDER | ES_PASSWORD as u32 | ES_AUTOHSCROLL as u32 | WS_TABSTOP,
            IDC_QC_PASSWORD,
        );
        self.qc_btn_connect = mk_child(
            self.hinst,
            self.hwnd,
            self.ui_font,
            "BUTTON",
            "连接",
            BS_PUSHBUTTON as u32 | WS_TABSTOP,
            IDC_QC_CONNECT,
        );
        self.qc_btn_local = mk_child(
            self.hinst,
            self.hwnd,
            self.ui_font,
            "BUTTON",
            "+ 本地终端",
            BS_PUSHBUTTON as u32 | WS_TABSTOP,
            IDC_QC_LOCAL,
        );

        self.sess_host = create_panel_host(self.hinst, self.hwnd);
        self.sess_btn_new = mk_child(self.hinst, self.sess_host, self.ui_font, "BUTTON", "+新建", BS_PUSHBUTTON as u32, IDC_SESS_NEW);
        self.sess_btn_swap = mk_child(self.hinst, self.sess_host, self.ui_font, "BUTTON", "⇄", BS_PUSHBUTTON as u32, IDC_SESS_SWAP);
        self.sess_filter = mk_child(self.hinst, self.sess_host, self.ui_font, "EDIT", "", WS_BORDER | ES_AUTOHSCROLL as u32, IDC_SESS_FILTER);
        self.sess_tree = mk_child(
            self.hinst,
            self.sess_host,
            self.ui_font,
            "SysTreeView32",
            "",
            WS_BORDER | TVS_HASLINES | TVS_HASBUTTONS | TVS_LINESATROOT | TVS_SHOWSELALWAYS,
            IDC_SESS_TREE,
        );

        self.sftp_host = create_panel_host(self.hinst, self.hwnd);
        unsafe { DragAcceptFiles(self.sftp_host, 1) };

        self.sftp_btn_home = mk_child(self.hinst, self.sftp_host, self.ui_font, "BUTTON", "~", BS_PUSHBUTTON as u32, IDC_SFTP_HOME);
        self.sftp_btn_up = mk_child(self.hinst, self.sftp_host, self.ui_font, "BUTTON", "..", BS_PUSHBUTTON as u32, IDC_SFTP_UP);
        self.sftp_btn_refresh = mk_child(self.hinst, self.sftp_host, self.ui_font, "BUTTON", "刷新", BS_PUSHBUTTON as u32, IDC_SFTP_REFRESH);
        self.sftp_btn_locate = mk_child(self.hinst, self.sftp_host, self.ui_font, "BUTTON", "定位", BS_PUSHBUTTON as u32, IDC_SFTP_LOCATE);
        self.sftp_btn_upload = mk_child(self.hinst, self.sftp_host, self.ui_font, "BUTTON", "上传", BS_PUSHBUTTON as u32, IDC_SFTP_UPLOAD);
        self.sftp_btn_download = mk_child(self.hinst, self.sftp_host, self.ui_font, "BUTTON", "下载", BS_PUSHBUTTON as u32, IDC_SFTP_DOWNLOAD);
        self.sftp_btn_mkdir = mk_child(self.hinst, self.sftp_host, self.ui_font, "BUTTON", "+目录", BS_PUSHBUTTON as u32, IDC_SFTP_MKDIR);
        self.sftp_btn_connect = mk_child(self.hinst, self.sftp_host, self.ui_font, "BUTTON", "连SFTP", BS_PUSHBUTTON as u32, IDC_SFTP_CONNECT);
        self.sftp_btn_swap = mk_child(self.hinst, self.sftp_host, self.ui_font, "BUTTON", "⇄", BS_PUSHBUTTON as u32, IDC_SFTP_SWAP);
        self.sftp_path_edit = mk_child(self.hinst, self.sftp_host, self.ui_font, "EDIT", "~", WS_BORDER | ES_AUTOHSCROLL as u32, IDC_SFTP_PATH);
        self.sftp_btn_go = mk_child(self.hinst, self.sftp_host, self.ui_font, "BUTTON", "前往", BS_PUSHBUTTON as u32, IDC_SFTP_GO);
        self.sftp_list = mk_child(
            self.hinst,
            self.sftp_host,
            self.ui_font,
            "SysListView32",
            "",
            WS_BORDER | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS | WS_VSCROLL,
            IDC_SFTP_LIST,
        );
        unsafe {
            SendMessageW(self.sftp_list, LVM_SETEXTENDEDLISTVIEWSTYLE, 0, LVS_EX_FULLROWSELECT as isize);
            add_lv_column(self.sftp_list, 0, "名称", 150);
            add_lv_column(self.sftp_list, 1, "大小", 68);
            add_lv_column(self.sftp_list, 2, "类型", 52);
        }
        self.sftp_prog_lbl = mk_child(self.hinst, self.sftp_host, self.ui_font, "STATIC", "按需连接 SFTP（拖拽文件至此可上传）", 0, IDC_SFTP_PROG_LABEL);
        self.sftp_prog_bar = mk_child(self.hinst, self.sftp_host, self.ui_font, "msctls_progress32", "", 0, IDC_SFTP_PROG_BAR);
        unsafe {
            SendMessageW(self.sftp_prog_bar, PBM_SETRANGE, 0, (100isize) << 16);
        }
        self.sftp_btn_cancel = mk_child(self.hinst, self.sftp_host, self.ui_font, "BUTTON", "取消", BS_PUSHBUTTON as u32, IDC_SFTP_CANCEL);

        self.tab_strip = create_tab_strip(
            self.hinst,
            self.hwnd,
            Box::new(TabStripState::new(
                self.hwnd,
                self.settings.tab_min_width as i32,
                self.settings.tab_max_width as i32,
                self.dark_mode,
            )),
        );
        self.canvas = create_canvas_window(
            self.hinst,
            self.hwnd,
            Box::new(CanvasState::new(
                self.hwnd,
                self.settings.font_family.clone(),
                self.settings.font_size.round() as i32,
            )),
        );

        self.qcmd_group_combo = mk_child(self.hinst, self.hwnd, self.ui_font, "COMBOBOX", "", CBS_DROPDOWNLIST as u32 | WS_VSCROLL, IDC_QCMD_GROUP);
        self.qcmd_btn_add = mk_child(self.hinst, self.hwnd, self.ui_font, "BUTTON", "+", BS_PUSHBUTTON as u32, IDC_QCMD_ADD);
        for i in 0..MAX_VISIBLE_QCMD_BTNS {
            let b = mk_child(self.hinst, self.hwnd, self.ui_font, "BUTTON", "", BS_PUSHBUTTON as u32, IDC_QCMD_BTN_BASE + i as u16);
            unsafe { ShowWindow(b, SW_HIDE) };
            self.qcmd_btns.push(b);
        }
        self.qcmd_btn_overflow = mk_child(self.hinst, self.hwnd, self.ui_font, "BUTTON", "»", BS_PUSHBUTTON as u32, IDC_QCMD_OVERFLOW);
        unsafe { ShowWindow(self.qcmd_btn_overflow, SW_HIDE) };

        self.status_bar = mk_child(self.hinst, self.hwnd, self.ui_font, "msctls_statusbar32", "", 0, IDC_STATUSBAR);

        self.refresh_session_tree();
        self.refresh_quick_cmd_groups();

        let welcome = SessionConfig::new_local("Local PowerShell");
        self.open_session(&welcome, None);
        self.relayout();
    }

    // ==================== Snapshot Push & Timers ====================

    fn sync_canvas_snapshot(&self) {
        if let Some(cs) = canvas_state_mut(self.canvas) {
            if let Some(pane) = self.active_pane_ref() {
                let snap = pane.engine.snapshot(self.settings.output_highlight_enabled);
                cs.set_snapshot(Some(snap), pane.selection.normalized());
            } else {
                cs.set_snapshot(None, None);
            }
        }
        invalidate_canvas(self.canvas);
    }

    fn update_sync_flush_timer(&mut self) {
        let any_sync_pending = self.panes.iter().any(|p| p.engine.sync_deadline().is_some());
        if any_sync_pending && !self.sync_timer_active {
            unsafe { SetTimer(self.hwnd, TIMER_ID_SYNC_FLUSH, 30, None) };
            self.sync_timer_active = true;
        } else if !any_sync_pending && self.sync_timer_active {
            unsafe { KillTimer(self.hwnd, TIMER_ID_SYNC_FLUSH) };
            self.sync_timer_active = false;
        }
    }

    fn cancel_right_click_paste_timer(&mut self) {
        if self.pending_paste_timer.take().is_some() {
            unsafe { KillTimer(self.hwnd, TIMER_ID_RIGHT_CLICK_PASTE) };
        }
    }

    fn handle_timer(&mut self, timer_id: usize) {
        if timer_id == TIMER_ID_SYNC_FLUSH {
            let now = Instant::now();
            let mut active_dirty = false;
            for idx in 0..self.panes.len() {
                if let Some(res) = self.panes[idx].engine.flush_sync_if_expired(now) {
                    self.apply_feed_side_effects(idx, res);
                    if idx == self.active_tab {
                        active_dirty = true;
                    }
                }
            }
            if active_dirty {
                self.sync_canvas_snapshot();
            }
            self.update_sync_flush_timer();
        } else if timer_id == TIMER_ID_RIGHT_CLICK_PASTE {
            unsafe { KillTimer(self.hwnd, TIMER_ID_RIGHT_CLICK_PASTE) };
            if let Some(pending) = self.pending_paste_timer.take() {
                if let Some(pane) = self.panes.iter_mut().find(|p| p.matches_target(pending.target)) {
                    if pane.input.mouse.on_right_click_timer(pending.seq) == MouseDecision::LocalPaste {
                        if let Some(text) = clipboard_get_text(self.hwnd) {
                            let bytes = encode_paste_bytes(&text, pane.engine.is_bracketed_paste());
                            pane.engine.scroll_to_bottom();
                            pane.send_bytes(bytes);
                        }
                    }
                }
            }
        }
    }

    // ==================== Synchronous Canvas Event Arbitration ====================

    fn handle_canvas_event(&mut self, ev: &CanvasEvent) {
        match ev {
            CanvasEvent::Resize { cols, rows, cell_w, cell_h } => {
                if let Some(pane) = self.active_pane_mut() {
                    pane.engine.set_cell_metrics(*cell_w, *cell_h);
                    pane.resize_pty_if_changed(*cols, *rows);
                }
                self.sync_canvas_snapshot();
                self.update_status_bar();
            }
            CanvasEvent::FocusChanged(focused) => {
                if let Some(pane) = self.active_pane_mut() {
                    let modes = pane.engine.mode_snapshot();
                    if let Some(bytes) = pane.input.on_focus_change(*focused, &modes) {
                        pane.send_bytes(bytes);
                    }
                }
            }
            CanvasEvent::CaptureLost => {
                self.cancel_right_click_paste_timer();
                if let Some(pane) = self.active_pane_mut() {
                    let modes = pane.engine.mode_snapshot();
                    if let Some(rel) = pane
                        .input
                        .mouse
                        .cancel_gestures(modes.mouse_tracking != fosterm_term::MouseTrackingMode::None)
                    {
                        pane.send_bytes(rel);
                    }
                }
            }
            CanvasEvent::Key(key_ev) => {
                let global_in = self.settings.input.clone();
                let mut completed_cmd: Option<String> = None;
                let mut need_copy = false;
                let mut need_paste = false;
                let mut need_redraw = false;

                if let Some(pane) = self.active_pane_mut() {
                    let modes = pane.engine.mode_snapshot();
                    let eff = pane.effective_input_settings(&global_in);
                    let has_sel = pane.selection.has_selection();
                    let (decision, cmd) = pane.input.handle_key(*key_ev, &modes, &eff, has_sel);
                    completed_cmd = cmd;
                    match decision {
                        KeyDecision::SendBytes(bytes) => {
                            pane.engine.scroll_to_bottom();
                            if pane.selection.has_selection() {
                                pane.selection.clear();
                                need_redraw = true;
                            }
                            pane.send_bytes(bytes);
                        }
                        KeyDecision::LocalCopy => need_copy = true,
                        KeyDecision::LocalPaste => need_paste = true,
                        KeyDecision::None => {}
                    }
                }

                if need_copy {
                    self.copy_active_selection();
                }
                if need_paste {
                    self.paste_into_active_pane();
                }
                if let Some(cmd) = completed_cmd {
                    if self.settings.autocomplete_enabled {
                        let _ = self.storage.record_command_history(&cmd);
                    }
                }
                if need_redraw {
                    self.sync_canvas_snapshot();
                }
            }
            CanvasEvent::Utf16Char { unit } => {
                let mut need_redraw = false;
                if let Some(pane) = self.active_pane_mut() {
                    if let Some(ch) = pane.input.feed_utf16_unit(*unit) {
                        let mut buf = [0u8; 4];
                        let s = ch.encode_utf8(&mut buf);
                        let modes = pane.engine.mode_snapshot();
                        pane.input.record_text_input(s, &modes);
                        pane.engine.scroll_to_bottom();
                        if pane.selection.has_selection() {
                            pane.selection.clear();
                            need_redraw = true;
                        }
                        pane.send_bytes(s.as_bytes().to_vec());
                    }
                }
                if need_redraw {
                    self.sync_canvas_snapshot();
                }
            }
            CanvasEvent::Mouse(mouse_ev) => {
                let global_in = self.settings.input.clone();
                let decision = if let Some(pane) = self.active_pane_mut() {
                    let modes = pane.engine.mode_snapshot();
                    let eff = pane.effective_input_settings(&global_in);
                    Some((pane.target(), pane.input.mouse.handle_event(*mouse_ev, &modes, &eff)))
                } else {
                    None
                };

                if let Some((target, dec)) = decision {
                    match dec {
                        MouseDecision::None => {}
                        MouseDecision::SendBytes(bytes) => {
                            if let Some(pane) = self.active_pane_mut() {
                                pane.send_bytes(bytes);
                            }
                        }
                        MouseDecision::LocalStartSelection(cell) => {
                            if let Some(pane) = self.active_pane_mut() {
                                pane.selection.anchor = Some(cell);
                                pane.selection.current = Some(cell);
                            }
                            self.sync_canvas_snapshot();
                        }
                        MouseDecision::LocalUpdateSelection(cell) => {
                            if let Some(pane) = self.active_pane_mut() {
                                if pane.selection.anchor.is_none() {
                                    pane.selection.anchor = Some(cell);
                                }
                                pane.selection.current = Some(cell);
                            }
                            self.sync_canvas_snapshot();
                        }
                        MouseDecision::LocalEndSelection => {
                            self.copy_active_selection();
                        }
                        MouseDecision::LocalPaste => {
                            self.paste_into_active_pane();
                        }
                        MouseDecision::LocalContextMenu(_) => {
                            self.show_terminal_context_menu();
                        }
                        MouseDecision::LocalScroll(lines) => {
                            if let Some(pane) = self.active_pane_mut() {
                                pane.engine.scroll_display(lines);
                            }
                            self.sync_canvas_snapshot();
                        }
                        MouseDecision::ScheduleRightClickPaste { seq, delay_ms } => {
                            self.cancel_right_click_paste_timer();
                            self.pending_paste_timer = Some(PendingPasteTimer { target, seq });
                            unsafe {
                                SetTimer(
                                    self.hwnd,
                                    TIMER_ID_RIGHT_CLICK_PASTE,
                                    delay_ms.min(u32::MAX as u64) as u32,
                                    None,
                                );
                            }
                        }
                    }
                }
            }
        }
    }

    fn copy_active_selection(&self) {
        if let Some(pane) = self.active_pane_ref() {
            let snap = pane.engine.snapshot(false);
            if let Some(text) = pane.selection.extract_text(&snap) {
                clipboard_set_text(self.hwnd, &text);
            }
        }
    }

    fn paste_into_active_pane(&mut self) {
        let Some(text) = clipboard_get_text(self.hwnd) else {
            return;
        };
        if text.is_empty() {
            return;
        }
        if let Some(pane) = self.active_pane_mut() {
            pane.engine.scroll_to_bottom();
            let bytes = encode_paste_bytes(&text, pane.engine.is_bracketed_paste());
            pane.send_bytes(bytes);
        }
    }

    fn show_terminal_context_menu(&mut self) {
        let mut pt = POINT { x: 0, y: 0 };
        unsafe {
            GetCursorPos(&mut pt);
            let pop = CreatePopupMenu();
            append_menu_item(pop, IDM_CTX_TERM_COPY, "复制选中 (Ctrl+Shift+C)");
            append_menu_item(pop, IDM_CTX_TERM_PASTE, "粘贴 (Ctrl+Shift+V)");
            let cmd = TrackPopupMenu(
                pop,
                TPM_LEFTALIGN | TPM_TOPALIGN | TPM_RETURNCMD | TPM_RIGHTBUTTON,
                pt.x,
                pt.y,
                0,
                self.hwnd,
                ptr::null(),
            ) as u16;
            DestroyMenu(pop);
            match cmd {
                IDM_CTX_TERM_COPY => self.copy_active_selection(),
                IDM_CTX_TERM_PASTE => self.paste_into_active_pane(),
                _ => {}
            }
        }
    }

    // ==================== Layout & Resizable / Swappable Sidebars ====================

    fn relayout(&mut self) {
        let mut rc = zero_rect();
        unsafe { GetClientRect(self.hwnd, &mut rc) };
        let w = (rc.right - rc.left).max(320);
        let h = (rc.bottom - rc.top).max(240);
        let dpi = window_dpi(self.hwnd);
        let s = |v| scale_px(v, dpi);

        let qc_h = s(30);
        let status_h = s(22);
        let qcmd_h = if self.settings.show_quick_cmd_bar { s(28) } else { 0 };
        let split_w = s(5);
        let tab_h = s(28);
        let hdr_h = s(24);

        unsafe {
            let mut x = s(6);
            let y = s(4);
            let bh = s(22);
            MoveWindow(self.qc_lbl_target, x, y + s(3), s(62), bh, 1);
            x += s(64);
            let target_w = s(220).min((w - s(360)).max(s(120)));
            MoveWindow(self.qc_target, x, y, target_w, bh, 1);
            x += target_w + s(8);
            MoveWindow(self.qc_lbl_pwd, x, y + s(3), s(36), bh, 1);
            x += s(38);
            MoveWindow(self.qc_pwd, x, y, s(110), bh, 1);
            x += s(116);
            MoveWindow(self.qc_btn_connect, x, y, s(56), bh, 1);
            x += s(62);
            MoveWindow(self.qc_btn_local, x, y, s(78), bh, 1);
        }

        let body_top = qc_h;
        let body_bottom = (h - status_h - qcmd_h).max(body_top + s(80));
        let body_h = body_bottom - body_top;

        let max_side = (w / 2).max(s(150));
        let left_w_px = if self.show_left {
            scale_px(self.left_w, dpi).clamp(s(150), max_side)
        } else {
            0
        };
        let right_w_px = if self.show_right {
            scale_px(self.right_w, dpi).clamp(s(180), max_side)
        } else {
            0
        };

        let left_rc = RECT { left: 0, top: body_top, right: left_w_px, bottom: body_bottom };
        self.left_splitter_rc = if self.show_left {
            RECT { left: left_w_px, top: body_top, right: left_w_px + split_w, bottom: body_bottom }
        } else {
            zero_rect()
        };

        let right_rc = RECT {
            left: (w - right_w_px).max(left_w_px + split_w),
            top: body_top,
            right: w,
            bottom: body_bottom,
        };
        self.right_splitter_rc = if self.show_right {
            RECT { left: right_rc.left - split_w, top: body_top, right: right_rc.left, bottom: body_bottom }
        } else {
            zero_rect()
        };

        let center_left = if self.show_left { left_w_px + split_w } else { 0 };
        let center_right = if self.show_right {
            (right_rc.left - split_w).max(center_left + s(120))
        } else {
            w
        };
        let center_w = (center_right - center_left).max(s(120));

        self.session_header_rc = zero_rect();
        self.sftp_header_rc = zero_rect();

        let place_side = |this: &mut Self, kind: SidePanelKind, visible: bool, r: RECT| {
            let host = match kind {
                SidePanelKind::Sessions => this.sess_host,
                SidePanelKind::Sftp => this.sftp_host,
            };
            unsafe { ShowWindow(host, if visible { SW_SHOW } else { SW_HIDE }) };
            if !visible {
                return;
            }
            let header_r = RECT { left: r.left, top: r.top, right: r.right, bottom: r.top + hdr_h };
            match kind {
                SidePanelKind::Sessions => this.session_header_rc = header_r,
                SidePanelKind::Sftp => this.sftp_header_rc = header_r,
            }
            let host_top = r.top + hdr_h;
            let host_w = (r.right - r.left).max(10);
            let host_h = (r.bottom - host_top).max(10);
            unsafe { MoveWindow(host, r.left, host_top, host_w, host_h, 1) };
            match kind {
                SidePanelKind::Sessions => this.layout_sessions_panel(host_w, host_h, dpi),
                SidePanelKind::Sftp => this.layout_sftp_panel(host_w, host_h, dpi),
            }
        };

        let left_kind = self.left_panel;
        let right_kind = self.right_panel;
        let show_l = self.show_left;
        let show_r = self.show_right;
        place_side(self, left_kind, show_l, left_rc);
        place_side(self, right_kind, show_r, right_rc);

        unsafe {
            MoveWindow(self.tab_strip, center_left, body_top, center_w, tab_h, 1);
            MoveWindow(self.canvas, center_left, body_top + tab_h, center_w, (body_h - tab_h).max(40), 1);
        }

        self.layout_quick_cmd_bar(w, body_bottom, qcmd_h, dpi);

        unsafe {
            MoveWindow(self.status_bar, 0, h - status_h, w, status_h, 1);
            InvalidateRect(self.hwnd, ptr::null(), 1);
        }
    }

    fn layout_sessions_panel(&self, w: i32, h: i32, dpi: u32) {
        let s = |v| scale_px(v, dpi);
        let pad = s(4);
        let row_h = s(22);
        unsafe {
            let swap_w = s(26);
            let new_w = s(48);
            let filter_w = (w - pad * 4 - new_w - swap_w).max(s(40));
            MoveWindow(self.sess_filter, pad, pad, filter_w, row_h, 1);
            MoveWindow(self.sess_btn_new, pad * 2 + filter_w, pad, new_w, row_h, 1);
            MoveWindow(self.sess_btn_swap, pad * 3 + filter_w + new_w, pad, swap_w, row_h, 1);
            let tree_top = pad * 2 + row_h;
            MoveWindow(self.sess_tree, pad, tree_top, (w - pad * 2).max(20), (h - tree_top - pad).max(20), 1);
        }
    }

    fn layout_sftp_panel(&self, w: i32, h: i32, dpi: u32) {
        let s = |v| scale_px(v, dpi);
        let pad = s(4);
        let bh = s(22);

        unsafe {
            let mut x = pad;
            let y1 = pad;
            for &(btn, bw) in &[
                (self.sftp_btn_home, s(24)),
                (self.sftp_btn_up, s(24)),
                (self.sftp_btn_refresh, s(40)),
                (self.sftp_btn_locate, s(40)),
                (self.sftp_btn_connect, s(54)),
                (self.sftp_btn_swap, s(26)),
            ] {
                MoveWindow(btn, x, y1, bw, bh, 1);
                x += bw + s(3);
            }

            let y2 = y1 + bh + s(3);
            let mut x2 = pad;
            for &(btn, bw) in &[
                (self.sftp_btn_upload, s(46)),
                (self.sftp_btn_download, s(46)),
                (self.sftp_btn_mkdir, s(48)),
            ] {
                MoveWindow(btn, x2, y2, bw, bh, 1);
                x2 += bw + s(3);
            }

            let y3 = y2 + bh + s(4);
            let go_w = s(38);
            MoveWindow(self.sftp_path_edit, pad, y3, (w - pad * 3 - go_w).max(40), bh, 1);
            MoveWindow(self.sftp_btn_go, w - pad - go_w, y3, go_w, bh, 1);

            let has_transfer = self
                .active_pane_ref()
                .and_then(|t| t.sftp.active_transfer.as_ref())
                .is_some();
            let footer_h = if has_transfer { s(48) } else { s(22) };
            let list_top = y3 + bh + s(4);
            let list_h = (h - list_top - footer_h - pad).max(40);
            MoveWindow(self.sftp_list, pad, list_top, (w - pad * 2).max(40), list_h, 1);

            let fy = list_top + list_h + s(4);
            MoveWindow(self.sftp_prog_lbl, pad, fy, (w - pad * 2).max(40), s(18), 1);
            if has_transfer {
                ShowWindow(self.sftp_prog_bar, SW_SHOW);
                ShowWindow(self.sftp_btn_cancel, SW_SHOW);
                let cancel_w = s(44);
                MoveWindow(self.sftp_prog_bar, pad, fy + s(20), (w - pad * 3 - cancel_w).max(40), s(18), 1);
                MoveWindow(self.sftp_btn_cancel, w - pad - cancel_w, fy + s(19), cancel_w, s(20), 1);
            } else {
                ShowWindow(self.sftp_prog_bar, SW_HIDE);
                ShowWindow(self.sftp_btn_cancel, SW_HIDE);
            }
        }
    }

    fn layout_quick_cmd_bar(&mut self, w: i32, top: i32, bar_h: i32, dpi: u32) {
        let show = self.settings.show_quick_cmd_bar && bar_h > 0;
        unsafe {
            let sw = if show { SW_SHOW } else { SW_HIDE };
            ShowWindow(self.qcmd_group_combo, sw);
            ShowWindow(self.qcmd_btn_add, sw);
            if !show {
                for &b in &self.qcmd_btns {
                    ShowWindow(b, SW_HIDE);
                }
                ShowWindow(self.qcmd_btn_overflow, SW_HIDE);
                return;
            }
        }

        let s = |v| scale_px(v, dpi);
        let pad = s(4);
        let bh = s(22);
        let y = top + s(3);
        let combo_w = s(108);
        let add_w = s(24);
        let overflow_w = s(26);

        unsafe {
            MoveWindow(self.qcmd_group_combo, pad, y, combo_w, s(200), 1);
            MoveWindow(self.qcmd_btn_add, pad * 2 + combo_w, y, add_w, bh, 1);
        }

        let mut x = pad * 3 + combo_w + add_w;
        let right_limit = w - pad - overflow_w - s(4);

        let group_cmds: Vec<QuickCommand> = self
            .quick_commands
            .iter()
            .filter(|c| c.group.eq_ignore_ascii_case(&self.active_qcmd_group))
            .cloned()
            .collect();

        self.qcmd_visible_ids.clear();
        self.qcmd_overflow_ids.clear();

        let custom_w = self.settings.quick_cmd_button_width as i32;
        for (i, qc) in group_cmds.iter().enumerate() {
            let btn_w = if custom_w > 0 {
                scale_px(custom_w.clamp(36, 260), dpi)
            } else {
                let est = (qc.label.chars().count() as i32 * 9 + 18).clamp(44, 150);
                scale_px(est, dpi)
            };
            if i < self.qcmd_btns.len() && x + btn_w <= right_limit {
                let btn = self.qcmd_btns[i];
                set_window_text(btn, &qc.label);
                unsafe {
                    MoveWindow(btn, x, y, btn_w, bh, 1);
                    ShowWindow(btn, SW_SHOW);
                }
                self.qcmd_visible_ids.push(qc.id.clone());
                x += btn_w + s(4);
            } else {
                self.qcmd_overflow_ids.push(qc.id.clone());
            }
        }

        for idx in self.qcmd_visible_ids.len()..self.qcmd_btns.len() {
            unsafe { ShowWindow(self.qcmd_btns[idx], SW_HIDE) };
        }

        unsafe {
            if !self.qcmd_overflow_ids.is_empty() {
                MoveWindow(self.qcmd_btn_overflow, w - pad - overflow_w, y, overflow_w, bh, 1);
                ShowWindow(self.qcmd_btn_overflow, SW_SHOW);
            } else {
                ShowWindow(self.qcmd_btn_overflow, SW_HIDE);
            }
        }
    }

    fn swap_sidebars(&mut self) {
        std::mem::swap(&mut self.left_panel, &mut self.right_panel);
        std::mem::swap(&mut self.left_w, &mut self.right_w);
        self.toast_msg = "已互换左右侧栏位置".to_string();
        self.relayout();
        self.update_status_bar();
    }

    // ==================== Session Tree & Quick Commands ====================

    fn refresh_session_tree(&mut self) {
        self.tree_item_to_session.clear();
        let filter = get_window_text(self.sess_filter).trim().to_ascii_lowercase();
        unsafe {
            SendMessageW(self.sess_tree, TVM_DELETEITEM, 0, TVI_ROOT);
        }

        let mut grouped: BTreeMap<String, Vec<&SessionConfig>> = BTreeMap::new();
        for s in &self.sessions {
            if !filter.is_empty()
                && !s.name.to_ascii_lowercase().contains(&filter)
                && !s.host.to_ascii_lowercase().contains(&filter)
                && !s.group.to_ascii_lowercase().contains(&filter)
            {
                continue;
            }
            let grp = if s.group.trim().is_empty() {
                "Default".to_string()
            } else {
                s.group.trim().to_string()
            };
            grouped.entry(grp).or_default().push(s);
        }

        for (grp, list) in grouped {
            let grp_label = format!("{} ({})", grp, list.len());
            let h_grp = tv_insert_item(self.sess_tree, TVI_ROOT, &grp_label);
            for s in list {
                let tag = match s.protocol {
                    Protocol::Ssh => "[SSH]",
                    Protocol::Serial => "[COM]",
                    Protocol::LocalShell => "[LOC]",
                };
                let label = format!("{tag} {}", s.name);
                let h_item = tv_insert_item(self.sess_tree, h_grp, &label);
                self.tree_item_to_session.insert(h_item, s.id.clone());
            }
            unsafe {
                SendMessageW(self.sess_tree, TVM_EXPAND, TVE_EXPAND as usize, h_grp);
            }
        }
    }

    fn selected_session_id(&self) -> Option<String> {
        let h_sel = unsafe { SendMessageW(self.sess_tree, TVM_GETNEXTITEM, TVGN_CARET as usize, 0) };
        if h_sel == 0 { None } else { self.tree_item_to_session.get(&h_sel).cloned() }
    }

    fn refresh_quick_cmd_groups(&mut self) {
        let mut groups: Vec<String> = vec!["Default".to_string()];
        for c in &self.quick_commands {
            if !groups.iter().any(|g| g.eq_ignore_ascii_case(&c.group)) {
                groups.push(c.group.clone());
            }
        }
        self.qcmd_groups = groups;
        if !self.qcmd_groups.iter().any(|g| g.eq_ignore_ascii_case(&self.active_qcmd_group)) {
            self.active_qcmd_group = "Default".to_string();
        }
        unsafe {
            SendMessageW(self.qcmd_group_combo, CB_RESETCONTENT, 0, 0);
            let mut sel = 0usize;
            for (i, g) in self.qcmd_groups.iter().enumerate() {
                let w = to_wide(g);
                SendMessageW(self.qcmd_group_combo, CB_ADDSTRING, 0, w.as_ptr() as isize);
                if g.eq_ignore_ascii_case(&self.active_qcmd_group) {
                    sel = i;
                }
            }
            SendMessageW(self.qcmd_group_combo, CB_SETCURSEL, sel, 0);
        }
    }

    fn sync_active_tab_quick_group(&mut self) {
        if let Some(grp) = self.active_pane_ref().and_then(|t| t.quick_cmd_group.clone()) {
            self.active_qcmd_group = grp;
        } else {
            self.active_qcmd_group = "Default".to_string();
        }
        self.refresh_quick_cmd_groups();
        self.relayout();
    }

    fn execute_quick_command(&mut self, cmd_id: &str) {
        let Some(qc) = self.quick_commands.iter().find(|c| c.id == cmd_id).cloned() else {
            return;
        };
        let Some((transport, alive_token)) = self
            .active_pane_ref()
            .and_then(|p| p.transport.clone().map(|tr| (tr, p.alive_token.clone())))
        else {
            self.toast_msg = "当前标签未连接，无法发送快捷命令".to_string();
            self.update_status_bar();
            return;
        };

        let mode = if qc.securecrt_mode {
            EscapeMode::SecureCrt
        } else if qc.parse_escapes {
            EscapeMode::Standard
        } else {
            EscapeMode::None
        };
        let steps = parse_quick_command_steps(&qc.command, qc.auto_enter, mode);
        if steps.is_empty() {
            return;
        }

        // Bound to the pane's `alive_token` (connection epoch): aborts immediately on close/reconnect!
        self.rt.spawn(async move {
            for step in steps {
                if !alive_token.load(Ordering::Acquire) {
                    break;
                }
                if step.delay_ms > 0 {
                    tokio::time::sleep(std::time::Duration::from_millis(step.delay_ms)).await;
                }
                if !alive_token.load(Ordering::Acquire) {
                    break;
                }
                if !step.payload.is_empty() && !transport.send_bytes_async(step.payload).await {
                    break;
                }
            }
        });
        unsafe { SetFocus(self.canvas) };
    }

    // ==================== Pane / Tab Lifecycle ====================

    fn active_pane_ref(&self) -> Option<&TerminalPane> {
        self.panes.get(self.active_tab)
    }

    fn active_pane_mut(&mut self) -> Option<&mut TerminalPane> {
        self.panes.get_mut(self.active_tab)
    }

    fn open_session(&mut self, session: &SessionConfig, override_password: Option<String>) {
        let (cols, rows, cell_w, cell_h) = canvas_state_mut(self.canvas)
            .map(|cs| {
                let (c, r) = cs.measure_grid(self.canvas);
                (c as usize, r as usize, cs.cell_w.max(1) as u16, cs.cell_h.max(1) as u16)
            })
            .unwrap_or((100, 30, 8, 16));

        let mut engine = TerminalEngine::new(cols, rows, self.settings.scrollback_lines);
        engine.set_cell_metrics(cell_w, cell_h);

        let wake = self.wake_callback();
        let term_type = normalize_term_type(&session.term_type);

        let (transport, event_rx, status, status_text) = match session.protocol {
            Protocol::LocalShell => match spawn_local_shell(
                session.local_shell.clone(),
                term_type.clone(),
                cols as u16,
                rows as u16,
                wake,
            ) {
                Ok((h, rx)) => (Some(h), Some(rx), TabStatus::Connected, "本地终端已就绪".to_string()),
                Err(e) => (None, None, TabStatus::Disconnected, format!("本地终端启动失败: {e}")),
            },
            Protocol::Serial => match spawn_serial(session.serial.clone(), wake) {
                Ok((h, rx)) => (
                    Some(h),
                    Some(rx),
                    TabStatus::Connected,
                    format!("{} @ {} bps", session.serial.port_name, session.serial.baud_rate),
                ),
                Err(e) => (None, None, TabStatus::Disconnected, format!("串口打开失败: {e}")),
            },
            Protocol::Ssh => {
                let password = override_password.or_else(|| {
                    session
                        .encrypted_password
                        .as_deref()
                        .and_then(|ct| unprotect_secret(ct).ok())
                        .filter(|p| !p.is_empty())
                });
                let passphrase = session
                    .encrypted_passphrase
                    .as_deref()
                    .and_then(|ct| unprotect_secret(ct).ok())
                    .filter(|p| !p.is_empty());

                let params = SshConnectParams {
                    host: session.host.clone(),
                    port: if session.port == 0 { 22 } else { session.port },
                    username: if session.username.is_empty() {
                        "root".to_string()
                    } else {
                        session.username.clone()
                    },
                    auth_method: session.auth_method,
                    password,
                    private_key_path: session.private_key_path.clone(),
                    passphrase,
                    term_type: term_type.clone(),
                    keepalive_secs: self.settings.ssh_keepalive_secs,
                    cols: cols as u16,
                    rows: rows as u16,
                    auto_open_sftp: self.settings.auto_connect_sftp,
                };
                let (h, rx) = spawn_ssh(self.rt.handle(), params, wake);
                (
                    Some(h),
                    Some(rx),
                    TabStatus::Connecting,
                    format!("正在连接 {}@{}:{}...", session.username, session.host, session.port),
                )
            }
        };

        let pane_id = PaneId(self.next_pane_id);
        self.next_pane_id += 1;
        let epoch = ConnectionEpoch(self.next_epoch);
        self.next_epoch += 1;

        let saved_session_id = if self.sessions.iter().any(|s| s.id == session.id) {
            Some(session.id.clone())
        } else {
            None
        };
        let pane = TerminalPane {
            pane_id,
            epoch,
            alive_token: Arc::new(AtomicBool::new(true)),
            session_id: saved_session_id,
            title: session.name.clone(),
            protocol: session.protocol,
            term_type,
            status,
            status_text,
            engine,
            input: PaneInputState::new(),
            input_overrides: session.input_overrides.clone(),
            selection: PaneSelection::default(),
            transport,
            event_rx,
            sftp: TabSftpState::new(),
            quick_cmd_group: session.quick_cmd_group.clone(),
            last_pty_size: (cols as u16, rows as u16),
        };
        self.panes.push(pane);
        let new_idx = self.panes.len() - 1;
        self.activate_tab(new_idx);
    }

    fn activate_tab(&mut self, idx: usize) {
        // Properly deactivate old pane (send missing mouse release + focus-out, cancel timers).
        self.cancel_right_click_paste_timer();
        if self.active_tab != idx {
            if let Some(old_pane) = self.panes.get_mut(self.active_tab) {
                let modes = old_pane.engine.mode_snapshot();
                let bytes = old_pane.input.on_deactivate_view(&modes);
                old_pane.send_bytes(bytes);
            }
        }

        if self.panes.is_empty() {
            self.active_tab = 0;
            self.sync_tab_strip();
            self.refresh_sftp_list_ui();
            self.update_status_bar();
            self.sync_canvas_snapshot();
            return;
        }

        self.active_tab = idx.min(self.panes.len() - 1);
        let (cols, rows, cell_w, cell_h) = canvas_state_mut(self.canvas)
            .map(|cs| {
                let (c, r) = cs.measure_grid(self.canvas);
                (c, r, cs.cell_w.max(1) as u16, cs.cell_h.max(1) as u16)
            })
            .unwrap_or((80, 24, 8, 16));

        if let Some(pane) = self.active_pane_mut() {
            pane.engine.set_cell_metrics(cell_w, cell_h);
            pane.resize_pty_if_changed(cols, rows);
            let modes = pane.engine.mode_snapshot();
            if let Some(focus_in) = pane.input.on_focus_change(true, &modes) {
                pane.send_bytes(focus_in);
            }
        }

        self.sync_tab_strip();
        self.sync_active_tab_quick_group();
        self.refresh_sftp_list_ui();
        self.update_status_bar();
        self.sync_canvas_snapshot();
        unsafe { SetFocus(self.canvas) };
    }

    fn close_tab(&mut self, idx: usize) {
        if idx >= self.panes.len() {
            return;
        }
        self.cancel_right_click_paste_timer();
        let mut pane = self.panes.remove(idx);
        pane.shutdown();
        let next = if self.panes.is_empty() {
            0
        } else {
            self.active_tab.min(self.panes.len() - 1)
        };
        self.active_tab = next;
        self.activate_tab(next);
        self.update_sync_flush_timer();
    }

    fn reorder_tab(&mut self, from: usize, to: usize) {
        if from >= self.panes.len() || to >= self.panes.len() || from == to {
            return;
        }
        let item = self.panes.remove(from);
        self.panes.insert(to, item);
        if self.active_tab == from {
            self.active_tab = to;
        } else if from < self.active_tab && to >= self.active_tab {
            self.active_tab -= 1;
        } else if from > self.active_tab && to <= self.active_tab {
            self.active_tab += 1;
        }
        self.sync_tab_strip();
        self.sync_canvas_snapshot();
    }

    fn sync_tab_strip(&self) {
        if let Some(ts) = tab_strip_state_mut(self.tab_strip) {
            ts.items = self
                .panes
                .iter()
                .map(|t| TabItemInfo {
                    title: t.title.clone(),
                    status: t.status,
                })
                .collect();
            ts.active_index = self.active_tab;
            ts.min_tab_w = self.settings.tab_min_width as i32;
            ts.max_tab_w = self.settings.tab_max_width as i32;
            ts.dark = self.dark_mode;
            unsafe { InvalidateRect(self.tab_strip, ptr::null(), 0) };
        }
    }

    fn update_status_bar(&self) {
        let text = if let Some(pane) = self.active_pane_ref() {
            let cwd = pane.engine.current_cwd().unwrap_or("");
            let modes = pane.engine.mode_snapshot();
            let mode_badge = if modes.is_tui_active() { " [TUI]" } else { "" };
            format!(
                "  [{}]{mode_badge} {}  |  $TERM={}  |  {}×{}  |  {}  |  {}",
                pane.protocol.label(),
                pane.title,
                pane.term_type,
                pane.engine.cols(),
                pane.engine.rows(),
                if cwd.is_empty() { &pane.status_text } else { cwd },
                self.toast_msg
            )
        } else {
            format!("  无活动会话  |  {}", self.toast_msg)
        };
        let w = to_wide(&text);
        unsafe {
            SendMessageW(self.status_bar, SB_SETTEXTW, 0, w.as_ptr() as isize);
        }
    }

    // ==================== Background Event Polling (Coalesced WM_APP_NET_WAKE) ====================

    fn apply_feed_side_effects(&self, pane_idx: usize, res: fosterm_term::TerminalFeedResult) {
        let Some(pane) = self.panes.get(pane_idx) else {
            return;
        };
        for reply in res.pty_writes {
            pane.send_bytes(reply);
        }
        if !res.clipboard_writes.is_empty() {
            let eff = pane.effective_input_settings(&self.settings.input);
            // Allow OSC 52 writes only when permitted and within size limit (active pane or foreground).
            if eff.allow_osc52_write && pane_idx == self.active_tab {
                for text in res.clipboard_writes {
                    if text.len() <= eff.osc52_max_bytes {
                        clipboard_set_text(self.hwnd, &text);
                    }
                }
            }
        }
    }

    fn poll_all_events(&mut self) {
        // Clear coalescing flag BEFORE draining so concurrent producer wakeups are never missed!
        self.wake_pending.store(false, Ordering::Release);

        let mut active_dirty = false;
        let mut tabs_changed = false;
        let mut sftp_changed = false;

        let wake = self.wake_callback();
        // Per-pane fair budget per UI turn prevents a noisy background log from starving input.
        const MAX_EVENTS_PER_PANE: usize = 64;
        let mut hit_budget = false;

        for idx in 0..self.panes.len() {
            let mut drained = Vec::new();
            if let Some(rx) = self.panes[idx].event_rx.as_mut() {
                for _ in 0..MAX_EVENTS_PER_PANE {
                    match rx.try_recv() {
                        Ok(ev) => drained.push(ev),
                        Err(_) => break,
                    }
                }
                if drained.len() == MAX_EVENTS_PER_PANE {
                    hit_budget = true;
                }
            }

            for ev in drained {
                match ev {
                    TransportEvent::Connected => {
                        self.panes[idx].status = TabStatus::Connected;
                        self.panes[idx].status_text = "已连接".to_string();
                        tabs_changed = true;
                    }
                    TransportEvent::Output(bytes) => {
                        let res = self.panes[idx].engine.feed_with_events(&bytes);
                        self.apply_feed_side_effects(idx, res);
                        if idx == self.active_tab {
                            active_dirty = true;
                        }
                    }
                    TransportEvent::Status(msg) => {
                        self.panes[idx].status_text = msg;
                        if idx == self.active_tab {
                            active_dirty = true;
                        }
                    }
                    TransportEvent::Disconnected(reason) => {
                        self.panes[idx].status = TabStatus::Disconnected;
                        self.panes[idx].status_text = reason.clone();
                        self.panes[idx].alive_token.store(false, Ordering::Release);
                        let banner = format!("\r\n\x1b[33m[连接已断开: {reason}]\x1b[0m\r\n");
                        let _ = self.panes[idx].engine.feed(banner.as_bytes());
                        tabs_changed = true;
                        if idx == self.active_tab {
                            active_dirty = true;
                        }
                    }
                    TransportEvent::SftpReady(client) => {
                        let tx = self.panes[idx].sftp.async_tx.clone();
                        let path = self.panes[idx].sftp.current_path.clone();
                        self.panes[idx].sftp.client = Some(client.clone());
                        self.panes[idx].sftp.busy = true;
                        self.panes[idx].sftp.status_line = "SFTP 已连接，正在加载目录...".to_string();
                        let w_cb = wake.clone();
                        self.rt.spawn(async move {
                            match client.list_dir(&path).await {
                                Ok((abs, entries)) => {
                                    let _ = tx.send(SftpAsyncMsg::DirListed { path: abs, entries });
                                }
                                Err(e) => {
                                    let _ = tx.send(SftpAsyncMsg::OpError(e.to_string()));
                                }
                            }
                            w_cb();
                        });
                        if idx == self.active_tab {
                            sftp_changed = true;
                        }
                    }
                }
            }

            let mut sftp_msgs = Vec::new();
            while let Ok(msg) = self.panes[idx].sftp.async_rx.try_recv() {
                sftp_msgs.push(msg);
            }
            for msg in sftp_msgs {
                match msg {
                    SftpAsyncMsg::DirListed { path, entries } => {
                        self.panes[idx].sftp.current_path = path;
                        self.panes[idx].sftp.entries = entries;
                        self.panes[idx].sftp.busy = false;
                        self.panes[idx].sftp.status_line = format!(
                            "共 {} 项（拖拽本地文件可上传）",
                            self.panes[idx].sftp.entries.len()
                        );
                        if idx == self.active_tab {
                            sftp_changed = true;
                        }
                    }
                    SftpAsyncMsg::OpError(err) => {
                        self.panes[idx].sftp.busy = false;
                        self.panes[idx].sftp.status_line = format!("错误: {err}");
                        if idx == self.active_tab {
                            sftp_changed = true;
                        }
                    }
                    SftpAsyncMsg::Progress(prog) => {
                        if prog.finished {
                            self.panes[idx].sftp.active_transfer = None;
                            self.panes[idx].sftp.cancel_flag = None;
                            self.panes[idx].sftp.status_line = match prog.error {
                                Some(err) => format!("传输失败: {err}"),
                                None => format!("已完成: {}", prog.file_name),
                            };
                            if matches!(prog.direction, TransferDirection::Upload) {
                                if let Some(client) = self.panes[idx].sftp.client.clone() {
                                    let tx = self.panes[idx].sftp.async_tx.clone();
                                    let dir = self.panes[idx].sftp.current_path.clone();
                                    let w_cb = wake.clone();
                                    self.rt.spawn(async move {
                                        if let Ok((abs, entries)) = client.list_dir(&dir).await {
                                            let _ = tx.send(SftpAsyncMsg::DirListed { path: abs, entries });
                                            w_cb();
                                        }
                                    });
                                }
                            }
                        } else {
                            self.panes[idx].sftp.active_transfer = Some(prog);
                        }
                        if idx == self.active_tab {
                            sftp_changed = true;
                        }
                    }
                }
            }
        }

        self.update_sync_flush_timer();

        if tabs_changed {
            self.sync_tab_strip();
        }
        if active_dirty {
            self.sync_canvas_snapshot();
            self.update_status_bar();
        }
        if sftp_changed {
            self.refresh_sftp_list_ui();
            self.relayout();
        }
        if hit_budget {
            wake();
        }
    }

    // ==================== SFTP Panel Actions & Panel-Scoped Conflict Modal ====================

    fn refresh_sftp_list_ui(&self) {
        unsafe {
            SendMessageW(self.sftp_list, LVM_DELETEALLITEMS, 0, 0);
        }
        let Some(tab) = self.active_pane_ref() else {
            set_window_text(self.sftp_path_edit, "~");
            set_window_text(self.sftp_prog_lbl, "无活动会话");
            return;
        };
        set_window_text(self.sftp_path_edit, &tab.sftp.current_path);

        for (i, entry) in tab.sftp.entries.iter().enumerate() {
            let icon_name = if entry.is_dir {
                format!("[DIR] {}", entry.name)
            } else if entry.is_symlink {
                format!("[LNK] {}", entry.name)
            } else {
                entry.name.clone()
            };
            let size_str = if entry.is_dir { String::new() } else { format_byte_size(entry.size) };
            let kind_str = if entry.is_dir {
                "目录"
            } else if entry.is_symlink {
                "链接"
            } else {
                "文件"
            };
            lv_insert_row(self.sftp_list, i as i32, &icon_name, &size_str, kind_str);
        }

        if let Some(prog) = tab.sftp.active_transfer.as_ref() {
            let dir_lbl = match prog.direction {
                TransferDirection::Upload => "上传",
                TransferDirection::Download => "下载",
            };
            let txt = format!(
                "{dir_lbl} {}  {}",
                prog.file_name,
                format_transfer_progress(
                    prog.percent,
                    prog.transferred,
                    prog.total,
                    prog.speed_bps,
                    prog.eta_secs,
                    true,
                )
            );
            set_window_text(self.sftp_prog_lbl, &txt);
            unsafe { SendMessageW(self.sftp_prog_bar, PBM_SETPOS, prog.percent as usize, 0) };
        } else {
            set_window_text(self.sftp_prog_lbl, &tab.sftp.status_line);
        }
    }

    fn sftp_connect_current(&mut self) {
        let Some(tab) = self.active_pane_mut() else {
            return;
        };
        if tab.protocol != Protocol::Ssh {
            self.toast_msg = "当前会话不是 SSH，无法连接 SFTP".to_string();
            self.update_status_bar();
            return;
        }
        if let Some(tr) = tab.transport.as_ref() {
            tab.sftp.busy = true;
            tab.sftp.status_line = "正在打开 SFTP 子系统...".to_string();
            tr.request_sftp();
            self.refresh_sftp_list_ui();
        }
    }

    fn sftp_navigate(&mut self, target_path: String) {
        let wake = self.wake_callback();
        let Some(tab) = self.active_pane_mut() else {
            return;
        };
        let Some(client) = tab.sftp.client.clone() else {
            self.toast_msg = "请先点击「连SFTP」".to_string();
            self.update_status_bar();
            return;
        };
        let tx = tab.sftp.async_tx.clone();
        tab.sftp.busy = true;
        tab.sftp.status_line = format!("正在加载 {target_path}...");
        self.rt.spawn(async move {
            match client.list_dir(&target_path).await {
                Ok((abs, entries)) => {
                    let _ = tx.send(SftpAsyncMsg::DirListed { path: abs, entries });
                }
                Err(e) => {
                    let _ = tx.send(SftpAsyncMsg::OpError(e.to_string()));
                }
            }
            wake();
        });
        self.refresh_sftp_list_ui();
    }

    fn sftp_locate_cwd(&mut self) {
        let cwd = self
            .active_pane_ref()
            .and_then(|t| t.engine.current_cwd().map(|s| s.to_string()));
        if let Some(p) = cwd {
            self.sftp_navigate(p);
        } else {
            self.toast_msg = "未能探测到 SSH 当前工作目录".to_string();
            self.update_status_bar();
        }
    }

    fn sftp_upload_paths(&mut self, files: Vec<PathBuf>) {
        if files.is_empty() {
            return;
        }
        let Some(tab) = self.active_pane_ref() else {
            return;
        };
        let Some(client) = tab.sftp.client.clone() else {
            self.toast_msg = "请先连接 SFTP 后再上传".to_string();
            self.update_status_bar();
            return;
        };
        let remote_dir = tab.sftp.current_path.clone();
        let mut candidates = Vec::new();
        let mut names = Vec::new();
        for p in files {
            if let Ok(meta) = std::fs::metadata(&p) {
                if meta.is_file() {
                    if let Some(name) = p.file_name().map(|n| n.to_string_lossy().into_owned()) {
                        names.push(name.clone());
                        candidates.push(TransferCandidate {
                            source_path: p.display().to_string(),
                            file_name: name,
                            is_dir: false,
                            size: meta.len(),
                            modified: None,
                        });
                    }
                }
            }
        }
        if candidates.is_empty() {
            return;
        }

        let existing = match self.rt.block_on(client.stat_existing_in_dir(&remote_dir, &names)) {
            Ok(map) => map,
            Err(e) => {
                self.toast_msg = format!("检查远端同名文件失败，已中止上传: {e}");
                self.update_status_bar();
                return;
            }
        };

        let hinst = self.hinst;
        let owner = self.hwnd;
        let sftp_anchor = self.sftp_host;
        let batch = resolve_transfer_batch(
            TransferDirection::Upload,
            &remote_dir,
            &candidates,
            &existing,
            |cand, ex, rem| {
                show_sftp_conflict_dialog(
                    hinst,
                    owner,
                    sftp_anchor,
                    TransferDirection::Upload,
                    &cand.file_name,
                    cand.size,
                    ex.size,
                    cand.is_dir != ex.is_dir,
                    rem,
                )
            },
        );
        if batch.cancelled || batch.tasks.is_empty() {
            return;
        }

        let wake = self.wake_callback();
        let cancel = Arc::new(AtomicBool::new(false));
        let Some(tab_mut) = self.active_pane_mut() else {
            return;
        };
        tab_mut.sftp.cancel_flag = Some(cancel.clone());
        let tx = tab_mut.sftp.async_tx.clone();
        let tasks = batch.tasks;

        self.rt.spawn(async move {
            for task in tasks {
                if cancel.load(Ordering::Acquire) {
                    break;
                }
                let (ptx, mut prx) = mpsc::unbounded_channel();
                let fwd_tx = tx.clone();
                let fwd_wake = wake.clone();
                let fwd = tokio::spawn(async move {
                    while let Some(u) = prx.recv().await {
                        let _ = fwd_tx.send(SftpAsyncMsg::Progress(u));
                        fwd_wake();
                    }
                });
                let _ = client
                    .upload_file(
                        Uuid::new_v4().to_string(),
                        std::path::Path::new(&task.local_path),
                        &task.remote_path,
                        task.allow_overwrite,
                        cancel.clone(),
                        ptx,
                        wake.clone(),
                    )
                    .await;
                let _ = fwd.await;
            }
            wake();
        });
    }

    fn sftp_download_selected(&mut self) {
        let sel_idx = unsafe {
            SendMessageW(self.sftp_list, LVM_GETNEXTITEM, usize::MAX, LVNI_SELECTED as isize)
        };
        if sel_idx < 0 {
            self.toast_msg = "请先在 SFTP 列表中选择一个文件".to_string();
            self.update_status_bar();
            return;
        }
        let Some(tab) = self.active_pane_ref() else {
            return;
        };
        let Some(entry) = tab.sftp.entries.get(sel_idx as usize).cloned() else {
            return;
        };
        if entry.is_dir {
            self.toast_msg = "当前支持单文件直接下载，请选择文件".to_string();
            self.update_status_bar();
            return;
        }
        let Some(client) = tab.sftp.client.clone() else {
            return;
        };
        let remote_path = join_remote_path(&tab.sftp.current_path, &entry.name);

        let Some(dest_dir) = rfd::FileDialog::new().pick_folder() else {
            return;
        };
        let local_target = dest_dir.join(&entry.name);
        let mut existing = HashMap::new();
        if let Ok(meta) = std::fs::metadata(&local_target) {
            existing.insert(
                entry.name.clone(),
                ExistingEntry {
                    is_dir: meta.is_dir(),
                    is_symlink: false,
                    size: meta.len(),
                    modified: None,
                },
            );
        }

        let candidates = vec![TransferCandidate {
            source_path: remote_path.clone(),
            file_name: entry.name.clone(),
            is_dir: false,
            size: entry.size,
            modified: entry.modified,
        }];
        let hinst = self.hinst;
        let owner = self.hwnd;
        let sftp_anchor = self.sftp_host;
        let batch = resolve_transfer_batch(
            TransferDirection::Download,
            &dest_dir.display().to_string(),
            &candidates,
            &existing,
            |cand, ex, rem| {
                show_sftp_conflict_dialog(
                    hinst,
                    owner,
                    sftp_anchor,
                    TransferDirection::Download,
                    &cand.file_name,
                    cand.size,
                    ex.size,
                    cand.is_dir != ex.is_dir,
                    rem,
                )
            },
        );
        if batch.cancelled || batch.tasks.is_empty() {
            return;
        }
        let allow_overwrite = batch.tasks[0].allow_overwrite;

        let wake = self.wake_callback();
        let cancel = Arc::new(AtomicBool::new(false));
        let Some(tab_mut) = self.active_pane_mut() else {
            return;
        };
        tab_mut.sftp.cancel_flag = Some(cancel.clone());
        let tx = tab_mut.sftp.async_tx.clone();

        self.rt.spawn(async move {
            let (ptx, mut prx) = mpsc::unbounded_channel();
            let fwd_tx = tx.clone();
            let fwd_wake = wake.clone();
            let fwd = tokio::spawn(async move {
                while let Some(u) = prx.recv().await {
                    let _ = fwd_tx.send(SftpAsyncMsg::Progress(u));
                    fwd_wake();
                }
            });
            let _ = client
                .download_file(
                    Uuid::new_v4().to_string(),
                    &remote_path,
                    &local_target,
                    allow_overwrite,
                    cancel,
                    ptx,
                    wake.clone(),
                )
                .await;
            let _ = fwd.await;
            wake();
        });
    }

    fn sftp_delete_selected(&mut self) {
        let sel_idx = unsafe {
            SendMessageW(self.sftp_list, LVM_GETNEXTITEM, usize::MAX, LVNI_SELECTED as isize)
        };
        if sel_idx < 0 {
            return;
        }
        let Some(tab) = self.active_pane_ref() else {
            return;
        };
        let Some(entry) = tab.sftp.entries.get(sel_idx as usize).cloned() else {
            return;
        };
        let Some(client) = tab.sftp.client.clone() else {
            return;
        };
        let remote_path = join_remote_path(&tab.sftp.current_path, &entry.name);
        let dir = tab.sftp.current_path.clone();
        let prompt = to_wide(&format!(
            "确定删除远端{} \"{}\" 吗？",
            if entry.is_dir { "目录" } else { "文件" },
            entry.name
        ));
        let title = to_wide("确认删除");
        let answer = unsafe { MessageBoxW(self.hwnd, prompt.as_ptr(), title.as_ptr(), MB_YESNO | MB_ICONWARNING) };
        if answer != IDYES {
            return;
        }
        let wake = self.wake_callback();
        let tx = tab.sftp.async_tx.clone();
        self.rt.spawn(async move {
            let res = if entry.is_dir {
                client.remove_dir(&remote_path).await
            } else {
                client.remove_file(&remote_path).await
            };
            match res {
                Ok(()) => {
                    if let Ok((abs, entries)) = client.list_dir(&dir).await {
                        let _ = tx.send(SftpAsyncMsg::DirListed { path: abs, entries });
                    }
                }
                Err(e) => {
                    let _ = tx.send(SftpAsyncMsg::OpError(e.to_string()));
                }
            }
            wake();
        });
    }

    // ==================== Command & Menu Handlers ====================

    fn handle_quick_connect(&mut self) {
        let raw = get_window_text(self.qc_target);
        let Some(parsed) = parse_quick_connect(&raw) else {
            self.toast_msg = "快速连接格式示例: root@10.0.0.1:22 或 COM5 或 local".to_string();
            self.update_status_bar();
            return;
        };
        let pwd = get_window_text(self.qc_pwd);
        let mut sess = match parsed.protocol {
            Protocol::LocalShell => SessionConfig::new_local("Local PowerShell"),
            Protocol::Serial => SessionConfig::new_serial(&parsed.host, &parsed.host, 115200),
            Protocol::Ssh => {
                let label = format!("{}@{}", parsed.username, parsed.host);
                SessionConfig::new_ssh(label, parsed.host, parsed.port, parsed.username)
            }
        };
        sess.term_type = self.settings.default_term_type.clone();
        self.open_session(&sess, if pwd.is_empty() { None } else { Some(pwd) });
    }

    fn handle_command(&mut self, id: u16, notify: u16) {
        if id == IDC_QC_TARGET && notify == EN_CHANGE as u16 {
            let cur = get_window_text(self.qc_target);
            if cur != self.last_qc_target {
                self.last_qc_target = cur;
                set_window_text(self.qc_pwd, "");
            }
            return;
        }
        if id == IDC_SESS_FILTER && notify == EN_CHANGE as u16 {
            self.refresh_session_tree();
            return;
        }
        if id == IDC_QCMD_GROUP && notify == CBN_SELCHANGE as u16 {
            let sel = unsafe { SendMessageW(self.qcmd_group_combo, CB_GETCURSEL, 0, 0) };
            if sel >= 0 {
                if let Some(grp) = self.qcmd_groups.get(sel as usize).cloned() {
                    self.active_qcmd_group = grp.clone();
                    if let Some(tab) = self.active_pane_mut() {
                        tab.quick_cmd_group = Some(grp.clone());
                        if let Some(sid) = tab.session_id.clone() {
                            let _ = self.storage.set_session_quick_cmd_group(&sid, Some(&grp));
                            if let Some(s) = self.sessions.iter_mut().find(|s| s.id == sid) {
                                s.quick_cmd_group = Some(grp);
                            }
                        }
                    }
                    self.relayout();
                }
            }
            return;
        }

        if id >= IDC_QCMD_BTN_BASE
            && (id as usize) < (IDC_QCMD_BTN_BASE as usize + MAX_VISIBLE_QCMD_BTNS)
        {
            let idx = (id - IDC_QCMD_BTN_BASE) as usize;
            if let Some(cid) = self.qcmd_visible_ids.get(idx).cloned() {
                self.execute_quick_command(&cid);
            }
            return;
        }

        match id {
            IDM_NEW_SSH | IDC_SESS_NEW => {
                let mut draft = SessionConfig::new_ssh("新建 SSH", "", 22, "root");
                draft.term_type = self.settings.default_term_type.clone();
                if let Some(saved) = show_session_editor_dialog(self.hinst, self.hwnd, &draft, true) {
                    if let Err(e) = self.storage.upsert_session(&saved) {
                        self.toast_msg = format!("保存会话失败: {e}");
                    } else {
                        self.sessions = self.storage.list_sessions().unwrap_or_default();
                        self.refresh_session_tree();
                        self.toast_msg = format!("已保存会话「{}」", saved.name);
                    }
                    self.update_status_bar();
                }
            }
            IDM_NEW_SERIAL => {
                let mut draft = SessionConfig::new_serial("新建串口", "COM1", 115200);
                draft.term_type = self.settings.default_term_type.clone();
                if let Some(saved) = show_session_editor_dialog(self.hinst, self.hwnd, &draft, true) {
                    if let Err(e) = self.storage.upsert_session(&saved) {
                        self.toast_msg = format!("保存串口会话失败: {e}");
                    } else {
                        self.sessions = self.storage.list_sessions().unwrap_or_default();
                        self.refresh_session_tree();
                    }
                    self.update_status_bar();
                }
            }
            IDM_NEW_LOCAL | IDC_QC_LOCAL => {
                let s = SessionConfig::new_local("Local PowerShell");
                self.open_session(&s, None);
            }
            IDC_QC_CONNECT => self.handle_quick_connect(),
            IDM_IMPORT_CRT_SESSIONS => {
                if let Some(dir) = rfd::FileDialog::new().pick_folder() {
                    match import_securecrt_sessions_dir(&dir) {
                        Ok(list) => {
                            let mut ok_n = 0usize;
                            for s in list {
                                if self.storage.upsert_session(&s).is_ok() {
                                    ok_n += 1;
                                }
                            }
                            self.sessions = self.storage.list_sessions().unwrap_or_default();
                            self.refresh_session_tree();
                            self.toast_msg = format!("已导入 {ok_n} 个 SecureCRT 会话");
                            self.update_status_bar();
                        }
                        Err(e) => {
                            self.toast_msg = format!("导入 SecureCRT 会话失败: {e}");
                            self.update_status_bar();
                        }
                    }
                }
            }
            IDM_IMPORT_CRT_BUTTONS => {
                if let Some(file) = rfd::FileDialog::new().add_filter("INI", &["ini"]).pick_file() {
                    if let Ok(text) = std::fs::read_to_string(&file) {
                        let cmds = parse_securecrt_buttonbar_ini(&text);
                        let mut ok_n = 0usize;
                        for c in cmds {
                            if self.storage.upsert_quick_command(&c).is_ok() {
                                ok_n += 1;
                            }
                        }
                        self.quick_commands = self.storage.list_quick_commands().unwrap_or_default();
                        self.refresh_quick_cmd_groups();
                        self.relayout();
                        self.toast_msg = format!("已导入 {ok_n} 个 SecureCRT 快捷按钮");
                        self.update_status_bar();
                    }
                }
            }
            IDM_IMPORT_WINDTERM => {
                if let Some(file) = rfd::FileDialog::new()
                    .add_filter("WindTerm Sessions", &["sessions", "json"])
                    .pick_file()
                {
                    if let Ok(text) = std::fs::read_to_string(&file) {
                        match parse_windterm_sessions_json(&text) {
                            Ok(list) => {
                                let mut ok_n = 0usize;
                                for s in list {
                                    if self.storage.upsert_session(&s).is_ok() {
                                        ok_n += 1;
                                    }
                                }
                                self.sessions = self.storage.list_sessions().unwrap_or_default();
                                self.refresh_session_tree();
                                self.toast_msg = format!("已导入 {ok_n} 个 WindTerm 会话");
                                self.update_status_bar();
                            }
                            Err(e) => {
                                self.toast_msg = format!("导入 WindTerm 会话失败: {e}");
                                self.update_status_bar();
                            }
                        }
                    }
                }
            }
            IDM_EXIT => unsafe {
                PostMessageW(self.hwnd, WM_CLOSE, 0, 0);
            },
            IDM_TOGGLE_LEFT => {
                self.show_left = !self.show_left;
                self.settings.show_session_sidebar = self.show_left;
                let _ = self.storage.save_settings(&self.settings);
                self.sync_menu_checks();
                self.relayout();
            }
            IDM_TOGGLE_RIGHT => {
                self.show_right = !self.show_right;
                self.settings.show_sftp_sidebar = self.show_right;
                let _ = self.storage.save_settings(&self.settings);
                self.sync_menu_checks();
                self.relayout();
            }
            IDM_SWAP_SIDES | IDC_SESS_SWAP | IDC_SFTP_SWAP => self.swap_sidebars(),
            IDM_TOGGLE_QUICK_BAR => {
                self.settings.show_quick_cmd_bar = !self.settings.show_quick_cmd_bar;
                let _ = self.storage.save_settings(&self.settings);
                self.sync_menu_checks();
                self.relayout();
            }
            IDM_CONNECT_SFTP | IDC_SFTP_CONNECT => self.sftp_connect_current(),
            IDM_LOCATE_SFTP_CWD | IDC_SFTP_LOCATE => self.sftp_locate_cwd(),
            IDC_SFTP_HOME => self.sftp_navigate("~".to_string()),
            IDC_SFTP_UP => {
                let parent = self
                    .active_pane_ref()
                    .map(|t| {
                        let cur = t.sftp.current_path.trim_end_matches('/');
                        match cur.rsplit_once('/') {
                            Some(("", _)) | None => "/".to_string(),
                            Some((p, _)) => p.to_string(),
                        }
                    })
                    .unwrap_or_else(|| "/".to_string());
                self.sftp_navigate(parent);
            }
            IDC_SFTP_REFRESH => {
                let cur = self
                    .active_pane_ref()
                    .map(|t| t.sftp.current_path.clone())
                    .unwrap_or_else(|| "~".to_string());
                self.sftp_navigate(cur);
            }
            IDC_SFTP_GO => {
                let p = get_window_text(self.sftp_path_edit).trim().to_string();
                if !p.is_empty() {
                    self.sftp_navigate(p);
                }
            }
            IDC_SFTP_UPLOAD => {
                if let Some(files) = rfd::FileDialog::new().pick_files() {
                    self.sftp_upload_paths(files);
                }
            }
            IDC_SFTP_DOWNLOAD => self.sftp_download_selected(),
            IDC_SFTP_MKDIR => {
                if let Some(tab) = self.active_pane_ref() {
                    if let Some(client) = tab.sftp.client.clone() {
                        let dir = tab.sftp.current_path.clone();
                        let name = format!("new_folder_{}", &Uuid::new_v4().simple().to_string()[..4]);
                        let target = join_remote_path(&dir, &name);
                        let tx = tab.sftp.async_tx.clone();
                        let wake = self.wake_callback();
                        self.rt.spawn(async move {
                            match client.mkdir(&target).await {
                                Ok(()) => {
                                    if let Ok((abs, entries)) = client.list_dir(&dir).await {
                                        let _ = tx.send(SftpAsyncMsg::DirListed { path: abs, entries });
                                    }
                                }
                                Err(e) => {
                                    let _ = tx.send(SftpAsyncMsg::OpError(e.to_string()));
                                }
                            }
                            wake();
                        });
                    }
                }
            }
            IDC_SFTP_CANCEL => {
                if let Some(tab) = self.active_pane_mut() {
                    if let Some(flag) = tab.sftp.cancel_flag.as_ref() {
                        flag.store(true, Ordering::Release);
                    }
                }
            }
            IDC_QCMD_ADD => {
                if let Some(qc) = show_quick_cmd_dialog(self.hinst, self.hwnd, &self.active_qcmd_group) {
                    if self.storage.upsert_quick_command(&qc).is_ok() {
                        self.quick_commands = self.storage.list_quick_commands().unwrap_or_default();
                        self.active_qcmd_group = qc.group;
                        self.refresh_quick_cmd_groups();
                        self.relayout();
                    }
                }
            }
            IDC_QCMD_OVERFLOW => {
                let mut pt = POINT { x: 0, y: 0 };
                unsafe {
                    GetCursorPos(&mut pt);
                    let pop = CreatePopupMenu();
                    for (i, cid) in self.qcmd_overflow_ids.iter().enumerate() {
                        if let Some(qc) = self.quick_commands.iter().find(|c| &c.id == cid) {
                            append_menu_item(pop, (5000 + i) as u16, &qc.label);
                        }
                    }
                    let chosen = TrackPopupMenu(
                        pop,
                        TPM_LEFTALIGN | TPM_TOPALIGN | TPM_RETURNCMD | TPM_RIGHTBUTTON,
                        pt.x,
                        pt.y,
                        0,
                        self.hwnd,
                        ptr::null(),
                    );
                    DestroyMenu(pop);
                    if chosen >= 5000 {
                        if let Some(cid) = self.qcmd_overflow_ids.get((chosen - 5000) as usize).cloned() {
                            self.execute_quick_command(&cid);
                        }
                    }
                }
            }
            IDM_SETTINGS => {
                if let Some(new_set) = show_settings_dialog(self.hinst, self.hwnd, &self.settings) {
                    self.settings = new_set;
                    let _ = self.storage.save_settings(&self.settings);
                    self.dark_mode = !matches!(self.settings.theme, AppTheme::Light);
                    apply_dark_titlebar(self.hwnd, self.dark_mode);
                    let (bg_col, panel_col) = Self::palette_colors(self.dark_mode);
                    unsafe {
                        DeleteObject(self.bg_brush);
                        DeleteObject(self.panel_brush);
                        self.bg_brush = CreateSolidBrush(bg_col);
                        self.panel_brush = CreateSolidBrush(panel_col);
                    }
                    let resized = if let Some(cs) = canvas_state_mut(self.canvas) {
                        cs.font_pt = self.settings.font_size.round() as i32;
                        cs.rebuild_fonts(self.canvas);
                        let (c, r) = cs.measure_grid(self.canvas);
                        Some((c, r, cs.cell_w.max(1) as u16, cs.cell_h.max(1) as u16))
                    } else {
                        None
                    };
                    if let Some((cols, rows, cw, ch)) = resized {
                        if let Some(pane) = self.active_pane_mut() {
                            pane.engine.set_cell_metrics(cw, ch);
                            pane.resize_pty_if_changed(cols, rows);
                        }
                    }
                    self.sync_tab_strip();
                    self.relayout();
                    self.sync_canvas_snapshot();
                    self.toast_msg = "系统选项已保存并生效".to_string();
                    self.update_status_bar();
                }
            }
            IDM_ABOUT => {
                let msg = to_wide(
                    "FOSTerm (Pure Rust + Win32 Native + GDI ClearType)\n\n\
                     • 零 GPU / 零 OpenGL 依赖，专为无显卡 Windows VM 与高效运维打造\n\
                     • 完整支持 SSH2 / SFTP / 串口 / 本地 ConPTY / Herdr & TUI 现代终端协议\n\
                     • 独立纯 Rust 架构，零历史依赖",
                );
                let ttl = to_wide("关于 FOSTerm");
                unsafe {
                    MessageBoxW(self.hwnd, msg.as_ptr(), ttl.as_ptr(), MB_OK | MB_ICONINFORMATION);
                }
            }
            _ => {}
        }
    }

    fn handle_notify(&mut self, lparam: LPARAM) {
        if lparam == 0 {
            return;
        }
        let nm = unsafe { &*(lparam as *const NMHDR) };
        let id = nm.idFrom as u16;

        if id == IDC_SESS_TREE {
            if nm.code == NM_DBLCLK {
                if let Some(sid) = self.selected_session_id() {
                    if let Some(sess) = self.sessions.iter().find(|s| s.id == sid).cloned() {
                        self.open_session(&sess, None);
                    }
                }
            } else if nm.code == NM_RCLICK {
                let mut pt = POINT { x: 0, y: 0 };
                unsafe {
                    GetCursorPos(&mut pt);
                    let mut client_pt = pt;
                    ScreenToClient(self.sess_tree, &mut client_pt);
                    let mut ht: TVHITTESTINFO = std::mem::zeroed();
                    ht.pt = client_pt;
                    let h_item = SendMessageW(self.sess_tree, TVM_HITTEST, 0, &mut ht as *mut _ as isize);
                    if h_item != 0 {
                        SendMessageW(self.sess_tree, TVM_SELECTITEM, TVGN_CARET as usize, h_item);
                    }
                }
                if let Some(sid) = self.selected_session_id() {
                    unsafe {
                        let pop = CreatePopupMenu();
                        append_menu_item(pop, IDM_CTX_SESS_CONNECT, "连接会话");
                        append_menu_item(pop, IDM_CTX_SESS_EDIT, "编辑会话...");
                        AppendMenuW(pop, MF_SEPARATOR, 0, ptr::null());
                        append_menu_item(pop, IDM_CTX_SESS_DELETE, "删除会话");
                        let cmd = TrackPopupMenu(
                            pop,
                            TPM_LEFTALIGN | TPM_TOPALIGN | TPM_RETURNCMD | TPM_RIGHTBUTTON,
                            pt.x,
                            pt.y,
                            0,
                            self.hwnd,
                            ptr::null(),
                        ) as u16;
                        DestroyMenu(pop);
                        match cmd {
                            IDM_CTX_SESS_CONNECT => {
                                if let Some(s) = self.sessions.iter().find(|s| s.id == sid).cloned() {
                                    self.open_session(&s, None);
                                }
                            }
                            IDM_CTX_SESS_EDIT => {
                                if let Some(s) = self.sessions.iter().find(|s| s.id == sid).cloned() {
                                    if let Some(updated) = show_session_editor_dialog(self.hinst, self.hwnd, &s, false) {
                                        if self.storage.upsert_session(&updated).is_ok() {
                                            self.sessions = self.storage.list_sessions().unwrap_or_default();
                                            self.refresh_session_tree();
                                        }
                                    }
                                }
                            }
                            IDM_CTX_SESS_DELETE => {
                                let _ = self.storage.delete_session(&sid);
                                self.sessions = self.storage.list_sessions().unwrap_or_default();
                                self.refresh_session_tree();
                            }
                            _ => {}
                        }
                    }
                }
            }
        } else if id == IDC_SFTP_LIST {
            if nm.code == NM_DBLCLK {
                let sel_idx = unsafe {
                    SendMessageW(self.sftp_list, LVM_GETNEXTITEM, usize::MAX, LVNI_SELECTED as isize)
                };
                if sel_idx >= 0 {
                    if let Some(entry) = self
                        .active_pane_ref()
                        .and_then(|t| t.sftp.entries.get(sel_idx as usize).cloned())
                    {
                        if entry.is_dir {
                            let cur = self
                                .active_pane_ref()
                                .map(|t| t.sftp.current_path.clone())
                                .unwrap_or_else(|| "/".to_string());
                            let next = join_remote_path(&cur, &entry.name);
                            self.sftp_navigate(next);
                        } else {
                            self.sftp_download_selected();
                        }
                    }
                }
            } else if nm.code == NM_RCLICK {
                let mut pt = POINT { x: 0, y: 0 };
                unsafe {
                    GetCursorPos(&mut pt);
                    let pop = CreatePopupMenu();
                    append_menu_item(pop, IDM_CTX_SFTP_DOWNLOAD, "下载到本地...");
                    append_menu_item(pop, IDM_CTX_SFTP_DELETE, "删除远端项...");
                    let cmd = TrackPopupMenu(
                        pop,
                        TPM_LEFTALIGN | TPM_TOPALIGN | TPM_RETURNCMD | TPM_RIGHTBUTTON,
                        pt.x,
                        pt.y,
                        0,
                        self.hwnd,
                        ptr::null(),
                    ) as u16;
                    DestroyMenu(pop);
                    match cmd {
                        IDM_CTX_SFTP_DOWNLOAD => self.sftp_download_selected(),
                        IDM_CTX_SFTP_DELETE => self.sftp_delete_selected(),
                        _ => {}
                    }
                }
            }
        }
    }

    fn handle_drop_files(&mut self, hdrop: HDROP) {
        let mut paths = Vec::new();
        unsafe {
            let count = DragQueryFileW(hdrop, u32::MAX, ptr::null_mut(), 0);
            for i in 0..count {
                let len = DragQueryFileW(hdrop, i, ptr::null_mut(), 0) as usize;
                if len > 0 {
                    let mut buf = vec![0u16; len + 1];
                    DragQueryFileW(hdrop, i, buf.as_mut_ptr(), buf.len() as u32);
                    paths.push(PathBuf::from(String::from_utf16_lossy(&buf[..len])));
                }
            }
            DragFinish(hdrop);
        }
        if !paths.is_empty() {
            self.sftp_upload_paths(paths);
        }
    }

    fn paint_chrome(&self) {
        unsafe {
            let mut ps: PAINTSTRUCT = std::mem::zeroed();
            let hdc = BeginPaint(self.hwnd, &mut ps);
            let mut rc = zero_rect();
            GetClientRect(self.hwnd, &mut rc);
            FillRect(hdc, &rc, self.bg_brush);

            let (hdr_bg, hdr_fg, split_col) = if self.dark_mode {
                (rgb(45, 48, 55), rgb(224, 228, 236), rgb(64, 68, 76))
            } else {
                (rgb(220, 225, 233), rgb(30, 34, 40), rgb(188, 194, 204))
            };

            let hdr_br = CreateSolidBrush(hdr_bg);
            let split_br = CreateSolidBrush(split_col);
            let border_pen = CreatePen(PS_SOLID as i32, 1, split_col);
            let old_pen = SelectObject(hdc, border_pen);
            let old_font = SelectObject(hdc, self.ui_font_bold);
            SetBkMode(hdc, TRANSPARENT as i32);
            SetTextColor(hdc, hdr_fg);

            if self.show_left {
                FillRect(hdc, &self.left_splitter_rc, split_br);
            }
            if self.show_right {
                FillRect(hdc, &self.right_splitter_rc, split_br);
            }

            let draw_header = |r: RECT, title: &str| {
                if r.right <= r.left {
                    return;
                }
                FillRect(hdc, &r, hdr_br);
                MoveToEx(hdc, r.left, r.bottom - 1, ptr::null_mut());
                LineTo(hdc, r.right, r.bottom - 1);
                let mut tr = RECT {
                    left: r.left + 8,
                    top: r.top,
                    right: r.right - 6,
                    bottom: r.bottom,
                };
                let w = to_wide(title);
                DrawTextW(
                    hdc,
                    w.as_ptr(),
                    (w.len() - 1) as i32,
                    &mut tr,
                    DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX,
                );
            };

            draw_header(self.session_header_rc, "会话管理  (拖动标题互换左右)");
            draw_header(self.sftp_header_rc, "SFTP 文件管理  (拖动标题互换左右)");

            SelectObject(hdc, old_font);
            SelectObject(hdc, old_pen);
            DeleteObject(border_pen);
            DeleteObject(hdr_br);
            DeleteObject(split_br);
            EndPaint(self.hwnd, &ps);
        }
    }
}

impl Drop for MainApp {
    fn drop(&mut self) {
        self.cancel_right_click_paste_timer();
        if self.sync_timer_active {
            unsafe { KillTimer(self.hwnd, TIMER_ID_SYNC_FLUSH) };
        }
        for mut pane in self.panes.drain(..) {
            pane.shutdown();
        }
        unsafe {
            if !self.ui_font.is_null() {
                DeleteObject(self.ui_font);
            }
            if !self.ui_font_bold.is_null() {
                DeleteObject(self.ui_font_bold);
            }
            if !self.bg_brush.is_null() {
                DeleteObject(self.bg_brush);
            }
            if !self.panel_brush.is_null() {
                DeleteObject(self.panel_brush);
            }
        }
    }
}

// ==================== Win32 Registration & Window Procedures ====================

pub fn register_main_classes(hinst: HINSTANCE) {
    let main_cls = to_wide(MAIN_CLASS);
    let host_cls = to_wide(PANEL_HOST_CLASS);
    unsafe {
        let wc_main = WNDCLASSW {
            style: CS_HREDRAW | CS_VREDRAW,
            lpfnWndProc: Some(main_wnd_proc),
            cbClsExtra: 0,
            cbWndExtra: 0,
            hInstance: hinst,
            hIcon: ptr::null_mut(),
            hCursor: LoadCursorW(ptr::null_mut(), IDC_ARROW),
            hbrBackground: ptr::null_mut(),
            lpszMenuName: ptr::null(),
            lpszClassName: main_cls.as_ptr(),
        };
        RegisterClassW(&wc_main);

        let wc_host = WNDCLASSW {
            style: CS_HREDRAW | CS_VREDRAW,
            lpfnWndProc: Some(panel_host_wnd_proc),
            cbClsExtra: 0,
            cbWndExtra: 0,
            hInstance: hinst,
            hIcon: ptr::null_mut(),
            hCursor: LoadCursorW(ptr::null_mut(), IDC_ARROW),
            hbrBackground: ptr::null_mut(),
            lpszMenuName: ptr::null(),
            lpszClassName: host_cls.as_ptr(),
        };
        RegisterClassW(&wc_host);
    }
}

pub fn create_main_window(hinst: HINSTANCE) -> HWND {
    let cls = to_wide(MAIN_CLASS);
    let title = to_wide("FOSTerm");
    unsafe {
        CreateWindowExW(
            0,
            cls.as_ptr(),
            title.as_ptr(),
            WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN | WS_VISIBLE,
            CW_USEDEFAULT,
            CW_USEDEFAULT,
            1320,
            820,
            ptr::null_mut(),
            ptr::null_mut(),
            hinst,
            hinst as *const _,
        )
    }
}

fn create_panel_host(hinst: HINSTANCE, parent: HWND) -> HWND {
    let cls = to_wide(PANEL_HOST_CLASS);
    unsafe {
        CreateWindowExW(
            0,
            cls.as_ptr(),
            ptr::null(),
            WS_CHILD | WS_VISIBLE | WS_CLIPCHILDREN,
            0,
            0,
            200,
            400,
            parent,
            ptr::null_mut(),
            hinst,
            ptr::null(),
        )
    }
}

unsafe extern "system" fn panel_host_wnd_proc(
    hwnd: HWND,
    msg: u32,
    wparam: WPARAM,
    lparam: LPARAM,
) -> LRESULT {
    match msg {
        WM_COMMAND | WM_NOTIFY | WM_DROPFILES | WM_CTLCOLORSTATIC => {
            let parent = GetParent(hwnd);
            if !parent.is_null() {
                return SendMessageW(parent, msg, wparam, lparam);
            }
            DefWindowProcW(hwnd, msg, wparam, lparam)
        }
        WM_PAINT => {
            let mut ps: PAINTSTRUCT = std::mem::zeroed();
            let hdc = BeginPaint(hwnd, &mut ps);
            let mut rc = zero_rect();
            GetClientRect(hwnd, &mut rc);
            let parent = GetParent(hwnd);
            let app_ptr = GetWindowLongPtrW(parent, GWLP_USERDATA) as *mut MainApp;
            if !app_ptr.is_null() {
                FillRect(hdc, &rc, (*app_ptr).panel_brush);
            }
            EndPaint(hwnd, &ps);
            0
        }
        _ => DefWindowProcW(hwnd, msg, wparam, lparam),
    }
}

unsafe extern "system" fn main_wnd_proc(
    hwnd: HWND,
    msg: u32,
    wparam: WPARAM,
    lparam: LPARAM,
) -> LRESULT {
    if msg == WM_CREATE {
        let cs = &*(lparam as *const windows_sys::Win32::UI::WindowsAndMessaging::CREATESTRUCTW);
        let hinst = cs.hInstance;
        let mut app = Box::new(MainApp::new(hinst, hwnd));
        app.build_controls();
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, Box::into_raw(app) as isize);
        return 0;
    }

    let app_ptr = GetWindowLongPtrW(hwnd, GWLP_USERDATA) as *mut MainApp;
    if app_ptr.is_null() {
        return DefWindowProcW(hwnd, msg, wparam, lparam);
    }
    let app = &mut *app_ptr;

    match msg {
        WM_SIZE => {
            app.relayout();
            0
        }
        WM_PAINT => {
            app.paint_chrome();
            0
        }
        WM_CTLCOLORSTATIC => {
            let hdc = wparam as HDC;
            let (bg, fg) = if app.dark_mode {
                (rgb(30, 32, 36), rgb(224, 228, 236))
            } else {
                (rgb(240, 242, 245), rgb(24, 28, 34))
            };
            SetTextColor(hdc, fg);
            SetBkColor(hdc, bg);
            app.bg_brush as isize
        }
        WM_SETCURSOR => {
            let mut pt = POINT { x: 0, y: 0 };
            GetCursorPos(&mut pt);
            ScreenToClient(hwnd, &mut pt);
            if pt_in_rect(&app.left_splitter_rc, pt.x, pt.y)
                || pt_in_rect(&app.right_splitter_rc, pt.x, pt.y)
            {
                SetCursor(LoadCursorW(ptr::null_mut(), IDC_SIZEWE));
                return 1;
            }
            DefWindowProcW(hwnd, msg, wparam, lparam)
        }
        WM_LBUTTONDOWN => {
            let x = (lparam as i32 & 0xFFFF) as i16 as i32;
            let y = ((lparam as i32 >> 16) & 0xFFFF) as i16 as i32;
            if app.show_left && pt_in_rect(&app.left_splitter_rc, x, y) {
                app.drag_mode = DragMode::ResizeLeft;
                SetCapture(hwnd);
                return 0;
            }
            if app.show_right && pt_in_rect(&app.right_splitter_rc, x, y) {
                app.drag_mode = DragMode::ResizeRight;
                SetCapture(hwnd);
                return 0;
            }
            if pt_in_rect(&app.session_header_rc, x, y) {
                app.drag_mode = DragMode::SwapHeader(SidePanelKind::Sessions);
                SetCapture(hwnd);
                return 0;
            }
            if pt_in_rect(&app.sftp_header_rc, x, y) {
                app.drag_mode = DragMode::SwapHeader(SidePanelKind::Sftp);
                SetCapture(hwnd);
                return 0;
            }
            0
        }
        WM_MOUSEMOVE => {
            let x = (lparam as i32 & 0xFFFF) as i16 as i32;
            let dpi = window_dpi(hwnd);
            let mut rc = zero_rect();
            GetClientRect(hwnd, &mut rc);
            let w = (rc.right - rc.left).max(400);

            match app.drag_mode {
                DragMode::ResizeLeft => {
                    let px96 = ((x as i64 * 96) / dpi.max(96) as i64) as i32;
                    app.left_w = px96.clamp(150, 520);
                    app.relayout();
                }
                DragMode::ResizeRight => {
                    let right_px = (w - x).max(160);
                    let px96 = ((right_px as i64 * 96) / dpi.max(96) as i64) as i32;
                    app.right_w = px96.clamp(180, 600);
                    app.relayout();
                }
                DragMode::SwapHeader(_) | DragMode::None => {}
            }
            0
        }
        WM_LBUTTONUP => {
            let x = (lparam as i32 & 0xFFFF) as i16 as i32;
            let mut rc = zero_rect();
            GetClientRect(hwnd, &mut rc);
            let mid = (rc.right - rc.left) / 2;

            let mode = app.drag_mode;
            app.drag_mode = DragMode::None;
            if !matches!(mode, DragMode::None) {
                ReleaseCapture();
            }
            if let DragMode::SwapHeader(kind) = mode {
                let currently_left = app.left_panel == kind;
                if (currently_left && x > mid) || (!currently_left && x < mid) {
                    app.swap_sidebars();
                }
            }
            0
        }
        WM_COMMAND => {
            let id = (wparam & 0xFFFF) as u16;
            let notify = ((wparam >> 16) & 0xFFFF) as u16;
            app.handle_command(id, notify);
            0
        }
        WM_NOTIFY => {
            app.handle_notify(lparam);
            0
        }
        WM_DROPFILES => {
            app.handle_drop_files(wparam as HDROP);
            0
        }
        WM_APP_NET_WAKE => {
            app.poll_all_events();
            0
        }
        WM_TIMER => {
            app.handle_timer(wparam);
            0
        }
        WM_CANVAS_EVENT => {
            if lparam != 0 {
                let ev = &*(lparam as *const CanvasEvent);
                app.handle_canvas_event(ev);
            }
            0
        }
        WM_TAB_ACTIVATE => {
            app.activate_tab(wparam);
            0
        }
        WM_TAB_CLOSE => {
            app.close_tab(wparam);
            0
        }
        WM_TAB_NEW => {
            let s = SessionConfig::new_local("Local PowerShell");
            app.open_session(&s, None);
            0
        }
        WM_TAB_REORDER => {
            app.reorder_tab(wparam, lparam as usize);
            0
        }
        WM_DPICHANGED => {
            let new_dpi = (wparam & 0xFFFF) as u32;
            if new_dpi >= 72 {
                DeleteObject(app.ui_font);
                DeleteObject(app.ui_font_bold);
                app.ui_font = create_ui_font(new_dpi, 9, false);
                app.ui_font_bold = create_ui_font(new_dpi, 9, true);
                if let Some(cs) = canvas_state_mut(app.canvas) {
                    cs.rebuild_fonts(app.canvas);
                }
                if let Some(ts) = tab_strip_state_mut(app.tab_strip) {
                    ts.rebuild_font(app.tab_strip);
                }
            }
            if lparam != 0 {
                let r = &*(lparam as *const RECT);
                MoveWindow(hwnd, r.left, r.top, r.right - r.left, r.bottom - r.top, 1);
            }
            app.relayout();
            app.sync_canvas_snapshot();
            0
        }
        WM_CLOSE => {
            DestroyWindow(hwnd);
            0
        }
        WM_DESTROY => {
            let _ = GetLastError();
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
            drop(Box::from_raw(app_ptr));
            PostQuitMessage(0);
            0
        }
        _ => DefWindowProcW(hwnd, msg, wparam, lparam),
    }
}

// ==================== Small Win32 Control Helpers ====================

fn zero_rect() -> RECT {
    RECT { left: 0, top: 0, right: 0, bottom: 0 }
}

fn pt_in_rect(r: &RECT, x: i32, y: i32) -> bool {
    x >= r.left && x <= r.right && y >= r.top && y <= r.bottom
}

fn mk_child(
    hinst: HINSTANCE,
    parent: HWND,
    font: HFONT,
    class: &str,
    text: &str,
    style: u32,
    id: u16,
) -> HWND {
    let cls = to_wide(class);
    let txt = to_wide(text);
    unsafe {
        let hwnd = CreateWindowExW(
            0,
            cls.as_ptr(),
            txt.as_ptr(),
            WS_CHILD | WS_VISIBLE | style,
            0,
            0,
            80,
            22,
            parent,
            id as usize as _,
            hinst,
            ptr::null(),
        );
        SendMessageW(hwnd, WM_SETFONT, font as usize, 1);
        hwnd
    }
}

unsafe fn append_menu_item(
    menu: windows_sys::Win32::UI::WindowsAndMessaging::HMENU,
    id: u16,
    text: &str,
) {
    let w = to_wide(text);
    AppendMenuW(menu, MF_STRING, id as usize, w.as_ptr());
}

unsafe fn append_submenu(
    parent: windows_sys::Win32::UI::WindowsAndMessaging::HMENU,
    sub: windows_sys::Win32::UI::WindowsAndMessaging::HMENU,
    text: &str,
) {
    let w = to_wide(text);
    AppendMenuW(parent, MF_POPUP, sub as usize, w.as_ptr());
}

fn tv_insert_item(tree: HWND, parent: isize, text: &str) -> isize {
    let mut wide = to_wide(text);
    unsafe {
        let mut tvi: TVINSERTSTRUCTW = std::mem::zeroed();
        tvi.hParent = parent;
        tvi.hInsertAfter = TVI_LAST;
        tvi.Anonymous.item = TVITEMW {
            mask: TVIF_TEXT,
            pszText: wide.as_mut_ptr(),
            ..std::mem::zeroed()
        };
        SendMessageW(tree, TVM_INSERTITEMW, 0, &mut tvi as *mut _ as isize)
    }
}

unsafe fn add_lv_column(lv: HWND, idx: i32, text: &str, width: i32) {
    let mut wide = to_wide(text);
    let mut col: LVCOLUMNW = std::mem::zeroed();
    col.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_SUBITEM;
    col.cx = width;
    col.iSubItem = idx;
    col.pszText = wide.as_mut_ptr();
    SendMessageW(lv, LVM_INSERTCOLUMNW, idx as usize, &mut col as *mut _ as isize);
}

fn lv_insert_row(lv: HWND, row: i32, col0: &str, col1: &str, col2: &str) {
    let mut w0 = to_wide(col0);
    let mut w1 = to_wide(col1);
    let mut w2 = to_wide(col2);
    unsafe {
        let mut item: LVITEMW = std::mem::zeroed();
        item.mask = LVIF_TEXT;
        item.iItem = row;
        item.iSubItem = 0;
        item.pszText = w0.as_mut_ptr();
        let inserted = SendMessageW(lv, LVM_INSERTITEMW, 0, &mut item as *mut _ as isize) as i32;

        let mut sub1: LVITEMW = std::mem::zeroed();
        sub1.iSubItem = 1;
        sub1.pszText = w1.as_mut_ptr();
        SendMessageW(lv, LVM_SETITEMTEXTW, inserted as usize, &mut sub1 as *mut _ as isize);

        let mut sub2: LVITEMW = std::mem::zeroed();
        sub2.iSubItem = 2;
        sub2.pszText = w2.as_mut_ptr();
        SendMessageW(lv, LVM_SETITEMTEXTW, inserted as usize, &mut sub2 as *mut _ as isize);
    }
}
