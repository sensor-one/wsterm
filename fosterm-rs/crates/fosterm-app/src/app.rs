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

use crate::autocomplete::{AutoCompletePopup, WM_AUTOCOMPLETE_ACCEPT};
use crate::broadcast::{build_broadcast_steps, select_broadcast_targets, BroadcastScope};
use crate::dialogs::{
    show_auth_prompt_dialog, show_host_key_dialog, show_import_preview_dialog,
    show_known_hosts_dialog, show_multiline_paste_dialog, show_quick_cmd_dialog,
    show_quick_cmd_manager_dialog, show_session_editor_dialog, show_settings_dialog,
    show_sftp_conflict_dialog, show_storage_error_dialog, show_text_input_dialog,
    show_transfer_queue_dialog, StorageFailureAction, TransferQueueAction,
};
use crate::ext_launch::{launch_rdp_session, launch_web_session};
use crate::i18n::{tr, UiChromeLabels};
use crate::logger::SessionLogger;
use crate::pane::{
    ConnectionEpoch, PaneId, PaneSelection, PendingPasteTimer, SftpAsyncMsg, TabSftpState,
    TerminalPane,
};
use crate::shells::{build_local_shell_session, discover_available_shells, DiscoveredShell};
use crate::split_layout::{SplitOrientation, TabWorkspace};
use crate::tab_strip::{
    create_tab_strip, tab_strip_state_mut, TabItemInfo, TabStatus, TabStripState, WM_TAB_ACTIVATE,
    WM_TAB_CLOSE, WM_TAB_CONTEXT_MENU, WM_TAB_NEW, WM_TAB_REORDER,
};
use crate::term_canvas::{
    canvas_state_mut, create_canvas_window, invalidate_canvas, CanvasEvent, CanvasState,
    WM_CANVAS_EVENT,
};
use crate::transfer_queue::QueueItem;
use crate::win_util::{
    apply_dark_titlebar, clipboard_get_text, clipboard_set_text, create_ui_font, get_window_text,
    rgb, scale_px, set_window_text, to_wide, window_dpi,
};
use fosterm_core::sftp_policy::{
    format_byte_size, join_remote_path, resolve_transfer_batch, ExistingEntry, TransferCandidate,
    TransferDirection,
};
use fosterm_core::{
    normalize_term_type, parse_quick_command_steps, parse_quick_connect_checked, AppSettings,
    AppTheme, EscapeMode, LocalShellKind, Protocol, QuickCommand, SessionConfig,
};
use fosterm_import::legacy::{preview_legacy_server_db, resolve_import_duplicates};
use fosterm_import::{
    import_securecrt_sessions_dir, parse_securecrt_buttonbar_ini, parse_windterm_sessions_json,
};
use fosterm_net::local_pty::spawn_local_shell;
use fosterm_net::rlogin::{spawn_rlogin, RLoginConnectParams};
use fosterm_net::serial::{list_serial_ports, spawn_serial};
use fosterm_net::ssh::{spawn_ssh, SshConnectParams};
use fosterm_net::telnet::{spawn_telnet, TelnetConnectParams};
use fosterm_net::{HostKeyDecision, TransportEvent};
use fosterm_storage::Storage;
use fosterm_term::{
    encode_paste_bytes, encode_text_for_encoding, KeyCode, KeyDecision, KeyEventKind,
    MouseDecision, PaneInputState, StreamDecoder, TerminalEngine, TextEncoding,
};
use fosterm_vault::unprotect_secret;
use std::collections::{BTreeMap, HashMap, HashSet};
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
    GetMonitorInfoW, InvalidateRect, LineTo, MonitorFromWindow, MoveToEx, ScreenToClient,
    SelectObject, SetBkColor, SetBkMode, SetTextColor, DT_END_ELLIPSIS, DT_LEFT, DT_NOPREFIX,
    DT_SINGLELINE, DT_VCENTER, HBRUSH, HDC, HFONT, MONITORINFO, MONITOR_DEFAULTTONEAREST,
    PAINTSTRUCT, PS_SOLID, TRANSPARENT,
};
use windows_sys::Win32::UI::Controls::{
    BST_CHECKED, LVCF_SUBITEM, LVCF_TEXT, LVCF_WIDTH, LVCOLUMNW, LVIF_TEXT, LVITEMW,
    LVM_DELETEALLITEMS, LVM_GETNEXTITEM, LVM_INSERTCOLUMNW, LVM_INSERTITEMW,
    LVM_SETEXTENDEDLISTVIEWSTYLE, LVM_SETITEMTEXTW, LVNI_SELECTED, LVS_EX_FULLROWSELECT,
    LVS_REPORT, LVS_SHOWSELALWAYS, NMHDR, NM_DBLCLK, NM_RCLICK, PBM_SETPOS,
    PBM_SETRANGE, SB_SETTEXTW, TVE_EXPAND, TVGN_CARET, TVHITTESTINFO, TVIF_TEXT, TVINSERTSTRUCTW,
    TVITEMW, TVI_LAST, TVI_ROOT, TVM_DELETEITEM, TVM_EXPAND, TVM_GETNEXTITEM, TVM_HITTEST,
    TVM_INSERTITEMW, TVM_SELECTITEM, TVS_HASBUTTONS, TVS_HASLINES, TVS_LINESATROOT,
    TVS_SHOWSELALWAYS,
};
use windows_sys::Win32::UI::Input::KeyboardAndMouse::{
    EnableWindow, ReleaseCapture, SetCapture, SetFocus,
};
use windows_sys::Win32::UI::Shell::{DragAcceptFiles, DragFinish, DragQueryFileW, HDROP};
use windows_sys::Win32::UI::WindowsAndMessaging::{
    AppendMenuW, CheckMenuItem, CreateMenu, CreatePopupMenu, CreateWindowExW, DefWindowProcW,
    DeleteMenu, DestroyMenu, DestroyWindow, EnableMenuItem, GetClientRect, GetCursorPos,
    GetMenuItemCount, GetParent, GetWindowLongPtrW, GetWindowRect, KillTimer, LoadCursorW,
    MessageBoxW, MoveWindow, PostMessageW, PostQuitMessage, RegisterClassW, SendMessageW,
    SetCursor, SetMenu, SetTimer, SetWindowLongPtrW, SetWindowPos, ShowWindow, TrackPopupMenu,
    BM_GETCHECK, BS_AUTOCHECKBOX, BS_PUSHBUTTON, CBN_SELCHANGE, CBS_DROPDOWNLIST, CB_ADDSTRING,
    CB_GETCURSEL, CB_RESETCONTENT, CB_SETCURSEL, CS_HREDRAW, CS_VREDRAW, CW_USEDEFAULT, EN_CHANGE,
    ES_AUTOHSCROLL, ES_MULTILINE, ES_PASSWORD, ES_WANTRETURN, GWL_STYLE, GWLP_USERDATA, HWND_TOP,
    IDC_ARROW, IDC_SIZEWE, IDYES,
    MB_ICONINFORMATION, MB_ICONWARNING, MB_OK, MB_YESNO, MF_BYCOMMAND, MF_BYPOSITION, MF_CHECKED,
    MF_ENABLED, MF_GRAYED, MF_POPUP, MF_SEPARATOR, MF_STRING, MF_UNCHECKED, SWP_FRAMECHANGED,
    SWP_NOOWNERZORDER, SW_HIDE, SW_SHOW, TPM_LEFTALIGN, TPM_RETURNCMD, TPM_RIGHTBUTTON,
    TPM_TOPALIGN, WM_APP, WM_CLOSE, WM_COMMAND, WM_CREATE, WM_CTLCOLORSTATIC, WM_DESTROY,
    WM_DPICHANGED, WM_DROPFILES, WM_LBUTTONDOWN, WM_LBUTTONUP, WM_MOUSEMOVE, WM_NOTIFY, WM_PAINT,
    WM_SETCURSOR, WM_SETFONT, WM_SIZE, WM_TIMER, WNDCLASSW, WS_BORDER, WS_CHILD, WS_CLIPCHILDREN,
    WS_OVERLAPPEDWINDOW, WS_TABSTOP, WS_VISIBLE, WS_VSCROLL,
};

pub const MAIN_CLASS: &str = "FOSTermMainWnd";
const PANEL_HOST_CLASS: &str = "FOSTermPanelHost";

/// Coalesced wake message posted from background Tokio / PTY threads.
const WM_APP_NET_WAKE: u32 = WM_APP + 10;
/// Global tab shortcut message posted from `main.rs` message loop.
pub const WM_APP_INPUT_FAILED: u32 = WM_APP + 12;
pub const WM_APP_SHORTCUT: u32 = WM_APP + 11;

/// Win32 Timer IDs
const TIMER_ID_SYNC_FLUSH: usize = 9001;
const TIMER_ID_RIGHT_CLICK_PASTE: usize = 9002;

/// Win32 device hotplug notification (for live USB-to-Serial COM port detection, Task 5.1).
const WM_DEVICECHANGE: u32 = 0x0219;
const DBT_DEVNODES_CHANGED: usize = 0x0007;

// Menu command IDs
const IDM_NEW_SSH: u16 = 1001;
const IDM_NEW_SERIAL: u16 = 1002;
const IDM_NEW_LOCAL: u16 = 1003;
const IDM_NEW_TELNET: u16 = 1010;
const IDM_NEW_RLOGIN: u16 = 1011;
const IDM_NEW_RDP: u16 = 1012;
const IDM_NEW_WEB: u16 = 1013;
const IDM_IMPORT_LEGACY_DB: u16 = 1008;
const IDM_IMPORT_CRT_SESSIONS: u16 = 1004;
const IDM_IMPORT_CRT_BUTTONS: u16 = 1005;
const IDM_IMPORT_WINDTERM: u16 = 1006;
const IDM_OPEN_DATA_DIR: u16 = 1009;
const IDM_EXIT: u16 = 1007;

const IDM_SHELL_BASE: u16 = 1030;
const IDM_RECENT_BASE: u16 = 1060;

const IDM_TOGGLE_LEFT: u16 = 1101;
const IDM_TOGGLE_RIGHT: u16 = 1102;
const IDM_SWAP_SIDES: u16 = 1103;
const IDM_TOGGLE_QUICK_BAR: u16 = 1104;
const IDM_ZOOM_IN: u16 = 1105;
const IDM_ZOOM_OUT: u16 = 1106;
const IDM_ZOOM_RESET: u16 = 1107;
const IDM_FULLSCREEN: u16 = 1108;
const IDM_TOGGLE_BROADCAST_BAR: u16 = 1109;

// Multi-pane split actions (M3)
const IDM_SPLIT_RIGHT: u16 = 1121;
const IDM_SPLIT_DOWN: u16 = 1122;
const IDM_SPLIT_MERGE_NEXT: u16 = 1123;
const IDM_SPLIT_DETACH_PANE: u16 = 1124;
const IDM_SPLIT_CLOSE_PANE: u16 = 1125;

// Edit / Terminal interaction menu IDs (M2)
const IDM_EDIT_COPY: u16 = 1151;
const IDM_EDIT_PASTE: u16 = 1152;
const IDM_EDIT_COPY_ALL: u16 = 1153;
const IDM_EDIT_FIND: u16 = 1154;
const IDM_EDIT_CLEAR: u16 = 1155;
const IDM_EDIT_READONLY: u16 = 1156;
const IDM_EDIT_LOG_TOGGLE: u16 = 1157;
const IDM_EDIT_LOG_OPEN: u16 = 1158;
const IDM_EDIT_CANCEL_PASTE: u16 = 1159;

const IDM_CONNECT_SFTP: u16 = 1201;
const IDM_LOCATE_SFTP_CWD: u16 = 1202;
const IDM_SETTINGS: u16 = 1203;
const IDM_QCMD_MANAGE: u16 = 1204;
const IDM_OPEN_STANDALONE_SFTP: u16 = 1205;
const IDM_KNOWN_HOSTS_MGR: u16 = 1206;
const IDM_ABOUT: u16 = 1301;

// Context menu IDs
const IDM_CTX_SESS_CONNECT: u16 = 1501;
const IDM_CTX_SESS_EDIT: u16 = 1502;
const IDM_CTX_SESS_RENAME: u16 = 1504;
const IDM_CTX_SESS_DUPLICATE: u16 = 1505;
const IDM_CTX_SESS_OPEN_SFTP: u16 = 1506;
const IDM_CTX_SESS_DELETE: u16 = 1503;

const IDM_CTX_SFTP_DOWNLOAD: u16 = 1601;
const IDM_CTX_SFTP_RENAME: u16 = 1603;
const IDM_CTX_SFTP_DELETE: u16 = 1602;

const IDM_CTX_TERM_COPY: u16 = 1701;
const IDM_CTX_TERM_PASTE: u16 = 1702;

const IDM_TAB_DUPLICATE: u16 = 1801;
const IDM_TAB_RECONNECT: u16 = 1802;
const IDM_TAB_RECONNECT_ALL: u16 = 1803;
const IDM_TAB_DISCONNECT: u16 = 1804;
const IDM_TAB_SAVE_AS: u16 = 1805;
const IDM_TAB_CLOSE_OTHERS: u16 = 1806;
const IDM_TAB_CLOSE_THIS: u16 = 1807;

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
const IDC_SFTP_UPLOAD_DIR: u16 = 2216;
const IDC_SFTP_HIDDEN: u16 = 2217;
const IDC_SFTP_PAUSE: u16 = 2218;
const IDC_SFTP_RETRY: u16 = 2219;
const IDC_SFTP_QUEUE_DLG: u16 = 2220;

const IDC_QCMD_GROUP: u16 = 2301;
const IDC_QCMD_ADD: u16 = 2302;
const IDC_QCMD_OVERFLOW: u16 = 2303;
const IDC_QCMD_MANAGE: u16 = 2304;
const IDC_QCMD_BTN_BASE: u16 = 2400;
const MAX_VISIBLE_QCMD_BTNS: usize = 20;

const IDC_STATUSBAR: u16 = 2500;
const IDC_FIND_EDIT: u16 = 2601;
const IDC_FIND_CASE: u16 = 2602;
const IDC_FIND_PREV: u16 = 2603;
const IDC_FIND_NEXT: u16 = 2604;
const IDC_FIND_COUNT: u16 = 2605;
const IDC_FIND_CLOSE: u16 = 2606;

// Command Input & Multi-Target Broadcast Panel (M3 Task 3.4)
const IDC_BC_SCOPE: u16 = 2701;
const IDC_BC_COUNT: u16 = 2702;
const IDC_BC_DELAY_LBL: u16 = 2703;
const IDC_BC_DELAY: u16 = 2704;
const IDC_BC_HEX: u16 = 2705;
const IDC_BC_ESC: u16 = 2706;
const IDC_BC_SEND: u16 = 2707;
const IDC_BC_STOP: u16 = 2708;
const IDC_BC_INPUT: u16 = 2709;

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

pub(crate) mod shortcuts;

struct MainApp {
    bindings: shortcuts::Bindings,
    hinst: HINSTANCE,
    hwnd: HWND,
    hmenu: windows_sys::Win32::UI::WindowsAndMessaging::HMENU,
    recent_menu: windows_sys::Win32::UI::WindowsAndMessaging::HMENU,
    discovered_shells: Vec<DiscoveredShell>,
    known_serial_ports: Vec<String>,
    recent_session_ids: Vec<String>,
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
    sftp_btn_hidden: HWND,
    sftp_btn_upload: HWND,
    sftp_btn_upload_dir: HWND,
    sftp_btn_download: HWND,
    sftp_btn_mkdir: HWND,
    sftp_btn_queue: HWND,
    sftp_btn_connect: HWND,
    sftp_btn_swap: HWND,
    sftp_path_edit: HWND,
    sftp_btn_go: HWND,
    sftp_list: HWND,
    sftp_prog_lbl: HWND,
    sftp_prog_bar: HWND,
    sftp_btn_pause: HWND,
    sftp_btn_retry: HWND,
    sftp_btn_cancel: HWND,

    // Center terminal workspace + M2 Find Bar + M3 Multi-Pane Splits + Autocomplete Popup
    tab_strip: HWND,
    find_bar_visible: bool,
    find_edit: HWND,
    find_case_chk: HWND,
    find_prev_btn: HWND,
    find_next_btn: HWND,
    find_count_lbl: HWND,
    find_close_btn: HWND,
    center_canvas_rc: RECT,
    autocomplete: Option<AutoCompletePopup>,
    fullscreen: bool,
    saved_window_rect: RECT,
    workspaces: Vec<TabWorkspace>,
    panes: Vec<TerminalPane>,
    active_tab: usize,

    // M3 Command Input & Multi-Target Broadcast Panel
    show_broadcast_bar: bool,
    bc_scope_combo: HWND,
    bc_count_lbl: HWND,
    bc_delay_lbl: HWND,
    bc_delay_edit: HWND,
    bc_hex_chk: HWND,
    bc_esc_chk: HWND,
    bc_send_btn: HWND,
    bc_stop_btn: HWND,
    bc_input_edit: HWND,
    broadcast_cancel: Option<Arc<AtomicBool>>,

    // Bottom Quick Command Bar + Status Bar
    qcmd_group_combo: HWND,
    qcmd_btn_add: HWND,
    qcmd_btn_manage: HWND,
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
    fn open_storage_interactive(hinst: HINSTANCE, hwnd: HWND) -> Option<Storage> {
        loop {
            match Storage::open_default() {
                Ok(s) => return Some(s),
                Err(err) => {
                    let db_path = Storage::default_db_path().display().to_string();
                    match show_storage_error_dialog(hinst, hwnd, &db_path, &err.to_string()) {
                        StorageFailureAction::Retry => continue,
                        StorageFailureAction::OpenDataDir => {
                            let dir = Storage::default_data_dir();
                            let _ = std::fs::create_dir_all(&dir);
                            let _ = std::process::Command::new("explorer.exe").arg(&dir).spawn();
                            continue;
                        }
                        StorageFailureAction::TemporaryMemoryMode => {
                            return Storage::open_in_memory().ok();
                        }
                        StorageFailureAction::Exit => return None,
                    }
                }
            }
        }
    }

    fn new(hinst: HINSTANCE, hwnd: HWND) -> Option<Self> {
        let rt = tokio::runtime::Builder::new_multi_thread()
            .enable_all()
            .thread_name("fosterm-net")
            .build()
            .expect("failed to build Tokio runtime");

        let storage = Self::open_storage_interactive(hinst, hwnd)?;
        let mut init_toast = if storage.is_temporary() {
            "【临时模式】资料库未能打开，本次修改不会保存到磁盘".to_string()
        } else {
            "FOSTerm 就绪 (纯 Rust + Win32 原生引擎)".to_string()
        };

        let bindings = shortcuts::Bindings::load(&mut init_toast);
        let settings = match storage.load_settings() {
            Ok(s) => s,
            Err(e) => {
                init_toast = format!("读取设置失败，已使用默认值: {e}");
                AppSettings::default()
            }
        };
        let sessions = match storage.list_sessions() {
            Ok(list) => list,
            Err(e) => {
                init_toast = format!("读取会话列表失败: {e}");
                Vec::new()
            }
        };
        let quick_commands = storage.list_quick_commands().unwrap_or_default();
        let discovered_shells = discover_available_shells();
        let known_serial_ports: Vec<String> = list_serial_ports()
            .into_iter()
            .map(|p| p.port_name)
            .collect();
        let recent_session_ids = storage.list_recent_session_ids(8).unwrap_or_default();
        let dark_mode = !matches!(settings.theme, AppTheme::Light);

        let dpi = window_dpi(hwnd);
        let ui_font = create_ui_font(dpi, 9, false);
        let ui_font_bold = create_ui_font(dpi, 9, true);
        let (bg_col, panel_col) = Self::palette_colors(dark_mode);
        let bg_brush = unsafe { CreateSolidBrush(bg_col) };
        let panel_brush = unsafe { CreateSolidBrush(panel_col) };

        let (left_panel, right_panel) = if settings.sidebars_swapped {
            (SidePanelKind::Sftp, SidePanelKind::Sessions)
        } else {
            (SidePanelKind::Sessions, SidePanelKind::Sftp)
        };
        let init_left_w = settings.left_sidebar_width.clamp(150, 520);
        let init_right_w = settings.right_sidebar_width.clamp(180, 600);

        Some(Self {
            hinst,
            hwnd,
            hmenu: ptr::null_mut(),
            recent_menu: ptr::null_mut(),
            discovered_shells,
            known_serial_ports,
            recent_session_ids,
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
            bindings,
            pending_paste_timer: None,
            ui_font,
            ui_font_bold,
            bg_brush,
            panel_brush,
            dark_mode,
            left_panel,
            right_panel,
            left_w: init_left_w,
            right_w: init_right_w,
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
            sftp_btn_hidden: ptr::null_mut(),
            sftp_btn_upload: ptr::null_mut(),
            sftp_btn_upload_dir: ptr::null_mut(),
            sftp_btn_download: ptr::null_mut(),
            sftp_btn_mkdir: ptr::null_mut(),
            sftp_btn_queue: ptr::null_mut(),
            sftp_btn_connect: ptr::null_mut(),
            sftp_btn_swap: ptr::null_mut(),
            sftp_path_edit: ptr::null_mut(),
            sftp_btn_go: ptr::null_mut(),
            sftp_list: ptr::null_mut(),
            sftp_prog_lbl: ptr::null_mut(),
            sftp_prog_bar: ptr::null_mut(),
            sftp_btn_pause: ptr::null_mut(),
            sftp_btn_retry: ptr::null_mut(),
            sftp_btn_cancel: ptr::null_mut(),
            tab_strip: ptr::null_mut(),
            find_bar_visible: false,
            find_edit: ptr::null_mut(),
            find_case_chk: ptr::null_mut(),
            find_prev_btn: ptr::null_mut(),
            find_next_btn: ptr::null_mut(),
            find_count_lbl: ptr::null_mut(),
            find_close_btn: ptr::null_mut(),
            center_canvas_rc: RECT { left: 0, top: 0, right: 800, bottom: 500 },
            autocomplete: None,
            fullscreen: false,
            saved_window_rect: zero_rect(),
            workspaces: Vec::new(),
            panes: Vec::new(),
            active_tab: 0,
            show_broadcast_bar: false,
            bc_scope_combo: ptr::null_mut(),
            bc_count_lbl: ptr::null_mut(),
            bc_delay_lbl: ptr::null_mut(),
            bc_delay_edit: ptr::null_mut(),
            bc_hex_chk: ptr::null_mut(),
            bc_esc_chk: ptr::null_mut(),
            bc_send_btn: ptr::null_mut(),
            bc_stop_btn: ptr::null_mut(),
            bc_input_edit: ptr::null_mut(),
            broadcast_cancel: None,
            qcmd_group_combo: ptr::null_mut(),
            qcmd_btn_add: ptr::null_mut(),
            qcmd_btn_manage: ptr::null_mut(),
            qcmd_btns: Vec::new(),
            qcmd_btn_overflow: ptr::null_mut(),
            qcmd_visible_ids: Vec::new(),
            qcmd_overflow_ids: Vec::new(),
            qcmd_groups: vec!["Default".to_string()],
            active_qcmd_group: "Default".to_string(),
            status_bar: ptr::null_mut(),
            toast_msg: init_toast,
        })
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
        let lang = self.settings.language;
        let ui = UiChromeLabels::for_lang(lang);
        unsafe {
            let old_menu = self.hmenu;
            let menu = CreateMenu();

            let file_menu = CreatePopupMenu();
            append_menu_item(file_menu, IDM_NEW_SSH, tr(lang, "新建 SSH 会话(&S)...", "New &SSH Session..."));
            append_menu_item(file_menu, IDM_NEW_TELNET, tr(lang, "新建 Telnet 会话...", "New Telnet Session..."));
            append_menu_item(file_menu, IDM_NEW_RLOGIN, tr(lang, "新建 RLogin 会话...", "New RLogin Session..."));
            append_menu_item(file_menu, IDM_NEW_SERIAL, tr(lang, "新建串口会话(&R)...", "New Se&rial Session..."));
            append_menu_item(file_menu, IDM_NEW_RDP, tr(lang, "新建 RDP 远程桌面...", "New RDP Session..."));
            append_menu_item(file_menu, IDM_NEW_WEB, tr(lang, "新建 Web 收藏...", "New Web Bookmark..."));
            append_menu_item(file_menu, IDM_NEW_LOCAL, &self.bindings.label(3, tr(lang, "新建默认本地终端(&L)", "New &Local Shell")));

            // Discovered local shells & WSL distributions submenu (Task 1.3)
            let shell_menu = CreatePopupMenu();
            for (i, sh) in self.discovered_shells.iter().take(20).enumerate() {
                append_menu_item(shell_menu, IDM_SHELL_BASE + i as u16, &sh.label);
            }
            append_submenu(file_menu, shell_menu, tr(lang, "打开本地终端 / WSL", "Open Local Shell / WSL"));

            // Recent connections submenu (Task 1.2)
            let recent_menu = CreatePopupMenu();
            self.recent_menu = recent_menu;
            append_submenu(file_menu, recent_menu, tr(lang, "最近连接", "Recent Sessions"));

            AppendMenuW(file_menu, MF_SEPARATOR, 0, ptr::null());
            append_menu_item(file_menu, IDM_IMPORT_LEGACY_DB, tr(lang, "从旧版 FOSTerm (server.db) 迁移导入...", "Import Legacy FOSTerm (server.db)..."));
            append_menu_item(file_menu, IDM_IMPORT_CRT_SESSIONS, tr(lang, "导入 SecureCRT 会话目录...", "Import SecureCRT Sessions..."));
            append_menu_item(file_menu, IDM_IMPORT_CRT_BUTTONS, tr(lang, "导入 SecureCRT 快捷按钮 (.ini)...", "Import SecureCRT ButtonBar (.ini)..."));
            append_menu_item(file_menu, IDM_IMPORT_WINDTERM, tr(lang, "导入 WindTerm 会话 (.sessions)...", "Import WindTerm Sessions (.sessions)..."));
            AppendMenuW(file_menu, MF_SEPARATOR, 0, ptr::null());
            append_menu_item(file_menu, IDM_OPEN_DATA_DIR, tr(lang, "打开数据目录...", "Open Data Directory..."));
            append_menu_item(file_menu, IDM_EXIT, tr(lang, "退出(&X)", "E&xit"));
            append_submenu(menu, file_menu, ui.menu_file);

            let edit_menu = CreatePopupMenu();
            append_menu_item(edit_menu, IDM_EDIT_COPY, tr(lang, "复制选中(&C)\tCtrl+Shift+C", "&Copy Selection\tCtrl+Shift+C"));
            append_menu_item(edit_menu, IDM_EDIT_PASTE, tr(lang, "粘贴(&V)\tCtrl+Shift+V", "&Paste\tCtrl+Shift+V"));
            append_menu_item(edit_menu, IDM_EDIT_COPY_ALL, tr(lang, "复制全部缓冲(&A)", "Copy &All Buffer"));
            AppendMenuW(edit_menu, MF_SEPARATOR, 0, ptr::null());
            append_menu_item(edit_menu, IDM_EDIT_FIND, &self.bindings.label(5, tr(lang, "查找(&F)...", "&Find...")));
            append_menu_item(edit_menu, IDM_EDIT_CLEAR, tr(lang, "清屏并清空回滚(&L)", "C&lear Screen & Scrollback"));
            AppendMenuW(edit_menu, MF_SEPARATOR, 0, ptr::null());
            append_menu_item(edit_menu, IDM_EDIT_READONLY, tr(lang, "只读模式（防误操作）(&R)", "&Read-Only Lock"));
            append_menu_item(edit_menu, IDM_EDIT_LOG_TOGGLE, tr(lang, "开始 / 停止会话日志...", "Start / Stop Session Log..."));
            append_menu_item(edit_menu, IDM_EDIT_LOG_OPEN, tr(lang, "打开当前日志文件", "Open Active Log File"));
            append_menu_item(edit_menu, IDM_EDIT_CANCEL_PASTE, tr(lang, "取消正在进行的逐行粘贴", "Cancel Paced Paste"));
            append_submenu(menu, edit_menu, ui.menu_edit);

            let view_menu = CreatePopupMenu();
            append_menu_item(view_menu, IDM_TOGGLE_LEFT, tr(lang, "显示左侧栏", "Show Left Sidebar"));
            append_menu_item(view_menu, IDM_TOGGLE_RIGHT, tr(lang, "显示右侧栏", "Show Right Sidebar"));
            append_menu_item(view_menu, IDM_SWAP_SIDES, tr(lang, "互换左右侧栏位置 (会话 ↔ SFTP)", "Swap Sidebars (Sessions <-> SFTP)"));
            AppendMenuW(view_menu, MF_SEPARATOR, 0, ptr::null());
            append_menu_item(view_menu, IDM_SPLIT_RIGHT, tr(lang, "左右分屏（克隆当前会话）", "Split Right (Clone Pane)"));
            append_menu_item(view_menu, IDM_SPLIT_DOWN, tr(lang, "上下分屏（克隆当前会话）", "Split Down (Clone Pane)"));
            append_menu_item(view_menu, IDM_SPLIT_MERGE_NEXT, tr(lang, "合并右侧标签到当前分屏", "Merge Right Tab into Split"));
            append_menu_item(view_menu, IDM_SPLIT_DETACH_PANE, tr(lang, "拆出当前分屏为独立标签", "Detach Split Pane to Tab"));
            append_menu_item(view_menu, IDM_SPLIT_CLOSE_PANE, tr(lang, "关闭当前分屏窗格", "Close Focused Split Pane"));
            AppendMenuW(view_menu, MF_SEPARATOR, 0, ptr::null());
            append_menu_item(view_menu, IDM_TOGGLE_BROADCAST_BAR, &self.bindings.label(10, tr(lang, "命令输入与多目标广播栏", "Command Input & Broadcast")));
            append_menu_item(view_menu, IDM_TOGGLE_QUICK_BAR, tr(lang, "显示底部快捷命令栏", "Show Quick Command Bar"));
            AppendMenuW(view_menu, MF_SEPARATOR, 0, ptr::null());
            append_menu_item(view_menu, IDM_ZOOM_IN, &self.bindings.label(7, tr(lang, "放大字体", "Zoom In")));
            append_menu_item(view_menu, IDM_ZOOM_OUT, &self.bindings.label(8, tr(lang, "缩小字体", "Zoom Out")));
            append_menu_item(view_menu, IDM_ZOOM_RESET, &self.bindings.label(9, tr(lang, "重置字号", "Reset Zoom")));
            append_menu_item(view_menu, IDM_FULLSCREEN, &self.bindings.label(6, tr(lang, "全屏模式", "Fullscreen")));
            append_submenu(menu, view_menu, ui.menu_view);

            let tools_menu = CreatePopupMenu();
            append_menu_item(tools_menu, IDM_CONNECT_SFTP, tr(lang, "连接当前会话 SFTP", "Connect SFTP for Current Session"));
            append_menu_item(tools_menu, IDM_LOCATE_SFTP_CWD, tr(lang, "定位 SFTP 到 SSH 当前目录", "Sync SFTP to SSH Working Dir"));
            append_menu_item(tools_menu, IDM_OPEN_STANDALONE_SFTP, tr(lang, "打开当前主机独立 SFTP 标签页", "Open Standalone SFTP Tab"));
            AppendMenuW(tools_menu, MF_SEPARATOR, 0, ptr::null());
            append_menu_item(tools_menu, IDM_QCMD_MANAGE, tr(lang, "管理快捷命令...", "Manage Quick Commands..."));
            append_menu_item(tools_menu, IDM_KNOWN_HOSTS_MGR, tr(lang, "SSH 主机指纹与密钥管理...", "SSH Known Hosts & Keys..."));
            AppendMenuW(tools_menu, MF_SEPARATOR, 0, ptr::null());
            append_menu_item(tools_menu, IDM_TAB_RECONNECT, tr(lang, "重新连接当前窗格", "Reconnect Current Pane"));
            append_menu_item(tools_menu, IDM_TAB_RECONNECT_ALL, tr(lang, "重新连接全部窗格", "Reconnect All Panes"));
            append_menu_item(tools_menu, IDM_TAB_DISCONNECT, tr(lang, "断开当前窗格", "Disconnect Current Pane"));
            AppendMenuW(tools_menu, MF_SEPARATOR, 0, ptr::null());
            append_menu_item(tools_menu, IDM_SETTINGS, tr(lang, "系统选项(&O)...", "&Options..."));
            append_submenu(menu, tools_menu, ui.menu_tools);

            let help_menu = CreatePopupMenu();
            append_menu_item(help_menu, IDM_ABOUT, tr(lang, "关于 FOSTerm(&A)", "&About FOSTerm"));
            append_submenu(menu, help_menu, ui.menu_help);

            SetMenu(self.hwnd, menu);
            if !old_menu.is_null() {
                DestroyMenu(old_menu);
            }
            self.hmenu = menu;
            self.refresh_recent_menu();
            self.sync_menu_checks();
            self.sync_action_states();
        }
    }

    fn apply_language_labels(&self) {
        let ui = UiChromeLabels::for_lang(self.settings.language);
        set_window_text(self.qc_lbl_target, ui.quick_connect_lbl);
        set_window_text(self.qc_lbl_pwd, ui.password_lbl);
        set_window_text(self.qc_btn_connect, ui.connect_btn);
        set_window_text(self.qc_btn_local, ui.new_local_btn);
        set_window_text(self.sess_btn_new, ui.btn_new);
        set_window_text(self.sftp_btn_refresh, ui.btn_refresh);
        set_window_text(self.sftp_btn_locate, ui.btn_locate);
        set_window_text(self.sftp_btn_connect, ui.btn_connect_sftp);
        set_window_text(self.sftp_btn_upload, ui.btn_upload);
        set_window_text(self.sftp_btn_upload_dir, ui.btn_upload_dir);
        set_window_text(self.sftp_btn_download, ui.btn_download);
        set_window_text(self.sftp_btn_mkdir, ui.btn_mkdir);
        set_window_text(self.sftp_btn_queue, ui.btn_queue);
        set_window_text(self.sftp_btn_go, ui.btn_go);
        set_window_text(self.qcmd_btn_manage, ui.btn_manage);
        set_window_text(self.bc_send_btn, ui.btn_send);
        set_window_text(self.bc_stop_btn, ui.btn_stop);
    }

    fn refresh_recent_menu(&mut self) {
        if self.recent_menu.is_null() {
            return;
        }
        self.recent_session_ids = self.storage.list_recent_session_ids(8).unwrap_or_default();
        unsafe {
            while GetMenuItemCount(self.recent_menu) > 0 {
                DeleteMenu(self.recent_menu, 0, MF_BYPOSITION);
            }
            let mut added = 0usize;
            for sid in &self.recent_session_ids {
                if let Some(s) = self.sessions.iter().find(|x| &x.id == sid) {
                    let lbl = format!("[{}] {} ({})", s.protocol.label(), s.name, s.group);
                    append_menu_item(self.recent_menu, IDM_RECENT_BASE + added as u16, &lbl);
                    added += 1;
                }
            }
            if added == 0 {
                append_menu_item(self.recent_menu, IDM_RECENT_BASE, "(暂无最近连接)");
                EnableMenuItem(self.recent_menu, IDM_RECENT_BASE as u32, MF_BYCOMMAND | MF_GRAYED);
            }
        }
    }

    /// Unified action enablement across menu & toolbar controls based on active pane state (Task 0.4).
    fn sync_action_states(&self) {
        let pane = self.active_pane_ref();
        let has_tab = pane.is_some();
        let is_connected = pane.map(|p| p.status == TabStatus::Connected).unwrap_or(false);
        let is_ssh_connected = pane
            .map(|p| p.protocol == Protocol::Ssh && p.status == TabStatus::Connected)
            .unwrap_or(false);
        let has_sftp = pane.map(|p| p.sftp.client.is_some()).unwrap_or(false);
        let is_ro = pane.map(|p| p.read_only).unwrap_or(false);
        let has_log = pane.map(|p| p.logger.is_some()).unwrap_or(false);
        let has_paced = pane.map(|p| p.paced_paste_cancel.is_some()).unwrap_or(false);
        let is_split = self
            .workspaces
            .get(self.active_tab)
            .map(|w| w.is_split())
            .unwrap_or(false);
        let can_merge_next = has_tab && self.active_tab + 1 < self.workspaces.len();

        unsafe {
            let set_menu = |id: u16, enabled: bool| {
                if !self.hmenu.is_null() {
                    EnableMenuItem(
                        self.hmenu,
                        id as u32,
                        MF_BYCOMMAND | if enabled { MF_ENABLED } else { MF_GRAYED },
                    );
                }
            };
            let chk_menu = |id: u16, checked: bool| {
                if !self.hmenu.is_null() {
                    CheckMenuItem(
                        self.hmenu,
                        id as u32,
                        MF_BYCOMMAND | if checked { MF_CHECKED } else { MF_UNCHECKED },
                    );
                }
            };
            set_menu(IDM_CONNECT_SFTP, is_ssh_connected && !has_sftp);
            set_menu(IDM_LOCATE_SFTP_CWD, has_sftp);
            set_menu(
                IDM_OPEN_STANDALONE_SFTP,
                pane.map(|p| p.protocol == Protocol::Ssh).unwrap_or(false),
            );
            set_menu(IDM_TAB_DISCONNECT, is_connected);
            set_menu(IDM_TAB_RECONNECT, has_tab);
            set_menu(IDM_TAB_RECONNECT_ALL, has_tab);
            set_menu(IDM_SPLIT_RIGHT, has_tab);
            set_menu(IDM_SPLIT_DOWN, has_tab);
            set_menu(IDM_SPLIT_MERGE_NEXT, can_merge_next);
            set_menu(IDM_SPLIT_DETACH_PANE, is_split);
            set_menu(IDM_SPLIT_CLOSE_PANE, has_tab);
            chk_menu(IDM_TOGGLE_BROADCAST_BAR, self.show_broadcast_bar);
            set_menu(IDM_EDIT_COPY, has_tab);
            set_menu(IDM_EDIT_PASTE, has_tab && !is_ro);
            set_menu(IDM_EDIT_COPY_ALL, has_tab);
            set_menu(IDM_EDIT_FIND, has_tab);
            set_menu(IDM_EDIT_CLEAR, has_tab);
            set_menu(IDM_EDIT_READONLY, has_tab);
            chk_menu(IDM_EDIT_READONLY, is_ro);
            set_menu(IDM_EDIT_LOG_TOGGLE, has_tab);
            chk_menu(IDM_EDIT_LOG_TOGGLE, has_log);
            set_menu(IDM_EDIT_LOG_OPEN, has_log);
            set_menu(IDM_EDIT_CANCEL_PASTE, has_paced);
            chk_menu(IDM_FULLSCREEN, self.fullscreen);

            let set_btn = |h: HWND, enabled: bool| {
                if !h.is_null() {
                    EnableWindow(h, if enabled { 1 } else { 0 });
                }
            };
            set_btn(self.sftp_btn_connect, is_ssh_connected && !has_sftp);
            set_btn(self.sftp_btn_home, has_sftp);
            set_btn(self.sftp_btn_up, has_sftp);
            set_btn(self.sftp_btn_refresh, has_sftp);
            set_btn(self.sftp_btn_locate, has_sftp);
            set_btn(self.sftp_btn_hidden, has_sftp);
            set_btn(self.sftp_btn_upload, has_sftp);
            set_btn(self.sftp_btn_upload_dir, has_sftp);
            set_btn(self.sftp_btn_download, has_sftp);
            set_btn(self.sftp_btn_mkdir, has_sftp);
            set_btn(self.sftp_btn_queue, has_tab);
            set_btn(self.sftp_btn_go, has_sftp);
            let failed_n = pane.map(|p| p.sftp.queue.failed_count()).unwrap_or(0);
            set_btn(self.sftp_btn_retry, failed_n > 0);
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
            CheckMenuItem(
                self.hmenu,
                IDM_TOGGLE_BROADCAST_BAR as u32,
                chk(self.show_broadcast_bar),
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
        self.sftp_btn_hidden = mk_child(self.hinst, self.sftp_host, self.ui_font, "BUTTON", ".*", BS_PUSHBUTTON as u32, IDC_SFTP_HIDDEN);
        self.sftp_btn_upload = mk_child(self.hinst, self.sftp_host, self.ui_font, "BUTTON", "上传", BS_PUSHBUTTON as u32, IDC_SFTP_UPLOAD);
        self.sftp_btn_upload_dir = mk_child(self.hinst, self.sftp_host, self.ui_font, "BUTTON", "传目录", BS_PUSHBUTTON as u32, IDC_SFTP_UPLOAD_DIR);
        self.sftp_btn_download = mk_child(self.hinst, self.sftp_host, self.ui_font, "BUTTON", "下载", BS_PUSHBUTTON as u32, IDC_SFTP_DOWNLOAD);
        self.sftp_btn_mkdir = mk_child(self.hinst, self.sftp_host, self.ui_font, "BUTTON", "+目录", BS_PUSHBUTTON as u32, IDC_SFTP_MKDIR);
        self.sftp_btn_queue = mk_child(self.hinst, self.sftp_host, self.ui_font, "BUTTON", "队列", BS_PUSHBUTTON as u32, IDC_SFTP_QUEUE_DLG);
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
            WS_BORDER | LVS_REPORT | LVS_SHOWSELALWAYS | WS_VSCROLL,
            IDC_SFTP_LIST,
        );
        unsafe {
            SendMessageW(self.sftp_list, LVM_SETEXTENDEDLISTVIEWSTYLE, 0, LVS_EX_FULLROWSELECT as isize);
            add_lv_column(self.sftp_list, 0, "名称", 150);
            add_lv_column(self.sftp_list, 1, "大小", 68);
            add_lv_column(self.sftp_list, 2, "类型", 52);
        }
        self.sftp_prog_lbl = mk_child(self.hinst, self.sftp_host, self.ui_font, "STATIC", "按需连接 SFTP（支持拖拽文件/目录）", 0, IDC_SFTP_PROG_LABEL);
        self.sftp_prog_bar = mk_child(self.hinst, self.sftp_host, self.ui_font, "msctls_progress32", "", 0, IDC_SFTP_PROG_BAR);
        unsafe {
            SendMessageW(self.sftp_prog_bar, PBM_SETRANGE, 0, (100isize) << 16);
        }
        self.sftp_btn_pause = mk_child(self.hinst, self.sftp_host, self.ui_font, "BUTTON", "暂停", BS_PUSHBUTTON as u32, IDC_SFTP_PAUSE);
        self.sftp_btn_retry = mk_child(self.hinst, self.sftp_host, self.ui_font, "BUTTON", "重试", BS_PUSHBUTTON as u32, IDC_SFTP_RETRY);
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

        // M2 Find Bar controls (hidden until Ctrl+Shift+F or Edit -> Find)
        self.find_edit = mk_child(self.hinst, self.hwnd, self.ui_font, "EDIT", "", WS_BORDER | ES_AUTOHSCROLL as u32 | WS_TABSTOP, IDC_FIND_EDIT);
        self.find_case_chk = mk_child(self.hinst, self.hwnd, self.ui_font, "BUTTON", "区分大小写", BS_AUTOCHECKBOX as u32, IDC_FIND_CASE);
        self.find_prev_btn = mk_child(self.hinst, self.hwnd, self.ui_font, "BUTTON", "上一个", BS_PUSHBUTTON as u32, IDC_FIND_PREV);
        self.find_next_btn = mk_child(self.hinst, self.hwnd, self.ui_font, "BUTTON", "下一个", BS_PUSHBUTTON as u32, IDC_FIND_NEXT);
        self.find_count_lbl = mk_child(self.hinst, self.hwnd, self.ui_font, "STATIC", "0 / 0", 0, IDC_FIND_COUNT);
        self.find_close_btn = mk_child(self.hinst, self.hwnd, self.ui_font, "BUTTON", "×", BS_PUSHBUTTON as u32, IDC_FIND_CLOSE);
        for &h in &[
            self.find_edit,
            self.find_case_chk,
            self.find_prev_btn,
            self.find_next_btn,
            self.find_count_lbl,
            self.find_close_btn,
        ] {
            unsafe { ShowWindow(h, SW_HIDE) };
        }
        self.autocomplete = Some(AutoCompletePopup::new(self.hinst, self.hwnd, self.ui_font));

        // M3 Command Input & Multi-Target Broadcast Panel (hidden until Ctrl+Shift+B)
        self.bc_scope_combo = mk_child(self.hinst, self.hwnd, self.ui_font, "COMBOBOX", "", CBS_DROPDOWNLIST as u32 | WS_VSCROLL | WS_TABSTOP, IDC_BC_SCOPE);
        unsafe {
            for label in [
                "仅当前焦点窗格",
                "当前标签全部分屏",
                "所有已连接(排除只读/TUI)",
                "所有已连接(含TUI)",
            ] {
                let w = to_wide(label);
                SendMessageW(self.bc_scope_combo, CB_ADDSTRING, 0, w.as_ptr() as isize);
            }
            SendMessageW(self.bc_scope_combo, CB_SETCURSEL, 0, 0);
        }
        self.bc_count_lbl = mk_child(self.hinst, self.hwnd, self.ui_font, "STATIC", "有效目标: 0", 0, IDC_BC_COUNT);
        self.bc_delay_lbl = mk_child(self.hinst, self.hwnd, self.ui_font, "STATIC", "行间隔(ms):", 0, IDC_BC_DELAY_LBL);
        self.bc_delay_edit = mk_child(self.hinst, self.hwnd, self.ui_font, "EDIT", "0", WS_BORDER | ES_AUTOHSCROLL as u32 | WS_TABSTOP, IDC_BC_DELAY);
        self.bc_hex_chk = mk_child(self.hinst, self.hwnd, self.ui_font, "BUTTON", "Hex", BS_AUTOCHECKBOX as u32, IDC_BC_HEX);
        self.bc_esc_chk = mk_child(self.hinst, self.hwnd, self.ui_font, "BUTTON", "转义", BS_AUTOCHECKBOX as u32, IDC_BC_ESC);
        self.bc_send_btn = mk_child(self.hinst, self.hwnd, self.ui_font, "BUTTON", "发送命令", BS_PUSHBUTTON as u32 | WS_TABSTOP, IDC_BC_SEND);
        self.bc_stop_btn = mk_child(self.hinst, self.hwnd, self.ui_font, "BUTTON", "停止", BS_PUSHBUTTON as u32, IDC_BC_STOP);
        self.bc_input_edit = mk_child(
            self.hinst,
            self.hwnd,
            self.ui_font,
            "EDIT",
            "",
            WS_BORDER | ES_MULTILINE as u32 | ES_WANTRETURN as u32 | WS_VSCROLL | WS_TABSTOP,
            IDC_BC_INPUT,
        );
        for &h in &[
            self.bc_scope_combo,
            self.bc_count_lbl,
            self.bc_delay_lbl,
            self.bc_delay_edit,
            self.bc_hex_chk,
            self.bc_esc_chk,
            self.bc_send_btn,
            self.bc_stop_btn,
            self.bc_input_edit,
        ] {
            unsafe { ShowWindow(h, SW_HIDE) };
        }

        self.qcmd_group_combo = mk_child(self.hinst, self.hwnd, self.ui_font, "COMBOBOX", "", CBS_DROPDOWNLIST as u32 | WS_VSCROLL, IDC_QCMD_GROUP);
        self.qcmd_btn_add = mk_child(self.hinst, self.hwnd, self.ui_font, "BUTTON", "+", BS_PUSHBUTTON as u32, IDC_QCMD_ADD);
        self.qcmd_btn_manage = mk_child(self.hinst, self.hwnd, self.ui_font, "BUTTON", "管理", BS_PUSHBUTTON as u32, IDC_QCMD_MANAGE);
        for i in 0..MAX_VISIBLE_QCMD_BTNS {
            let b = mk_child(self.hinst, self.hwnd, self.ui_font, "BUTTON", "", BS_PUSHBUTTON as u32, IDC_QCMD_BTN_BASE + i as u16);
            unsafe { ShowWindow(b, SW_HIDE) };
            self.qcmd_btns.push(b);
        }
        self.qcmd_btn_overflow = mk_child(self.hinst, self.hwnd, self.ui_font, "BUTTON", "»", BS_PUSHBUTTON as u32, IDC_QCMD_OVERFLOW);
        unsafe { ShowWindow(self.qcmd_btn_overflow, SW_HIDE) };

        self.status_bar = mk_child(self.hinst, self.hwnd, self.ui_font, "msctls_statusbar32", "", 0, IDC_STATUSBAR);

        self.apply_language_labels();
        self.refresh_session_tree();
        self.refresh_quick_cmd_groups();

        let welcome = SessionConfig::new_local("Local PowerShell");
        self.open_session(&welcome, None);
        self.relayout();
    }

    // ==================== Snapshot Push, Multi-Pane Canvas Layout & Timers ====================

    fn active_pane_id(&self) -> Option<PaneId> {
        self.workspaces.get(self.active_tab).map(|w| w.focused_pane)
    }

    fn pane_by_id(&self, id: PaneId) -> Option<&TerminalPane> {
        self.panes.iter().find(|p| p.pane_id == id)
    }

    fn pane_by_id_mut(&mut self, id: PaneId) -> Option<&mut TerminalPane> {
        self.panes.iter_mut().find(|p| p.pane_id == id)
    }

    fn active_pane_ref(&self) -> Option<&TerminalPane> {
        self.active_pane_id().and_then(|id| self.pane_by_id(id))
    }

    fn active_pane_mut(&mut self) -> Option<&mut TerminalPane> {
        let id = self.active_pane_id()?;
        self.pane_by_id_mut(id)
    }

    fn active_canvas_hwnd(&self) -> HWND {
        self.active_pane_ref()
            .map(|p| p.canvas_hwnd)
            .unwrap_or(ptr::null_mut())
    }

    fn focus_active_canvas(&self) {
        let h = self.active_canvas_hwnd();
        if !h.is_null() {
            unsafe { SetFocus(h) };
        }
    }

    fn is_pane_visible(&self, pane_id: PaneId) -> bool {
        self.workspaces
            .get(self.active_tab)
            .map(|w| w.contains(pane_id))
            .unwrap_or(false)
    }

    fn workspace_index_of_pane(&self, pane_id: PaneId) -> Option<usize> {
        self.workspaces.iter().position(|w| w.contains(pane_id))
    }

    fn sync_pane_snapshot(&self, pane_id: PaneId) {
        let Some(pane) = self.pane_by_id(pane_id) else {
            return;
        };
        let is_focused_split = self
            .workspaces
            .get(self.active_tab)
            .map(|w| w.is_split() && w.focused_pane == pane_id)
            .unwrap_or(false);
        if let Some(cs) = canvas_state_mut(pane.canvas_hwnd) {
            let snap = pane.engine.snapshot(self.settings.output_highlight_enabled);
            let highlights = pane
                .engine
                .visible_search_highlights(&pane.search_matches, pane.active_match);
            cs.is_focused_split = is_focused_split;
            cs.set_snapshot(Some(snap), pane.selection.normalized(), highlights);
        }
        invalidate_canvas(pane.canvas_hwnd);
    }

    fn sync_canvas_snapshot(&self) {
        if let Some(ws) = self.workspaces.get(self.active_tab) {
            for pid in ws.pane_ids() {
                self.sync_pane_snapshot(pid);
            }
        }
    }

    fn layout_visible_canvases(&self) {
        let visible_ids: Vec<PaneId> = self
            .workspaces
            .get(self.active_tab)
            .map(|w| w.pane_ids())
            .unwrap_or_default();

        for pane in &self.panes {
            if !visible_ids.contains(&pane.pane_id) {
                unsafe { ShowWindow(pane.canvas_hwnd, SW_HIDE) };
            }
        }

        let Some(ws) = self.workspaces.get(self.active_tab) else {
            return;
        };
        let dpi = window_dpi(self.hwnd);
        let gap = scale_px(3, dpi);
        let rects = ws.compute_layout(self.center_canvas_rc, gap);
        let is_split = ws.is_split();
        for (pid, r) in rects {
            if let Some(pane) = self.pane_by_id(pid) {
                if let Some(cs) = canvas_state_mut(pane.canvas_hwnd) {
                    cs.is_focused_split = is_split && ws.focused_pane == pid;
                }
                unsafe {
                    MoveWindow(
                        pane.canvas_hwnd,
                        r.left,
                        r.top,
                        (r.right - r.left).max(40),
                        (r.bottom - r.top).max(30),
                        1,
                    );
                    ShowWindow(pane.canvas_hwnd, SW_SHOW);
                }
                invalidate_canvas(pane.canvas_hwnd);
            }
        }
    }

    fn focus_split_pane(&mut self, pane_id: PaneId) {
        let Some(ws) = self.workspaces.get(self.active_tab) else {
            return;
        };
        if !ws.contains(pane_id) || ws.focused_pane == pane_id {
            return;
        }
        let prev_id = ws.focused_pane;
        self.hide_autocomplete();
        self.cancel_right_click_paste_timer();
        if let Some(old_pane) = self.pane_by_id_mut(prev_id) {
            let modes = old_pane.engine.mode_snapshot();
            let bytes = old_pane.input.on_deactivate_view(&modes);
            old_pane.send_bytes(bytes);
        }
        if let Some(ws_mut) = self.workspaces.get_mut(self.active_tab) {
            ws_mut.focused_pane = pane_id;
        }
        self.sync_tab_strip();
        self.sync_action_states();
        self.sync_active_tab_quick_group();
        self.refresh_sftp_list_ui();
        self.update_broadcast_target_label();
        self.sync_canvas_snapshot();
        self.update_status_bar();
    }

    fn hide_autocomplete(&mut self) {
        if let Some(ac) = self.autocomplete.as_mut() {
            ac.hide();
        }
    }

    fn refresh_autocomplete(&mut self) {
        if !self.settings.autocomplete_enabled {
            self.hide_autocomplete();
            return;
        }
        let prefix = match self.active_pane_ref() {
            Some(p) if !p.read_only && !p.engine.mode_snapshot().is_tui_active() => {
                p.input.current_input_prefix().to_string()
            }
            _ => {
                self.hide_autocomplete();
                return;
            }
        };
        if prefix.chars().count() < 2 {
            self.hide_autocomplete();
            return;
        }
        let candidates = self.storage.search_command_history(&prefix, 5).unwrap_or_default();
        if candidates.is_empty() {
            self.hide_autocomplete();
            return;
        }
        let hwnd_canvas = self.active_canvas_hwnd();
        let pos = canvas_state_mut(hwnd_canvas).and_then(|cs| cs.cursor_screen_pos(hwnd_canvas));
        if let (Some((sx, sy)), Some(ac)) = (pos, self.autocomplete.as_mut()) {
            ac.show_at(sx, sy, candidates);
        }
    }

    fn accept_autocomplete(&mut self) {
        let Some(chosen) = self.autocomplete.as_ref().and_then(|ac| ac.selected_candidate()) else {
            return;
        };
        self.hide_autocomplete();
        if let Some(pane) = self.active_pane_mut() {
            if pane.read_only {
                return;
            }
            let prefix = pane.input.current_input_prefix().to_string();
            let suffix = chosen.strip_prefix(&prefix).unwrap_or(&chosen);
            if !suffix.is_empty() {
                let modes = pane.engine.mode_snapshot();
                pane.input.record_text_input(suffix, &modes);
                pane.send_user_text(suffix);
            }
        }
        self.focus_active_canvas();
    }

    fn toggle_find_bar(&mut self, show: bool) {
        self.find_bar_visible = show;
        let sw = if show { SW_SHOW } else { SW_HIDE };
        for &h in &[
            self.find_edit,
            self.find_case_chk,
            self.find_prev_btn,
            self.find_next_btn,
            self.find_count_lbl,
            self.find_close_btn,
        ] {
            unsafe { ShowWindow(h, sw) };
        }
        if !show {
            if let Some(pane) = self.active_pane_mut() {
                pane.search_matches.clear();
                pane.active_match = None;
            }
            self.focus_active_canvas();
        } else {
            self.run_find(false);
            unsafe { SetFocus(self.find_edit) };
        }
        self.relayout();
        self.sync_canvas_snapshot();
    }

    fn run_find(&mut self, jump_to_match: bool) {
        let query = get_window_text(self.find_edit);
        let case_sensitive =
            unsafe { SendMessageW(self.find_case_chk, BM_GETCHECK, 0, 0) == BST_CHECKED as isize };
        let count_text = if let Some(pane) = self.active_pane_mut() {
            pane.search_matches = pane.engine.search_all(&query, case_sensitive);
            if pane.search_matches.is_empty() {
                pane.active_match = None;
                "0 / 0".to_string()
            } else {
                let idx = pane
                    .active_match
                    .map(|i| i.min(pane.search_matches.len() - 1))
                    .unwrap_or(pane.search_matches.len() - 1);
                pane.active_match = Some(idx);
                if jump_to_match {
                    let line = pane.search_matches[idx].grid_line;
                    pane.engine.scroll_to_line(line);
                }
                format!("{} / {}", idx + 1, pane.search_matches.len())
            }
        } else {
            "0 / 0".to_string()
        };
        set_window_text(self.find_count_lbl, &count_text);
        self.sync_canvas_snapshot();
    }

    fn step_find(&mut self, delta: isize) {
        let count_text = if let Some(pane) = self.active_pane_mut() {
            if pane.search_matches.is_empty() {
                "0 / 0".to_string()
            } else {
                let len = pane.search_matches.len() as isize;
                let cur = pane.active_match.unwrap_or(0) as isize;
                let next = (cur + delta).rem_euclid(len) as usize;
                pane.active_match = Some(next);
                let line = pane.search_matches[next].grid_line;
                pane.engine.scroll_to_line(line);
                format!("{} / {}", next + 1, pane.search_matches.len())
            }
        } else {
            "0 / 0".to_string()
        };
        set_window_text(self.find_count_lbl, &count_text);
        self.sync_canvas_snapshot();
    }

    fn adjust_font_zoom(&mut self, delta_pt: i32) {
        let next = if delta_pt == 0 {
            14.0
        } else {
            (self.settings.font_size + delta_pt as f32).clamp(8.0, 28.0)
        };
        if (next - self.settings.font_size).abs() < 0.01 {
            return;
        }
        self.settings.font_size = next;
        let _ = self.storage.save_settings(&self.settings);
        let pt = next.round() as i32;
        for pane in &mut self.panes {
            if let Some(cs) = canvas_state_mut(pane.canvas_hwnd) {
                cs.font_pt = pt;
                cs.rebuild_fonts(pane.canvas_hwnd);
                let (c, r) = cs.measure_grid(pane.canvas_hwnd);
                pane.engine.set_cell_metrics(cs.cell_w.max(1) as u16, cs.cell_h.max(1) as u16);
                pane.resize_pty_if_changed(c, r);
            }
        }
        self.toast_msg = format!("终端字号: {pt} pt");
        self.sync_canvas_snapshot();
        self.update_status_bar();
    }

    fn toggle_fullscreen(&mut self) {
        unsafe {
            if !self.fullscreen {
                GetWindowRect(self.hwnd, &mut self.saved_window_rect);
                let style = GetWindowLongPtrW(self.hwnd, GWL_STYLE) as u32;
                SetWindowLongPtrW(
                    self.hwnd,
                    GWL_STYLE,
                    (style & !WS_OVERLAPPEDWINDOW) as isize,
                );
                let mut mi = MONITORINFO {
                    cbSize: std::mem::size_of::<MONITORINFO>() as u32,
                    rcMonitor: zero_rect(),
                    rcWork: zero_rect(),
                    dwFlags: 0,
                };
                let hmon = MonitorFromWindow(self.hwnd, MONITOR_DEFAULTTONEAREST);
                GetMonitorInfoW(hmon, &mut mi);
                SetWindowPos(
                    self.hwnd,
                    HWND_TOP,
                    mi.rcMonitor.left,
                    mi.rcMonitor.top,
                    mi.rcMonitor.right - mi.rcMonitor.left,
                    mi.rcMonitor.bottom - mi.rcMonitor.top,
                    SWP_NOOWNERZORDER | SWP_FRAMECHANGED,
                );
                self.fullscreen = true;
            } else {
                let style = GetWindowLongPtrW(self.hwnd, GWL_STYLE) as u32;
                SetWindowLongPtrW(
                    self.hwnd,
                    GWL_STYLE,
                    (style | WS_OVERLAPPEDWINDOW) as isize,
                );
                let r = self.saved_window_rect;
                SetWindowPos(
                    self.hwnd,
                    HWND_TOP,
                    r.left,
                    r.top,
                    (r.right - r.left).max(640),
                    (r.bottom - r.top).max(480),
                    SWP_NOOWNERZORDER | SWP_FRAMECHANGED,
                );
                self.fullscreen = false;
            }
        }
        self.sync_action_states();
        self.relayout();
    }

    fn toggle_session_logging(&mut self) {
        let already_logging = self.active_pane_ref().map(|p| p.logger.is_some()).unwrap_or(false);
        if already_logging {
            if let Some(pane) = self.active_pane_mut() {
                if let Some(logger) = pane.logger.take() {
                    let p_str = logger.path().display().to_string();
                    logger.stop();
                    self.toast_msg = format!("已停止会话日志: {p_str}");
                }
            }
            self.sync_action_states();
            self.update_status_bar();
            return;
        }
        let default_name = self
            .active_pane_ref()
            .map(|p| format!("{}.log", p.title.replace(['\\', '/', ':', '*', '?', '"', '<', '>', '|'], "_")))
            .unwrap_or_else(|| "session.log".to_string());
        if let Some(file) = rfd::FileDialog::new()
            .set_file_name(&default_name)
            .add_filter("Log / Text", &["log", "txt"])
            .save_file()
        {
            let mut msg = None;
            if let Some(pane) = self.active_pane_mut() {
                match SessionLogger::start(&file, &pane.title) {
                    Ok(logger) => {
                        pane.logger = Some(logger);
                        msg = Some(format!("正在记录会话日志: {}", file.display()));
                    }
                    Err(e) => {
                        msg = Some(format!("创建日志文件失败: {e}"));
                    }
                }
            }
            if let Some(m) = msg {
                self.toast_msg = m;
            }
            self.sync_action_states();
            self.update_status_bar();
        }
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
            let mut dirty_panes = Vec::new();
            for idx in 0..self.panes.len() {
                if let Some(res) = self.panes[idx].engine.flush_sync_if_expired(now) {
                    let pid = self.panes[idx].pane_id;
                    self.apply_feed_side_effects(idx, res);
                    if self.is_pane_visible(pid) {
                        dirty_panes.push(pid);
                    }
                }
            }
            for pid in dirty_panes {
                self.sync_pane_snapshot(pid);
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
                            pane.send_user_bytes(bytes);
                        }
                    }
                }
            }
        }
    }

    // ==================== Synchronous Canvas Event Arbitration ====================

    fn handle_canvas_event(&mut self, pane_id: PaneId, ev: &CanvasEvent) {
        // Clicking / focusing / typing inside any split pane switches focus to that pane first!
        let should_focus = match ev {
            CanvasEvent::FocusChanged(true)
            | CanvasEvent::Key(_)
            | CanvasEvent::Utf16Char { .. } => true,
            CanvasEvent::Mouse(m) => matches!(
                m.action,
                fosterm_term::MouseAction::Down(_) | fosterm_term::MouseAction::DoubleClick(_)
            ),
            _ => false,
        };
        if matches!(ev, CanvasEvent::Key(_) | CanvasEvent::Utf16Char { .. } | CanvasEvent::Mouse(_))
            && !self.is_pane_visible(pane_id) {
            return;
        }
        if should_focus && self.is_pane_visible(pane_id) && self.active_pane_id() != Some(pane_id) {
            self.focus_split_pane(pane_id);
        }

        match ev {
            CanvasEvent::Resize { cols, rows, cell_w, cell_h } => {
                if let Some(pane) = self.pane_by_id_mut(pane_id) {
                    pane.engine.set_cell_metrics(*cell_w, *cell_h);
                    pane.resize_pty_if_changed(*cols, *rows);
                }
                self.sync_pane_snapshot(pane_id);
                if self.active_pane_id() == Some(pane_id) {
                    self.update_status_bar();
                }
            }
            CanvasEvent::FocusChanged(focused) => {
                if !*focused {
                    self.hide_autocomplete();
                }
                if let Some(pane) = self.pane_by_id_mut(pane_id) {
                    let modes = pane.engine.mode_snapshot();
                    if let Some(bytes) = pane.input.on_focus_change(*focused, &modes) {
                        pane.send_bytes(bytes);
                    }
                }
            }
            CanvasEvent::Zoom(step) => {
                self.adjust_font_zoom(*step);
            }
            CanvasEvent::CaptureLost => {
                if self.pending_paste_timer.as_ref().is_some_and(|p| p.target.pane_id == pane_id) {
                    self.cancel_right_click_paste_timer();
                }
                if let Some(pane) = self.pane_by_id_mut(pane_id) {
                    let modes = pane.engine.mode_snapshot();
                    if let Some(rel) = pane
                        .input
                        .mouse
                        .cancel_gestures(modes.mouse_tracking != fosterm_term::MouseTrackingMode::None)
                    {
                        pane.send_user_bytes(rel);
                    }
                }
            }
            CanvasEvent::Key(key_ev) => {
                // Autocomplete navigation/acceptance when popup is visible (non-TUI only).
                if key_ev.kind != KeyEventKind::Release
                    && self.autocomplete.as_ref().map(|a| a.is_visible()).unwrap_or(false)
                {
                    match key_ev.code {
                        KeyCode::Down => {
                            if let Some(ac) = self.autocomplete.as_ref() {
                                ac.move_selection(1);
                            }
                            return;
                        }
                        KeyCode::Up => {
                            if let Some(ac) = self.autocomplete.as_ref() {
                                ac.move_selection(-1);
                            }
                            return;
                        }
                        KeyCode::Tab => {
                            self.accept_autocomplete();
                            return;
                        }
                        KeyCode::Escape => {
                            self.hide_autocomplete();
                            return;
                        }
                        _ => {}
                    }
                }

                let global_in = self.settings.input.clone();
                let mut completed_cmd: Option<String> = None;
                let mut need_copy = false;
                let mut need_paste = false;
                let mut need_redraw = false;
                let mut blocked_ro = false;
                let mut refresh_ac = false;

                if let Some(pane) = self.pane_by_id_mut(pane_id) {
                    let modes = pane.engine.mode_snapshot();
                    let eff = pane.effective_input_settings(&global_in);
                    let has_sel = pane.selection.has_selection();
                    let (decision, cmd) = pane.input.handle_key(*key_ev, &modes, &eff, has_sel);
                    completed_cmd = cmd;
                    match decision {
                        KeyDecision::SendBytes(bytes) => {
                            if pane.read_only {
                                blocked_ro = true;
                            } else {
                                pane.engine.scroll_to_bottom();
                                if pane.selection.has_selection() {
                                    pane.selection.clear();
                                    need_redraw = true;
                                }
                                pane.send_user_bytes(bytes);
                                if key_ev.code == KeyCode::Backspace {
                                    refresh_ac = true;
                                }
                            }
                        }
                        KeyDecision::LocalCopy => need_copy = true,
                        KeyDecision::LocalPaste => need_paste = true,
                        KeyDecision::None => {}
                    }
                }

                if blocked_ro {
                    self.toast_msg = "当前标签处于只读模式（编辑 → 只读模式 可解除）".to_string();
                    self.update_status_bar();
                }
                if need_copy {
                    self.copy_active_selection();
                }
                if need_paste {
                    self.paste_into_active_pane();
                }
                if let Some(cmd) = completed_cmd {
                    self.hide_autocomplete();
                    if self.settings.autocomplete_enabled {
                        let _ = self.storage.record_command_history(&cmd);
                    }
                } else if refresh_ac {
                    self.refresh_autocomplete();
                } else if key_ev.kind != KeyEventKind::Release {
                    self.hide_autocomplete();
                }
                if need_redraw {
                    self.sync_pane_snapshot(pane_id);
                }
            }
            CanvasEvent::Utf16Char { unit } => {
                let mut need_redraw = false;
                let mut blocked_ro = false;
                let mut typed = false;
                if let Some(pane) = self.pane_by_id_mut(pane_id) {
                    if let Some(ch) = pane.input.feed_utf16_unit(*unit) {
                        if pane.read_only {
                            blocked_ro = true;
                        } else {
                            let mut buf = [0u8; 4];
                            let s = ch.encode_utf8(&mut buf);
                            let modes = pane.engine.mode_snapshot();
                            pane.input.record_text_input(s, &modes);
                            pane.engine.scroll_to_bottom();
                            if pane.selection.has_selection() {
                                pane.selection.clear();
                                need_redraw = true;
                            }
                            pane.send_user_text(s);
                            typed = true;
                        }
                    }
                }
                if blocked_ro {
                    self.toast_msg = "当前标签处于只读模式（编辑 → 只读模式 可解除）".to_string();
                    self.update_status_bar();
                }
                if need_redraw {
                    self.sync_pane_snapshot(pane_id);
                }
                if typed {
                    self.refresh_autocomplete();
                }
            }
            CanvasEvent::Mouse(mouse_ev) => {
                let global_in = self.settings.input.clone();
                let decision = if let Some(pane) = self.pane_by_id_mut(pane_id) {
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
                            if let Some(pane) = self.pane_by_id_mut(pane_id) {
                                pane.send_user_bytes(bytes);
                            }
                        }
                        MouseDecision::LocalStartSelection(cell) => {
                            if let Some(pane) = self.pane_by_id_mut(pane_id) {
                                pane.selection.anchor = Some(cell);
                                pane.selection.current = Some(cell);
                            }
                            self.sync_pane_snapshot(pane_id);
                        }
                        MouseDecision::LocalUpdateSelection(cell) => {
                            if let Some(pane) = self.pane_by_id_mut(pane_id) {
                                if pane.selection.anchor.is_none() {
                                    pane.selection.anchor = Some(cell);
                                }
                                pane.selection.current = Some(cell);
                            }
                            self.sync_pane_snapshot(pane_id);
                        }
                        MouseDecision::LocalEndSelection | MouseDecision::LocalPaste
                        | MouseDecision::LocalContextMenu(_) | MouseDecision::ScheduleRightClickPaste { .. }
                            if self.active_pane_id() != Some(pane_id) => return,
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
                            if let Some(pane) = self.pane_by_id_mut(pane_id) {
                                pane.engine.scroll_display(lines);
                            }
                            self.sync_pane_snapshot(pane_id);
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
        self.hide_autocomplete();
        let Some(text) = clipboard_get_text(self.hwnd) else {
            return;
        };
        if text.is_empty() {
            return;
        }
        let Some((read_only, bracketed, encoding)) = self
            .active_pane_ref()
            .map(|p| (p.read_only, p.engine.is_bracketed_paste(), p.encoding()))
        else {
            return;
        };
        if read_only {
            self.toast_msg = "当前标签处于只读模式，已阻止粘贴".to_string();
            self.update_status_bar();
            return;
        }

        // Bracketed paste (?2004h) ALWAYS sends one sanitized atomic transaction (never split lines!).
        if bracketed {
            if let Some(pane) = self.active_pane_mut() {
                pane.engine.scroll_to_bottom();
                let sanitized = text.replace("\x1b[201~", "").replace("\x1b[200~", "");
                let mut payload = b"\x1b[200~".to_vec();
                payload.extend_from_slice(&encode_text_for_encoding(&sanitized, encoding));
                payload.extend_from_slice(b"\x1b[201~");
                pane.send_user_bytes(payload);
            }
            return;
        }

        // Multi-line plain paste -> show preview & optional paced line-delay dialog (Task 2.3).
        let is_multiline = text.contains('\n') || text.contains('\r');
        if is_multiline {
            let Some(choice) = show_multiline_paste_dialog(self.hinst, self.hwnd, &text) else {
                return;
            };
            if choice.text.is_empty() {
                return;
            }
            if choice.line_delay_ms == 0 {
                if let Some(pane) = self.active_pane_mut() {
                    pane.engine.scroll_to_bottom();
                    let norm = choice.text.replace("\r\n", "\r").replace('\n', "\r");
                    pane.send_user_text(&norm);
                }
            } else {
                let norm = choice.text.replace("\r\n", "\n").replace('\r', "\n");
                let has_trailing_nl = norm.ends_with('\n');
                let lines: Vec<String> = norm.split('\n').map(|s| s.to_string()).collect();
                let cancel = Arc::new(AtomicBool::new(false));
                let Some((tr, alive)) = self.active_pane_mut().and_then(|p| {
                    p.cancel_paced_paste();
                    p.paced_paste_cancel = Some(cancel.clone());
                    p.engine.scroll_to_bottom();
                    p.transport.clone().map(|t| (t, p.write_token.clone()))
                }) else {
                    return;
                };
                self.toast_msg = format!("正在逐行粘贴 {} 行（每行间隔 {} ms）...", lines.len(), choice.line_delay_ms);
                self.sync_action_states();
                self.update_status_bar();
                let delay = choice.line_delay_ms;
                self.rt.spawn(async move {
                    let total = lines.len();
                    for (i, line) in lines.into_iter().enumerate() {
                        if !alive.load(Ordering::Acquire) || cancel.load(Ordering::Acquire) {
                            break;
                        }
                        if i == total - 1 && line.is_empty() && has_trailing_nl {
                            break;
                        }
                        let mut seg = encode_text_for_encoding(&line, encoding);
                        if i + 1 < total || has_trailing_nl {
                            seg.push(b'\r');
                        }
                        if !tr.send_guarded(seg, &alive).await {
                            break;
                        }
                        if i + 1 < total {
                            tokio::time::sleep(std::time::Duration::from_millis(delay)).await;
                        }
                    }
                });
            }
            return;
        }

        if let Some(pane) = self.active_pane_mut() {
            pane.engine.scroll_to_bottom();
            let bytes = encode_paste_bytes(&text, false);
            if encoding == TextEncoding::Gbk {
                pane.send_user_text(&text);
            } else {
                pane.send_user_bytes(bytes);
            }
        }
    }

    fn show_terminal_context_menu(&mut self) {
        let is_ro = self.active_pane_ref().map(|p| p.read_only).unwrap_or(false);
        let mut pt = POINT { x: 0, y: 0 };
        unsafe {
            GetCursorPos(&mut pt);
            let pop = CreatePopupMenu();
            append_menu_item(pop, IDM_CTX_TERM_COPY, "复制选中 (Ctrl+Shift+C)");
            append_menu_item(pop, IDM_CTX_TERM_PASTE, "粘贴 (Ctrl+Shift+V)");
            append_menu_item(pop, IDM_EDIT_COPY_ALL, "复制全部缓冲");
            AppendMenuW(pop, MF_SEPARATOR, 0, ptr::null());
            append_menu_item(pop, IDM_EDIT_FIND, &self.bindings.label(5, "查找..."));
            append_menu_item(pop, IDM_EDIT_CLEAR, "清屏并清空回滚");
            AppendMenuW(pop, MF_SEPARATOR, 0, ptr::null());
            append_menu_item(
                pop,
                IDM_EDIT_READONLY,
                if is_ro { "解除只读模式" } else { "启用只读模式" },
            );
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
                other => self.handle_command(other, 0),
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
        let bc_h = if self.show_broadcast_bar { s(94) } else { 0 };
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
        let body_bottom = (h - status_h - qcmd_h - bc_h).max(body_top + s(80));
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

        let find_h = if self.find_bar_visible { s(28) } else { 0 };
        unsafe {
            MoveWindow(self.tab_strip, center_left, body_top, center_w, tab_h, 1);
            if self.find_bar_visible {
                let fy = body_top + tab_h + s(3);
                let bh = s(22);
                let close_w = s(24);
                let count_w = s(52);
                let nav_w = s(52);
                let case_w = s(86);
                let edit_w = (center_w - s(24) - close_w - count_w - nav_w * 2 - case_w).max(s(80));
                let mut fx = center_left + s(4);
                MoveWindow(self.find_edit, fx, fy, edit_w, bh, 1);
                fx += edit_w + s(4);
                MoveWindow(self.find_case_chk, fx, fy, case_w, bh, 1);
                fx += case_w + s(4);
                MoveWindow(self.find_prev_btn, fx, fy, nav_w, bh, 1);
                fx += nav_w + s(3);
                MoveWindow(self.find_next_btn, fx, fy, nav_w, bh, 1);
                fx += nav_w + s(4);
                MoveWindow(self.find_count_lbl, fx, fy + s(3), count_w, bh, 1);
                MoveWindow(self.find_close_btn, center_left + center_w - close_w - s(4), fy, close_w, bh, 1);
            }
            self.center_canvas_rc = RECT {
                left: center_left,
                top: body_top + tab_h + find_h,
                right: center_left + center_w,
                bottom: body_top + tab_h + find_h + (body_h - tab_h - find_h).max(40),
            };
        }

        self.layout_visible_canvases();
        self.layout_broadcast_bar(w, body_bottom, bc_h, dpi);
        self.layout_quick_cmd_bar(w, body_bottom + bc_h, qcmd_h, dpi);

        unsafe {
            MoveWindow(self.status_bar, 0, h - status_h, w, status_h, 1);
            InvalidateRect(self.hwnd, ptr::null(), 1);
        }
    }

    fn layout_broadcast_bar(&self, w: i32, top: i32, bar_h: i32, dpi: u32) {
        let show = self.show_broadcast_bar && bar_h > 0;
        let sw = if show { SW_SHOW } else { SW_HIDE };
        for &h in &[
            self.bc_scope_combo,
            self.bc_count_lbl,
            self.bc_delay_lbl,
            self.bc_delay_edit,
            self.bc_hex_chk,
            self.bc_esc_chk,
            self.bc_send_btn,
            self.bc_stop_btn,
            self.bc_input_edit,
        ] {
            unsafe { ShowWindow(h, sw) };
        }
        if !show {
            return;
        }
        let s = |v| scale_px(v, dpi);
        let pad = s(6);
        let y1 = top + s(4);
        let bh = s(22);
        unsafe {
            let mut x = pad;
            let scope_w = s(172);
            MoveWindow(self.bc_scope_combo, x, y1, scope_w, s(160), 1);
            x += scope_w + s(6);
            let cnt_w = s(156);
            MoveWindow(self.bc_count_lbl, x, y1 + s(3), cnt_w, bh, 1);
            x += cnt_w + s(6);
            MoveWindow(self.bc_delay_lbl, x, y1 + s(3), s(68), bh, 1);
            x += s(70);
            MoveWindow(self.bc_delay_edit, x, y1, s(46), bh, 1);
            x += s(52);
            MoveWindow(self.bc_hex_chk, x, y1, s(46), bh, 1);
            x += s(50);
            MoveWindow(self.bc_esc_chk, x, y1, s(50), bh, 1);

            let stop_w = s(48);
            let send_w = s(74);
            MoveWindow(self.bc_stop_btn, w - pad - stop_w, y1, stop_w, bh, 1);
            MoveWindow(self.bc_send_btn, w - pad - stop_w - s(4) - send_w, y1, send_w, bh, 1);

            let y2 = y1 + bh + s(4);
            let input_h = (bar_h - bh - s(12)).max(s(40));
            MoveWindow(self.bc_input_edit, pad, y2, (w - pad * 2).max(120), input_h, 1);
        }
    }

    fn toggle_broadcast_bar(&mut self, show: bool) {
        self.show_broadcast_bar = show;
        self.sync_menu_checks();
        self.sync_action_states();
        self.update_broadcast_target_label();
        self.relayout();
        if show {
            unsafe { SetFocus(self.bc_input_edit) };
        } else {
            self.focus_active_canvas();
        }
    }

    fn current_broadcast_scope(&self) -> BroadcastScope {
        let idx = unsafe { SendMessageW(self.bc_scope_combo, CB_GETCURSEL, 0, 0) };
        BroadcastScope::from_index(idx.max(0) as usize)
    }

    fn update_broadcast_target_label(&self) {
        if self.bc_count_lbl.is_null() {
            return;
        }
        let scope = self.current_broadcast_scope();
        let tab_panes = self
            .workspaces
            .get(self.active_tab)
            .map(|w| w.pane_ids())
            .unwrap_or_default();
        let summary = select_broadcast_targets(scope, self.active_pane_id(), &tab_panes, &self.panes);
        let mut lbl = format!("有效目标: {} 个", summary.targets.len());
        let mut notes = Vec::new();
        if summary.skipped_tui > 0 {
            notes.push(format!("TUI:{}", summary.skipped_tui));
        }
        if summary.skipped_readonly > 0 {
            notes.push(format!("只读:{}", summary.skipped_readonly));
        }
        if summary.skipped_disconnected > 0 {
            notes.push(format!("断开:{}", summary.skipped_disconnected));
        }
        if !notes.is_empty() {
            lbl.push_str(&format!(" (跳过 {})", notes.join(" ")));
        }
        set_window_text(self.bc_count_lbl, &lbl);
    }

    fn stop_broadcast(&mut self) {
        if let Some(cancel) = self.broadcast_cancel.take() {
            cancel.store(true, Ordering::Release);
            self.toast_msg = "已停止正在进行的广播发送".to_string();
            self.update_status_bar();
        }
    }

    fn send_broadcast_command(&mut self) {
        let raw = get_window_text(self.bc_input_edit);
        let scope = self.current_broadcast_scope();
        let tab_panes = self
            .workspaces
            .get(self.active_tab)
            .map(|w| w.pane_ids())
            .unwrap_or_default();
        let summary = select_broadcast_targets(scope, self.active_pane_id(), &tab_panes, &self.panes);
        self.update_broadcast_target_label();

        if summary.targets.is_empty() {
            // Preserve input text & do NOT record history when there are zero valid receivers!
            self.toast_msg = format!(
                "广播未发送：无有效目标（跳过 断开:{} 只读:{} TUI:{}）",
                summary.skipped_disconnected, summary.skipped_readonly, summary.skipped_tui
            );
            self.update_status_bar();
            return;
        }

        let hex_mode =
            unsafe { SendMessageW(self.bc_hex_chk, BM_GETCHECK, 0, 0) == BST_CHECKED as isize };
        let parse_esc =
            unsafe { SendMessageW(self.bc_esc_chk, BM_GETCHECK, 0, 0) == BST_CHECKED as isize };
        let delay_ms = get_window_text(self.bc_delay_edit)
            .trim()
            .parse::<u64>()
            .unwrap_or(0)
            .min(10_000);

        let steps = match build_broadcast_steps(&raw, hex_mode, parse_esc, delay_ms) {
            Ok(s) => s,
            Err(e) => {
                self.toast_msg = format!("命令格式错误: {e}");
                self.update_status_bar();
                return;
            }
        };

        // Record each original line into command history only after target lock & validation succeed.
        if !hex_mode && self.settings.autocomplete_enabled {
            let norm = raw.replace("\r\n", "\n").replace('\r', "\n");
            for line in norm.split('\n') {
                let t = line.trim();
                if !t.is_empty() {
                    let _ = self.storage.record_command_history(t);
                }
            }
        }

        self.stop_broadcast();
        let cancel = Arc::new(AtomicBool::new(false));
        self.broadcast_cancel = Some(cancel.clone());
        let target_count = summary.targets.len();
        let target_names: String = summary
            .targets
            .iter()
            .take(3)
            .map(|t| t.title.as_str())
            .collect::<Vec<_>>()
            .join(", ");
        let suffix = if target_count > 3 { " 等" } else { "" };
        let targets = summary.targets;

        set_window_text(self.bc_input_edit, "");
        self.toast_msg = format!(
            "已向 {target_count} 个目标 [{target_names}{suffix}] 提交 {} 步命令（跳过 断开:{} 只读:{} TUI:{}）",
            steps.len(),
            summary.skipped_disconnected,
            summary.skipped_readonly,
            summary.skipped_tui
        );
        self.update_status_bar();

        self.rt.spawn(async move {
            for step in steps {
                if cancel.load(Ordering::Acquire) {
                    break;
                }
                if step.delay_ms > 0 {
                    tokio::time::sleep(std::time::Duration::from_millis(step.delay_ms)).await;
                }
                if cancel.load(Ordering::Acquire) {
                    break;
                }
                for target in &targets {
                    // Connection-epoch guard: if target closed or reconnected mid-sequence, stop sending to it!
                    if !target.write_token.load(Ordering::Acquire) {
                        continue;
                    }
                    let encoded = step.payload.encode_for(target.encoding);
                    if !encoded.is_empty() {
                        let _ = target.transport.send_guarded(encoded, &target.write_token).await;
                    }
                }
            }
        });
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
                (self.sftp_btn_home, s(22)),
                (self.sftp_btn_up, s(22)),
                (self.sftp_btn_refresh, s(38)),
                (self.sftp_btn_locate, s(38)),
                (self.sftp_btn_hidden, s(24)),
                (self.sftp_btn_connect, s(50)),
                (self.sftp_btn_swap, s(24)),
            ] {
                MoveWindow(btn, x, y1, bw, bh, 1);
                x += bw + s(3);
            }

            let y2 = y1 + bh + s(3);
            let mut x2 = pad;
            for &(btn, bw) in &[
                (self.sftp_btn_upload, s(42)),
                (self.sftp_btn_upload_dir, s(52)),
                (self.sftp_btn_download, s(42)),
                (self.sftp_btn_mkdir, s(46)),
                (self.sftp_btn_queue, s(42)),
            ] {
                MoveWindow(btn, x2, y2, bw, bh, 1);
                x2 += bw + s(3);
            }

            let y3 = y2 + bh + s(4);
            let go_w = s(38);
            MoveWindow(self.sftp_path_edit, pad, y3, (w - pad * 3 - go_w).max(40), bh, 1);
            MoveWindow(self.sftp_btn_go, w - pad - go_w, y3, go_w, bh, 1);

            let show_queue_bar = self
                .active_pane_ref()
                .map(|t| t.sftp.queue.has_active_work() || t.sftp.queue.failed_count() > 0)
                .unwrap_or(false);
            let footer_h = if show_queue_bar { s(48) } else { s(22) };
            let list_top = y3 + bh + s(4);
            let list_h = (h - list_top - footer_h - pad).max(40);
            MoveWindow(self.sftp_list, pad, list_top, (w - pad * 2).max(40), list_h, 1);

            let fy = list_top + list_h + s(4);
            MoveWindow(self.sftp_prog_lbl, pad, fy, (w - pad * 2).max(40), s(18), 1);
            if show_queue_bar {
                ShowWindow(self.sftp_prog_bar, SW_SHOW);
                ShowWindow(self.sftp_btn_pause, SW_SHOW);
                ShowWindow(self.sftp_btn_retry, SW_SHOW);
                ShowWindow(self.sftp_btn_cancel, SW_SHOW);
                let btn_w = s(40);
                let right_btns = btn_w * 3 + s(6);
                MoveWindow(
                    self.sftp_prog_bar,
                    pad,
                    fy + s(20),
                    (w - pad * 3 - right_btns).max(36),
                    s(18),
                    1,
                );
                let bx = w - pad - right_btns;
                MoveWindow(self.sftp_btn_pause, bx, fy + s(19), btn_w, s(20), 1);
                MoveWindow(self.sftp_btn_retry, bx + btn_w + s(3), fy + s(19), btn_w, s(20), 1);
                MoveWindow(self.sftp_btn_cancel, bx + (btn_w + s(3)) * 2, fy + s(19), btn_w, s(20), 1);
            } else {
                ShowWindow(self.sftp_prog_bar, SW_HIDE);
                ShowWindow(self.sftp_btn_pause, SW_HIDE);
                ShowWindow(self.sftp_btn_retry, SW_HIDE);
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
            ShowWindow(self.qcmd_btn_manage, sw);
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
        let mgr_w = s(42);
        let overflow_w = s(26);

        unsafe {
            MoveWindow(self.qcmd_group_combo, pad, y, combo_w, s(200), 1);
            MoveWindow(self.qcmd_btn_add, pad * 2 + combo_w, y, add_w, bh, 1);
            MoveWindow(self.qcmd_btn_manage, pad * 3 + combo_w + add_w, y, mgr_w, bh, 1);
        }

        let mut x = pad * 4 + combo_w + add_w + mgr_w;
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
        self.settings.sidebars_swapped = self.left_panel == SidePanelKind::Sftp;
        self.settings.left_sidebar_width = self.left_w;
        self.settings.right_sidebar_width = self.right_w;
        let _ = self.storage.save_settings(&self.settings);
        self.toast_msg = tr(
            self.settings.language,
            "已互换左右侧栏位置",
            "Swapped left and right sidebars",
        )
        .to_string();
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

        // True multi-level hierarchical group tree (`Prod/Core/Router` -> nested folder nodes, Task 1.2).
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
                s.group.trim().trim_matches('/').to_string()
            };
            grouped.entry(grp).or_default().push(s);
        }

        let mut folder_handles: HashMap<String, isize> = HashMap::new();
        let mut all_folders: Vec<isize> = Vec::new();

        for (grp_path, list) in grouped {
            let mut parent = TVI_ROOT;
            let mut acc_path = String::new();
            for part in grp_path.split('/').filter(|p| !p.trim().is_empty()) {
                let seg = part.trim();
                if !acc_path.is_empty() {
                    acc_path.push('/');
                }
                acc_path.push_str(seg);
                if let Some(&existing_h) = folder_handles.get(&acc_path) {
                    parent = existing_h;
                } else {
                    let h_folder = tv_insert_item(self.sess_tree, parent, seg);
                    folder_handles.insert(acc_path.clone(), h_folder);
                    all_folders.push(h_folder);
                    parent = h_folder;
                }
            }
            for s in list {
                let tag = match s.protocol {
                    Protocol::Ssh => "[SSH]",
                    Protocol::Telnet => "[TLN]",
                    Protocol::RLogin => "[RLG]",
                    Protocol::Serial => "[COM]",
                    Protocol::LocalShell => "[LOC]",
                    Protocol::Rdp => "[RDP]",
                    Protocol::Web => "[WEB]",
                };
                let label = format!("{tag} {}", s.name);
                let h_item = tv_insert_item(self.sess_tree, parent, &label);
                self.tree_item_to_session.insert(h_item, s.id.clone());
            }
        }

        for h_folder in all_folders {
            unsafe {
                SendMessageW(self.sess_tree, TVM_EXPAND, TVE_EXPAND as usize, h_folder);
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
        let Some((transport, alive_token, read_only, encoding)) = self
            .active_pane_ref()
            .and_then(|p| {
                p.transport
                    .clone()
                    .map(|tr| (tr, p.write_token.clone(), p.read_only, p.encoding()))
            })
        else {
            self.toast_msg = "当前标签未连接，无法发送快捷命令".to_string();
            self.update_status_bar();
            return;
        };
        if read_only {
            self.toast_msg = "当前标签处于只读模式，已阻止发送快捷命令".to_string();
            self.update_status_bar();
            return;
        }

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
                if !step.payload.is_empty() {
                    let payload = if encoding == TextEncoding::Gbk {
                        match std::str::from_utf8(&step.payload) {
                            Ok(s) => encode_text_for_encoding(s, encoding),
                            Err(_) => step.payload,
                        }
                    } else {
                        step.payload
                    };
                    if !transport.send_guarded(payload, &alive_token).await {
                        break;
                    }
                }
            }
        });
        self.focus_active_canvas();
    }

    // ==================== Pane / Tab / Split Workspace Lifecycle ====================

    fn build_ssh_connect_params(
        &self,
        session: &SessionConfig,
        override_password: Option<String>,
        cols: u16,
        rows: u16,
        force_auto_sftp: bool,
        jump_host: Option<Box<SshConnectParams>>,
    ) -> SshConnectParams {
        let port = if session.port == 0 { 22 } else { session.port };
        let expected_host_fingerprint = self
            .storage
            .get_known_host(&session.host, port)
            .ok()
            .flatten()
            .map(|r| r.fingerprint);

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

        SshConnectParams {
            host: session.host.clone(),
            port,
            username: if session.username.is_empty() {
                "root".to_string()
            } else {
                session.username.clone()
            },
            auth_method: session.auth_method,
            password,
            private_key_path: session.private_key_path.clone(),
            passphrase,
            expected_host_fingerprint,
            term_type: normalize_term_type(&session.term_type),
            keepalive_secs: self.settings.ssh_keepalive_secs,
            cols,
            rows,
            auto_open_sftp: force_auto_sftp || self.settings.auto_connect_sftp,
            jump_host,
            local_forwards: session.local_forwards.clone(),
        }
    }

    fn spawn_transport_for_session(
        &self,
        session: &SessionConfig,
        override_password: Option<String>,
        cols: u16,
        rows: u16,
        force_auto_sftp: bool,
    ) -> (
        Option<fosterm_net::TransportHandle>,
        Option<mpsc::Receiver<TransportEvent>>,
        TabStatus,
        String,
    ) {
        let wake = self.wake_callback();
        let term_type = normalize_term_type(&session.term_type);
        match session.protocol {
            Protocol::LocalShell => match spawn_local_shell(
                session.local_shell.clone(),
                term_type,
                cols,
                rows,
                wake,
            ) {
                Ok((h, rx)) => (
                    Some(h),
                    Some(rx),
                    TabStatus::Connected,
                    format!("本地终端已就绪 ({})", session.local_shell.program),
                ),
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
            Protocol::Telnet => {
                let port = if session.port == 0 { 23 } else { session.port };
                let params = TelnetConnectParams {
                    host: session.host.clone(),
                    port,
                    term_type,
                    cols,
                    rows,
                };
                let (h, rx) = spawn_telnet(self.rt.handle(), params, wake);
                (
                    Some(h),
                    Some(rx),
                    TabStatus::Connecting,
                    format!("正在连接 Telnet {}:{}...", session.host, port),
                )
            }
            Protocol::RLogin => {
                let port = if session.port == 0 { 513 } else { session.port };
                let user = if session.username.is_empty() {
                    "root".to_string()
                } else {
                    session.username.clone()
                };
                let params = RLoginConnectParams {
                    host: session.host.clone(),
                    port,
                    local_user: user.clone(),
                    remote_user: user.clone(),
                    term_type,
                    cols,
                    rows,
                };
                let (h, rx) = spawn_rlogin(self.rt.handle(), params, wake);
                (
                    Some(h),
                    Some(rx),
                    TabStatus::Connecting,
                    format!("正在连接 RLogin {}@{}:{}...", user, session.host, port),
                )
            }
            Protocol::Ssh => {
                let route = match session.ssh_route(&self.sessions) {
                    Ok(route) => route,
                    Err(e) => return (None, None, TabStatus::Disconnected, e),
                };
                let mut jump_host = None;
                for gateway in route.into_iter().skip(1).rev() {
                    jump_host = Some(Box::new(self.build_ssh_connect_params(
                        gateway, None, cols, rows, false, jump_host,
                    )));
                }
                let params = self.build_ssh_connect_params(
                    session, override_password, cols, rows, force_auto_sftp, jump_host,
                );
                let via = if params.jump_host.is_some() { " (经跳板机)" } else { "" };
                let status_line = format!(
                    "正在连接 {}@{}:{}{via}...",
                    params.username, params.host, params.port
                );
                let (h, rx) = spawn_ssh(self.rt.handle(), params, wake);
                (Some(h), Some(rx), TabStatus::Connecting, status_line)
            }
            Protocol::Rdp | Protocol::Web => (
                None,
                None,
                TabStatus::Disconnected,
                "外部远程桌面/Web 会话".to_string(),
            ),
        }
    }

    fn create_pane(
        &mut self,
        session: &SessionConfig,
        override_password: Option<String>,
        initial_rect: RECT,
        sftp_only_tab: bool,
    ) -> PaneId {
        let pane_id = PaneId(self.next_pane_id);
        self.next_pane_id += 1;
        let epoch = ConnectionEpoch(self.next_epoch);
        self.next_epoch += 1;

        let canvas_hwnd = create_canvas_window(
            self.hinst,
            self.hwnd,
            Box::new(CanvasState::new(
                self.hwnd,
                pane_id.0,
                self.settings.font_family.clone(),
                self.settings.font_size.round() as i32,
            )),
        );
        unsafe {
            MoveWindow(
                canvas_hwnd,
                initial_rect.left,
                initial_rect.top,
                (initial_rect.right - initial_rect.left).max(120),
                (initial_rect.bottom - initial_rect.top).max(80),
                0,
            );
        }

        let (cols, rows, cell_w, cell_h) = canvas_state_mut(canvas_hwnd)
            .map(|cs| {
                let (c, r) = cs.measure_grid(canvas_hwnd);
                (c as usize, r as usize, cs.cell_w.max(1) as u16, cs.cell_h.max(1) as u16)
            })
            .unwrap_or((100, 30, 8, 16));

        let mut engine = TerminalEngine::new(cols, rows, self.settings.scrollback_lines);
        engine.set_cell_metrics(cell_w, cell_h);
        if sftp_only_tab {
            let banner = format!(
                "\x1b[36m[独立 SFTP 会话] {} ({}@{}:{})\x1b[0m\r\n\
                 SFTP 子系统正在自动连接，文件浏览/上传/下载/批量队列请直接在侧边 SFTP 面板操作。\r\n\r\n",
                session.name, session.username, session.host, session.port
            );
            let _ = engine.feed(banner.as_bytes());
        }

        let term_type = normalize_term_type(&session.term_type);
        let (transport, event_rx, status, status_text) = self.spawn_transport_for_session(
            session,
            override_password,
            cols as u16,
            rows as u16,
            sftp_only_tab,
        );

        let saved_session_id = if self.sessions.iter().any(|s| s.id == session.id) {
            let _ = self.storage.mark_session_connected(&session.id);
            self.refresh_recent_menu();
            Some(session.id.clone())
        } else {
            None
        };
        let title = if sftp_only_tab {
            format!("[SFTP] {}", session.name)
        } else {
            session.name.clone()
        };
        let pane = TerminalPane {
            pane_id,
            epoch,
            canvas_hwnd,
            alive_token: Arc::new(AtomicBool::new(true)),
            write_token: Arc::new(AtomicBool::new(true)),
            session_id: saved_session_id,
            launch_config: session.clone(),
            title,
            protocol: session.protocol,
            term_type,
            status,
            status_text,
            engine,
            decoder: StreamDecoder::new(TextEncoding::from_name(&session.encoding)),
            input: PaneInputState::new(),
            input_overrides: session.input_overrides.clone(),
            selection: PaneSelection::default(),
            read_only: false,
            logger: None,
            paced_paste_cancel: None,
            search_matches: Vec::new(),
            active_match: None,
            transport,
            event_rx,
            sftp: TabSftpState::new(),
            sftp_only_tab,
            quick_cmd_group: session.quick_cmd_group.clone(),
            last_pty_size: (cols as u16, rows as u16),
        };
        self.panes.push(pane);
        pane_id
    }

    fn open_session(&mut self, session: &SessionConfig, override_password: Option<String>) {
        self.open_session_at(session, override_password, self.workspaces.len());
    }

    fn open_session_at(
        &mut self,
        session: &SessionConfig,
        override_password: Option<String>,
        insert_idx: usize,
    ) {
        match session.protocol {
            Protocol::Rdp => {
                match launch_rdp_session(session) {
                    Ok(_) => {
                        if self.sessions.iter().any(|s| s.id == session.id) {
                            let _ = self.storage.mark_session_connected(&session.id);
                            self.refresh_recent_menu();
                        }
                        self.toast_msg = format!(
                            "已使用统一 RDP 参数启动远程桌面: {}:{}",
                            session.host,
                            if session.port == 0 { 3389 } else { session.port }
                        );
                    }
                    Err(e) => {
                        self.toast_msg = e;
                    }
                }
                self.update_status_bar();
                return;
            }
            Protocol::Web => {
                match launch_web_session(&session.host) {
                    Ok(msg) => {
                        if self.sessions.iter().any(|s| s.id == session.id) {
                            let _ = self.storage.mark_session_connected(&session.id);
                            self.refresh_recent_menu();
                        }
                        self.toast_msg = msg;
                    }
                    Err(e) => {
                        self.toast_msg = e;
                    }
                }
                self.update_status_bar();
                return;
            }
            _ => {}
        }

        let rc = self.center_canvas_rc;
        let pane_id = self.create_pane(session, override_password, rc, false);
        let pos = insert_idx.min(self.workspaces.len());
        self.workspaces.insert(pos, TabWorkspace::new(pane_id));
        self.activate_tab(pos);
    }

    /// Open a dedicated standalone SFTP tab for an SSH session (Task 4.1).
    fn open_standalone_sftp_tab(&mut self, session: &SessionConfig) {
        if session.protocol != Protocol::Ssh {
            self.toast_msg = "独立 SFTP 标签仅支持 SSH 会话".to_string();
            self.update_status_bar();
            return;
        }
        // Make sure the SFTP panel is visible & comfortably wide.
        if self.right_panel == SidePanelKind::Sftp {
            self.show_right = true;
            self.right_w = self.right_w.max(360);
        } else {
            self.show_left = true;
            self.left_w = self.left_w.max(360);
        }
        self.sync_menu_checks();
        self.relayout();
        let rc = self.center_canvas_rc;
        let pane_id = self.create_pane(session, None, rc, true);
        let pos = self.workspaces.len();
        self.workspaces.insert(pos, TabWorkspace::new(pane_id));
        self.toast_msg = format!("已打开独立 SFTP 标签「{}」", session.name);
        self.activate_tab(pos);
    }

    /// Split the currently focused pane right or down (clones session launch config, Task 3.1).
    fn split_focused_pane(&mut self, orientation: SplitOrientation) {
        if self.workspaces.is_empty() {
            let s = SessionConfig::new_local("PowerShell");
            self.open_session(&s, None);
            return;
        }
        let cfg = self
            .active_pane_ref()
            .map(|p| p.launch_config.clone())
            .unwrap_or_else(|| SessionConfig::new_local("PowerShell"));
        let prev_focus = self.active_pane_id();
        if let Some(prev_id) = prev_focus {
            if let Some(old) = self.pane_by_id_mut(prev_id) {
                let modes = old.engine.mode_snapshot();
                let bytes = old.input.on_deactivate_view(&modes);
                old.send_bytes(bytes);
            }
        }
        let new_pid = self.create_pane(&cfg, None, self.center_canvas_rc, false);
        if let Some(ws) = self.workspaces.get_mut(self.active_tab) {
            ws.split_focused(new_pid, orientation);
        }
        self.layout_visible_canvases();
        self.sync_tab_strip();
        self.sync_action_states();
        self.sync_active_tab_quick_group();
        self.refresh_sftp_list_ui();
        self.update_broadcast_target_label();
        self.sync_canvas_snapshot();
        self.update_status_bar();
        self.focus_active_canvas();
    }

    /// Merge the right-adjacent tab into the current tab as a split without interrupting connections!
    fn merge_next_tab_into_current(&mut self) {
        if self.active_tab + 1 >= self.workspaces.len() {
            self.toast_msg = "右侧没有可合并的标签页".to_string();
            self.update_status_bar();
            return;
        }
        let next_ws = self.workspaces.remove(self.active_tab + 1);
        if let Some(cur_ws) = self.workspaces.get_mut(self.active_tab) {
            cur_ws.merge_right(next_ws.root, next_ws.focused_pane);
        }
        self.layout_visible_canvases();
        self.sync_tab_strip();
        self.sync_action_states();
        self.sync_active_tab_quick_group();
        self.refresh_sftp_list_ui();
        self.update_broadcast_target_label();
        self.sync_canvas_snapshot();
        self.toast_msg = "已合并右侧标签为分屏（连接保持不断开）".to_string();
        self.update_status_bar();
        self.focus_active_canvas();
    }

    /// Detach the currently focused split pane back into an independent tab without reconnecting!
    fn detach_focused_pane_to_new_tab(&mut self) {
        let Some(ws) = self.workspaces.get(self.active_tab) else {
            return;
        };
        if !ws.is_split() {
            return;
        }
        let detached_id = ws.focused_pane;
        if let Some(ws_mut) = self.workspaces.get_mut(self.active_tab) {
            ws_mut.remove_pane(detached_id);
        }
        let insert_at = self.active_tab + 1;
        self.workspaces.insert(insert_at, TabWorkspace::new(detached_id));
        self.toast_msg = "已将当前分屏拆出为独立标签（连接保持不断开）".to_string();
        self.activate_tab(insert_at);
    }

    /// Close only the focused pane inside a split tab (or close the whole tab if single pane).
    fn close_focused_pane(&mut self) -> bool {
        let Some(ws) = self.workspaces.get(self.active_tab) else {
            return false;
        };
        if !ws.is_split() {
            let idx = self.active_tab;
            return self.close_tab(idx);
        }
        let pid = ws.focused_pane;
        if self.pane_by_id(pid).map(|p| p.sftp.queue.has_active_work()).unwrap_or(false) {
            let title = self.pane_by_id(pid).map(|p| p.title.clone()).unwrap_or_default();
            let msg = to_wide(&format!(
                "分屏窗格「{title}」仍有 SFTP 传输队列未完成，确定中止传输并关闭该窗格吗？"
            ));
            let ttl = to_wide("文件传输进行中");
            let ans = unsafe {
                MessageBoxW(self.hwnd, msg.as_ptr(), ttl.as_ptr(), MB_YESNO | MB_ICONWARNING)
            };
            if ans != IDYES {
                return false;
            }
        }
        self.cancel_right_click_paste_timer();
        if let Some(ws_mut) = self.workspaces.get_mut(self.active_tab) {
            ws_mut.remove_pane(pid);
        }
        self.destroy_pane_by_id(pid);
        self.layout_visible_canvases();
        self.sync_tab_strip();
        self.sync_action_states();
        self.sync_active_tab_quick_group();
        self.refresh_sftp_list_ui();
        self.update_broadcast_target_label();
        self.sync_canvas_snapshot();
        self.update_status_bar();
        self.update_sync_flush_timer();
        self.focus_active_canvas();
        true
    }

    fn destroy_pane_by_id(&mut self, pane_id: PaneId) {
        if let Some(pos) = self.panes.iter().position(|p| p.pane_id == pane_id) {
            let mut pane = self.panes.remove(pos);
            pane.shutdown();
            if !pane.canvas_hwnd.is_null() {
                unsafe { DestroyWindow(pane.canvas_hwnd) };
            }
        }
    }

    /// Reconnect a specific pane IN PLACE (increments `ConnectionEpoch`, Task 1.4).
    fn reconnect_pane(&mut self, pane_id: PaneId) {
        let Some((cfg, cols, rows, sftp_only)) = self.pane_by_id(pane_id).map(|p| {
            (
                p.launch_config.clone(),
                p.engine.cols() as u16,
                p.engine.rows() as u16,
                p.sftp_only_tab,
            )
        }) else {
            return;
        };
        if let Some(p) = self.pane_by_id_mut(pane_id) {
            p.shutdown();
        }
        let (transport, event_rx, status, status_text) =
            self.spawn_transport_for_session(&cfg, None, cols, rows, sftp_only);

        let new_epoch = ConnectionEpoch(self.next_epoch);
        self.next_epoch += 1;

        let scrollback = self.settings.scrollback_lines;
        if let Some(pane) = self.pane_by_id_mut(pane_id) {
            let metrics = canvas_state_mut(pane.canvas_hwnd)
                .map(|cs| (cs.cell_w.max(1) as u16, cs.cell_h.max(1) as u16))
                .unwrap_or((8, 16));
            pane.reset_terminal(scrollback, metrics);
            pane.write_token = Arc::new(AtomicBool::new(!pane.read_only));
            pane.epoch = new_epoch;
            pane.alive_token = Arc::new(AtomicBool::new(true));
            pane.transport = transport;
            pane.event_rx = event_rx;
            pane.status = status;
            pane.status_text = status_text;
            pane.sftp = TabSftpState::new();
            let _ = pane
                .engine
                .feed(b"\r\n\x1b[36m[FOSTerm: \xe6\xad\xa3\xe5\x9c\xa8\xe9\x87\x8d\xe6\x96\xb0\xe8\xbf\x9e\xe6\x8e\xa5...]\x1b[0m\r\n");
        }

        self.sync_tab_strip();
        self.sync_action_states();
        self.update_broadcast_target_label();
        if self.is_pane_visible(pane_id) {
            self.sync_pane_snapshot(pane_id);
        }
        if self.active_pane_id() == Some(pane_id) {
            self.refresh_sftp_list_ui();
            self.update_status_bar();
        }
    }

    fn disconnect_pane(&mut self, pane_id: PaneId) {
        if let Some(pane) = self.pane_by_id_mut(pane_id) {
            pane.shutdown();
            pane.status = TabStatus::Disconnected;
            pane.status_text = "已手动断开".to_string();
            let _ = pane
                .engine
                .feed(b"\r\n\x1b[33m[\xe5\xb7\xb2\xe6\x89\x8b\xe5\x8a\xa8\xe6\x96\xad\xe5\xbc\x80\xe8\xbf\x9e\xe6\x8e\xa5]\x1b[0m\r\n");
        }
        self.sync_tab_strip();
        self.sync_action_states();
        self.update_broadcast_target_label();
        if self.is_pane_visible(pane_id) {
            self.sync_pane_snapshot(pane_id);
        }
        if self.active_pane_id() == Some(pane_id) {
            self.update_status_bar();
        }
    }

    fn save_pane_as_session(&mut self, pane_id: PaneId) {
        let Some(mut draft) = self.pane_by_id(pane_id).map(|p| p.launch_config.clone()) else {
            return;
        };
        draft.id = Uuid::new_v4().to_string();
        if let Some(saved) =
            show_session_editor_dialog(self.hinst, self.hwnd, &draft, true, &self.sessions)
        {
            if let Err(e) = self.storage.upsert_session(&saved) {
                self.toast_msg = format!("另存为会话失败: {e}");
            } else {
                self.sessions = self.storage.list_sessions().unwrap_or_default();
                self.refresh_session_tree();
                if let Some(p) = self.pane_by_id_mut(pane_id) {
                    p.session_id = Some(saved.id.clone());
                    p.launch_config = saved.clone();
                    p.title = saved.name.clone();
                }
                self.sync_tab_strip();
                self.toast_msg = if self.storage.is_temporary() {
                    format!("已在临时模式添加「{}」（重启后不保留）", saved.name)
                } else {
                    format!("已另存为正式会话「{}」", saved.name)
                };
            }
            self.update_status_bar();
        }
    }

    fn show_tab_context_menu(&mut self, idx: usize) {
        let Some(ws) = self.workspaces.get(idx).cloned() else {
            return;
        };
        let focused_pid = ws.focused_pane;
        let is_connected = self
            .pane_by_id(focused_pid)
            .map(|p| p.status == TabStatus::Connected)
            .unwrap_or(false);
        let has_others = self.workspaces.len() > 1;
        let can_merge = idx + 1 < self.workspaces.len();
        let is_split = ws.is_split();
        let mut pt = POINT { x: 0, y: 0 };
        unsafe {
            GetCursorPos(&mut pt);
            let pop = CreatePopupMenu();
            append_menu_item(pop, IDM_TAB_DUPLICATE, "复制标签到相邻位置");
            append_menu_item(pop, IDM_SPLIT_RIGHT, "左右分屏");
            append_menu_item(pop, IDM_SPLIT_DOWN, "上下分屏");
            append_menu_item(pop, IDM_SPLIT_MERGE_NEXT, "合并右侧标签到当前分屏");
            if !can_merge {
                EnableMenuItem(pop, IDM_SPLIT_MERGE_NEXT as u32, MF_BYCOMMAND | MF_GRAYED);
            }
            append_menu_item(pop, IDM_SPLIT_DETACH_PANE, "拆出当前分屏为独立标签");
            if !is_split {
                EnableMenuItem(pop, IDM_SPLIT_DETACH_PANE as u32, MF_BYCOMMAND | MF_GRAYED);
            }
            AppendMenuW(pop, MF_SEPARATOR, 0, ptr::null());
            append_menu_item(pop, IDM_TAB_RECONNECT, "重新连接当前窗格");
            append_menu_item(pop, IDM_TAB_RECONNECT_ALL, "重新连接全部窗格");
            append_menu_item(pop, IDM_TAB_DISCONNECT, "断开连接");
            if !is_connected {
                EnableMenuItem(pop, IDM_TAB_DISCONNECT as u32, MF_BYCOMMAND | MF_GRAYED);
            }
            AppendMenuW(pop, MF_SEPARATOR, 0, ptr::null());
            append_menu_item(pop, IDM_TAB_SAVE_AS, "另存为会话...");
            AppendMenuW(pop, MF_SEPARATOR, 0, ptr::null());
            append_menu_item(pop, IDM_TAB_CLOSE_OTHERS, "关闭其他标签");
            if !has_others {
                EnableMenuItem(pop, IDM_TAB_CLOSE_OTHERS as u32, MF_BYCOMMAND | MF_GRAYED);
            }
            append_menu_item(pop, IDM_TAB_CLOSE_THIS, "关闭当前标签");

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
                IDM_TAB_DUPLICATE => {
                    if let Some(cfg) = self.pane_by_id(focused_pid).map(|p| p.launch_config.clone()) {
                        self.open_session_at(&cfg, None, idx + 1);
                    }
                }
                IDM_SPLIT_RIGHT => {
                    self.activate_tab(idx);
                    self.split_focused_pane(SplitOrientation::Vertical);
                }
                IDM_SPLIT_DOWN => {
                    self.activate_tab(idx);
                    self.split_focused_pane(SplitOrientation::Horizontal);
                }
                IDM_SPLIT_MERGE_NEXT => {
                    self.activate_tab(idx);
                    self.merge_next_tab_into_current();
                }
                IDM_SPLIT_DETACH_PANE => {
                    self.activate_tab(idx);
                    self.detach_focused_pane_to_new_tab();
                }
                IDM_TAB_RECONNECT => self.reconnect_pane(focused_pid),
                IDM_TAB_RECONNECT_ALL => {
                    let ids: Vec<PaneId> = self.panes.iter().map(|p| p.pane_id).collect();
                    for id in ids {
                        self.reconnect_pane(id);
                    }
                }
                IDM_TAB_DISCONNECT => self.disconnect_pane(focused_pid),
                IDM_TAB_SAVE_AS => self.save_pane_as_session(focused_pid),
                IDM_TAB_CLOSE_OTHERS => {
                    let keep_focus = focused_pid;
                    let mut i = 0;
                    while i < self.workspaces.len() {
                        if !self.workspaces[i].contains(keep_focus) {
                            if !self.close_tab(i) {
                                i += 1;
                            }
                        } else {
                            i += 1;
                        }
                    }
                }
                IDM_TAB_CLOSE_THIS => {
                    let _ = self.close_tab(idx);
                }
                _ => {}
            }
        }
    }

    fn activate_tab(&mut self, idx: usize) {
        self.hide_autocomplete();
        self.cancel_right_click_paste_timer();
        if self.active_tab != idx {
            if let Some(old_pid) = self.active_pane_id() {
                if let Some(old_pane) = self.pane_by_id_mut(old_pid) {
                    let modes = old_pane.engine.mode_snapshot();
                    let bytes = old_pane.input.on_deactivate_view(&modes);
                    old_pane.send_bytes(bytes);
                }
            }
        }

        if self.workspaces.is_empty() {
            self.active_tab = 0;
            self.layout_visible_canvases();
            self.sync_tab_strip();
            self.sync_action_states();
            self.refresh_sftp_list_ui();
            self.update_broadcast_target_label();
            self.update_status_bar();
            return;
        }

        self.active_tab = idx.min(self.workspaces.len() - 1);
        self.workspaces[self.active_tab].has_unread = false;
        self.layout_visible_canvases();

        let visible_ids = self.workspaces[self.active_tab].pane_ids();
        for pid in visible_ids {
            let canvas_hwnd = self.pane_by_id(pid).map(|p| p.canvas_hwnd).unwrap_or(ptr::null_mut());
            let metrics = canvas_state_mut(canvas_hwnd).map(|cs| {
                let (c, r) = cs.measure_grid(canvas_hwnd);
                (c, r, cs.cell_w.max(1) as u16, cs.cell_h.max(1) as u16)
            });
            if let (Some((cols, rows, cw, ch)), Some(pane)) = (metrics, self.pane_by_id_mut(pid)) {
                pane.engine.set_cell_metrics(cw, ch);
                pane.resize_pty_if_changed(cols, rows);
            }
        }

        if let Some(pane) = self.active_pane_mut() {
            let modes = pane.engine.mode_snapshot();
            if let Some(focus_in) = pane.input.on_focus_change(true, &modes) {
                pane.send_bytes(focus_in);
            }
        }

        self.sync_tab_strip();
        self.sync_action_states();
        self.sync_active_tab_quick_group();
        self.refresh_sftp_list_ui();
        self.update_broadcast_target_label();
        self.update_status_bar();
        if self.find_bar_visible {
            self.run_find(false);
        } else {
            self.sync_canvas_snapshot();
        }
        self.focus_active_canvas();
    }

    /// Close a tab (and all split panes inside it) with busy SFTP transfer protection (Task 1.4).
    fn close_tab(&mut self, idx: usize) -> bool {
        let Some(ws) = self.workspaces.get(idx).cloned() else {
            return false;
        };
        let pane_ids = ws.pane_ids();
        for &pid in &pane_ids {
            if self.pane_by_id(pid).map(|p| p.sftp.queue.has_active_work()).unwrap_or(false) {
                let title = self.pane_by_id(pid).map(|p| p.title.clone()).unwrap_or_default();
                let msg = to_wide(&format!(
                    "标签「{title}」仍有 SFTP 传输队列未完成，确定中止传输并关闭该标签吗？"
                ));
                let ttl = to_wide("文件传输进行中");
                let ans = unsafe {
                    MessageBoxW(self.hwnd, msg.as_ptr(), ttl.as_ptr(), MB_YESNO | MB_ICONWARNING)
                };
                if ans != IDYES {
                    return false;
                }
            }
        }
        self.cancel_right_click_paste_timer();
        self.workspaces.remove(idx);
        for pid in pane_ids {
            self.destroy_pane_by_id(pid);
        }
        let next = if self.workspaces.is_empty() {
            0
        } else {
            self.active_tab.saturating_sub(usize::from(idx < self.active_tab)).min(self.workspaces.len() - 1)
        };
        self.active_tab = next;
        self.activate_tab(next);
        self.update_sync_flush_timer();
        true
    }

    fn reorder_tab(&mut self, from: usize, to: usize) {
        if from >= self.workspaces.len() || to >= self.workspaces.len() || from == to {
            return;
        }
        let item = self.workspaces.remove(from);
        self.workspaces.insert(to, item);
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
                .workspaces
                .iter()
                .map(|ws| {
                    let pids = ws.pane_ids();
                    let focused = self.pane_by_id(ws.focused_pane);
                    let base_title = focused
                        .map(|p| p.title.clone())
                        .unwrap_or_else(|| "Terminal".to_string());
                    let title = if pids.len() > 1 {
                        format!("{base_title} [分屏×{}]", pids.len())
                    } else {
                        base_title
                    };
                    let status = focused.map(|p| p.status).unwrap_or(TabStatus::Disconnected);
                    TabItemInfo {
                        title,
                        status,
                        has_unread: ws.has_unread,
                    }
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
        let temp_prefix = if self.storage.is_temporary() {
            "  [临时模式-未保存]"
        } else {
            ""
        };
        let text = if let Some(pane) = self.active_pane_ref() {
            let cwd = pane.engine.current_cwd().unwrap_or("");
            let modes = pane.engine.mode_snapshot();
            let mut badges = String::new();
            if modes.is_tui_active() {
                badges.push_str(" [TUI]");
            }
            if pane.read_only {
                badges.push_str(" [只读]");
            }
            if pane.logger.is_some() {
                badges.push_str(" [日志中]");
            }
            if pane.encoding() == TextEncoding::Gbk {
                badges.push_str(" [GBK]");
            }
            format!(
                "{temp_prefix}  [{}]{badges} {}  |  $TERM={}  |  {}×{}  |  {}  |  {}",
                pane.protocol.label(),
                pane.title,
                pane.term_type,
                pane.engine.cols(),
                pane.engine.rows(),
                if cwd.is_empty() { &pane.status_text } else { cwd },
                self.toast_msg
            )
        } else {
            format!("{temp_prefix}  无活动会话  |  {}", self.toast_msg)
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
            // Allow OSC 52 writes only when permitted and within size limit for the focused pane.
            if eff.allow_osc52_write && self.active_pane_id() == Some(pane.pane_id) {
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

        let mut dirty_visible_panes: Vec<PaneId> = Vec::new();
        let mut panes_to_kick_queue: Vec<PaneId> = Vec::new();
        let mut active_status_dirty = false;
        let mut tabs_changed = false;
        let mut sftp_changed = false;

        let wake = self.wake_callback();
        // Per-pane fair budget per UI turn prevents a noisy background log from starving input.
        const MAX_EVENTS_PER_PANE: usize = 64;
        let mut hit_budget = false;
        let focused_id = self.active_pane_id();

        for idx in 0..self.panes.len() {
            let pid = self.panes[idx].pane_id;
            let visible = self.is_pane_visible(pid);
            let is_focused = focused_id == Some(pid);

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
                        let decoded = self.panes[idx].decoder.decode_chunk(&bytes);
                        if let Some(logger) = self.panes[idx].logger.as_mut() {
                            logger.write_output(&decoded);
                        }
                        let res = self.panes[idx].engine.feed_with_events(&decoded);
                        self.apply_feed_side_effects(idx, res);
                        if visible {
                            if !dirty_visible_panes.contains(&pid) {
                                dirty_visible_panes.push(pid);
                            }
                            if is_focused {
                                active_status_dirty = true;
                            }
                        } else if !decoded.is_empty() {
                            // Task 3.2: mark background tab unread activity badge!
                            if let Some(ws_idx) = self.workspace_index_of_pane(pid) {
                                if !self.workspaces[ws_idx].has_unread {
                                    self.workspaces[ws_idx].has_unread = true;
                                    tabs_changed = true;
                                }
                            }
                        }
                    }
                    TransportEvent::Status(msg) => {
                        self.panes[idx].status_text = msg;
                        if is_focused {
                            active_status_dirty = true;
                        }
                    }
                    TransportEvent::Disconnected(reason) => {
                        self.panes[idx].status = TabStatus::Disconnected;
                        self.panes[idx].status_text = reason.clone();
                        self.panes[idx].alive_token.store(false, Ordering::Release);
                        self.panes[idx].write_token.store(false, Ordering::Release);
                        self.panes[idx].cancel_paced_paste();
                        let banner = format!("\r\n\x1b[33m[连接已断开: {reason}]\x1b[0m\r\n");
                        let _ = self.panes[idx].engine.feed(banner.as_bytes());
                        tabs_changed = true;
                        if visible {
                            if !dirty_visible_panes.contains(&pid) {
                                dirty_visible_panes.push(pid);
                            }
                            if is_focused {
                                active_status_dirty = true;
                            }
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
                        if is_focused {
                            sftp_changed = true;
                        }
                    }
                    TransportEvent::HostKeyVerify(ch) => {
                        let decision = show_host_key_dialog(
                            self.hinst,
                            self.hwnd,
                            &ch.host,
                            ch.port,
                            &ch.key_type,
                            &ch.fingerprint,
                            ch.previous_fingerprint.as_deref(),
                        );
                        if decision == HostKeyDecision::TrustAndSave && !self.storage.is_temporary() {
                            let _ = self.storage.upsert_known_host(
                                &ch.host,
                                ch.port,
                                &ch.key_type,
                                &ch.fingerprint,
                                &ch.public_key_openssh,
                            );
                        }
                        let _ = ch.respond.send(decision);
                    }
                    TransportEvent::AuthPrompt(ch) => {
                        let answers = show_auth_prompt_dialog(
                            self.hinst,
                            self.hwnd,
                            &ch.title,
                            &ch.instruction,
                            &ch.questions,
                        );
                        let _ = ch.respond.send(answers);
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
                        if is_focused {
                            sftp_changed = true;
                        }
                    }
                    SftpAsyncMsg::OpError(err) => {
                        self.panes[idx].sftp.busy = false;
                        self.panes[idx].sftp.status_line = format!("错误: {err}");
                        if is_focused {
                            sftp_changed = true;
                        }
                    }
                    SftpAsyncMsg::Progress(prog) => {
                        let finished = prog.finished;
                        let was_upload_ok = finished
                            && matches!(prog.direction, TransferDirection::Upload)
                            && prog.error.is_none();
                        self.panes[idx].sftp.queue.apply_progress(&prog);
                        if let Some(summary) = self.panes[idx].sftp.queue.summary_line() {
                            self.panes[idx].sftp.status_line = summary;
                        }
                        if finished {
                            if !panes_to_kick_queue.contains(&pid) {
                                panes_to_kick_queue.push(pid);
                            }
                            if was_upload_ok {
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
                        }
                        if is_focused {
                            sftp_changed = true;
                        }
                    }
                }
            }
        }

        for pid in panes_to_kick_queue {
            self.kick_sftp_queue(pid);
        }

        self.update_sync_flush_timer();

        if tabs_changed {
            self.sync_tab_strip();
            self.sync_action_states();
            self.update_broadcast_target_label();
        }
        for pid in dirty_visible_panes {
            self.sync_pane_snapshot(pid);
        }
        if active_status_dirty {
            self.update_status_bar();
            if self.show_broadcast_bar {
                self.update_broadcast_target_label();
            }
        }
        if sftp_changed {
            self.refresh_sftp_list_ui();
            self.sync_action_states();
            self.relayout();
        }
        if hit_budget {
            wake();
        }
    }

    // ==================== SFTP Panel Actions, Batch Transfer Queue & Conflict Modal ====================

    fn selected_sftp_indices(&self) -> Vec<usize> {
        let mut out = Vec::new();
        let mut cur: isize = -1;
        loop {
            let next = unsafe {
                SendMessageW(
                    self.sftp_list,
                    LVM_GETNEXTITEM,
                    cur as usize,
                    LVNI_SELECTED as isize,
                )
            };
            if next < 0 {
                break;
            }
            out.push(next as usize);
            cur = next;
        }
        out
    }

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

        let visible = tab.sftp.visible_entries();
        for (i, entry) in visible.iter().enumerate() {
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

        set_window_text(
            self.sftp_btn_pause,
            if tab.sftp.queue.paused { "继续" } else { "暂停" },
        );
        if let Some(summary) = tab.sftp.queue.summary_line() {
            set_window_text(self.sftp_prog_lbl, &summary);
            let pct = tab.sftp.queue.active_item().map(|i| i.percent).unwrap_or(100);
            unsafe { SendMessageW(self.sftp_prog_bar, PBM_SETPOS, pct as usize, 0) };
        } else {
            set_window_text(self.sftp_prog_lbl, &tab.sftp.status_line);
            unsafe { SendMessageW(self.sftp_prog_bar, PBM_SETPOS, 0, 0) };
        }
    }

    /// Start the next queued SFTP task for `pane_id` if no worker is currently active.
    fn kick_sftp_queue(&mut self, pane_id: PaneId) {
        let wake = self.wake_callback();
        let job = {
            let Some(pane) = self.pane_by_id_mut(pane_id) else {
                return;
            };
            if pane.sftp.queue.worker_running || pane.sftp.queue.paused {
                return;
            }
            let Some(client) = pane.sftp.client.clone() else {
                return;
            };
            let Some(item) = pane.sftp.queue.take_next_pending() else {
                return;
            };
            let control = pane.sftp.queue.control.clone();
            let tx = pane.sftp.async_tx.clone();
            (client, item, control, tx)
        };

        let (client, item, control, tx) = job;
        self.rt.spawn(async move {
            let (ptx, mut prx) = mpsc::unbounded_channel::<fosterm_net::TransferProgressUpdate>();
            let fwd_tx = tx.clone();
            let fwd_wake = wake.clone();
            let fwd = tokio::spawn(async move {
                let mut finished = false;
                while let Some(u) = prx.recv().await {
                    finished |= u.finished;
                    let _ = fwd_tx.send(SftpAsyncMsg::Progress(u));
                    fwd_wake();
                }
                finished
            });
            let result = match item.direction {
                TransferDirection::Upload => {
                    client
                        .upload_file(
                            item.id.clone(),
                            &item.local_path,
                            &item.remote_path,
                            item.allow_overwrite,
                            control,
                            ptx,
                            wake.clone(),
                        )
                        .await
                }
                TransferDirection::Download => {
                    client
                        .download_file(
                            item.id.clone(),
                            &item.remote_path,
                            &item.local_path,
                            item.allow_overwrite,
                            control,
                            ptx,
                            wake.clone(),
                        )
                        .await
                }
            };
            if !fwd.await.unwrap_or(false) {
                let message = result.err().map(|e| format!("{e:#}"))
                    .unwrap_or_else(|| "transfer ended without completion".into());
                let _ = tx.send(SftpAsyncMsg::Progress(item.failure(message)));
            }
            wake();
        });
    }

    fn open_sftp_queue_dialog(&mut self) {
        let Some(pid) = self.active_pane_id() else {
            return;
        };
        let (items, paused) = match self.pane_by_id(pid) {
            Some(p) => (p.sftp.queue.items.clone(), p.sftp.queue.paused),
            None => return,
        };
        let action = show_transfer_queue_dialog(
            self.hinst,
            self.hwnd,
            self.sftp_host,
            &items,
            paused,
        );
        match action {
            TransferQueueAction::TogglePause => {
                let resumed = if let Some(p) = self.pane_by_id_mut(pid) {
                    !p.sftp.queue.toggle_pause()
                } else {
                    false
                };
                if resumed {
                    self.kick_sftp_queue(pid);
                }
            }
            TransferQueueAction::RetryFailed => {
                let n = self
                    .pane_by_id_mut(pid)
                    .map(|p| p.sftp.queue.retry_failed())
                    .unwrap_or(0);
                if n > 0 {
                    self.kick_sftp_queue(pid);
                    self.toast_msg = format!("已重新入队 {n} 个失败传输项");
                }
            }
            TransferQueueAction::CancelAll => {
                if let Some(p) = self.pane_by_id_mut(pid) {
                    p.sftp.queue.cancel_all();
                }
                self.toast_msg = "已取消所有待传和进行中的 SFTP 任务".to_string();
            }
            TransferQueueAction::ClearFinished => {
                if let Some(p) = self.pane_by_id_mut(pid) {
                    p.sftp.queue.clear_finished();
                }
            }
            TransferQueueAction::None => return,
        }
        self.refresh_sftp_list_ui();
        self.sync_action_states();
        self.relayout();
        self.update_status_bar();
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
            if !tr.request_sftp() {
                tab.sftp.busy = false;
                tab.sftp.status_line = "SFTP 请求未发送，请检查连接后重试".to_string();
            }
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
            .and_then(|t| t.engine.current_cwd().map(|s| s.trim().to_string()))
            .filter(|s| !s.is_empty());
        if let Some(p) = cwd {
            self.sftp_navigate(p);
        } else {
            // Preserve the user's current manual SFTP directory on failure (Task 4.1)!
            self.toast_msg = "未能探测到 SSH 当前工作目录，已保留当前 SFTP 目录".to_string();
            self.update_status_bar();
        }
    }

    fn sftp_upload_paths(&mut self, paths: Vec<PathBuf>) {
        if paths.is_empty() {
            return;
        }
        let Some(pid) = self.active_pane_id() else {
            return;
        };
        let Some((client, remote_dir)) = self
            .pane_by_id(pid)
            .and_then(|t| t.sftp.client.clone().map(|c| (c, t.sftp.current_path.clone())))
        else {
            self.toast_msg = "请先连接 SFTP 后再上传".to_string();
            self.update_status_bar();
            return;
        };

        let mut candidates = Vec::new();
        let mut names = Vec::new();
        for p in paths {
            if let Ok(meta) = std::fs::metadata(&p) {
                if meta.is_file() || meta.is_dir() {
                    if let Some(name) = p.file_name().map(|n| n.to_string_lossy().into_owned()) {
                        names.push(name.clone());
                        candidates.push(TransferCandidate {
                            source_path: p.display().to_string(),
                            file_name: name,
                            is_dir: meta.is_dir(),
                            size: if meta.is_dir() { 0 } else { meta.len() },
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
                self.toast_msg = format!("检查远端同名项失败，已中止上传: {e}");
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

        // Expand files AND recursive directories into flat ordered queue items!
        let mut queue_items = Vec::new();
        for task in batch.tasks {
            match QueueItem::expand_upload(&task) {
                Ok(expanded) => queue_items.extend(expanded),
                Err(e) => {
                    self.toast_msg = format!("扫描本地路径失败 ({}): {e}", task.local_path);
                }
            }
        }
        if queue_items.is_empty() {
            self.toast_msg = "所选目录中没有可上传的文件".to_string();
            self.update_status_bar();
            return;
        }

        let enqueued = queue_items.len();
        if let Some(p) = self.pane_by_id_mut(pid) {
            p.sftp.queue.enqueue(queue_items);
        }
        self.kick_sftp_queue(pid);
        self.toast_msg = format!("已加入 SFTP 上传队列（共 {enqueued} 个文件）");
        self.refresh_sftp_list_ui();
        self.sync_action_states();
        self.relayout();
        self.update_status_bar();
    }

    fn sftp_download_selected(&mut self) {
        let sel_indices = self.selected_sftp_indices();
        if sel_indices.is_empty() {
            self.toast_msg = "请先在 SFTP 列表中选择一个或多个文件/目录".to_string();
            self.update_status_bar();
            return;
        }
        let Some(pid) = self.active_pane_id() else {
            return;
        };
        let (client, remote_dir, selected_entries) = {
            let Some(tab) = self.pane_by_id(pid) else {
                return;
            };
            let Some(client) = tab.sftp.client.clone() else {
                return;
            };
            let vis = tab.sftp.visible_entries();
            let chosen: Vec<_> = sel_indices
                .into_iter()
                .filter_map(|i| vis.get(i).map(|e| (*e).clone()))
                .collect();
            (client, tab.sftp.current_path.clone(), chosen)
        };
        if selected_entries.is_empty() {
            return;
        }

        let Some(dest_dir) = rfd::FileDialog::new().pick_folder() else {
            return;
        };

        let mut existing = HashMap::new();
        let mut candidates = Vec::new();
        for entry in &selected_entries {
            let local_target = dest_dir.join(&entry.name);
            if let Ok(meta) = std::fs::metadata(&local_target) {
                existing.insert(
                    entry.name.clone(),
                    ExistingEntry {
                        is_dir: meta.is_dir(),
                        is_symlink: false,
                        size: if meta.is_dir() { 0 } else { meta.len() },
                        modified: None,
                    },
                );
            }
            candidates.push(TransferCandidate {
                source_path: join_remote_path(&remote_dir, &entry.name),
                file_name: entry.name.clone(),
                is_dir: entry.is_dir,
                size: entry.size,
                modified: entry.modified,
            });
        }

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

        let mut queue_items = Vec::new();
        for task in batch.tasks {
            if !task.is_dir {
                let local_p = PathBuf::from(&task.local_path);
                let fname = local_p
                    .file_name()
                    .map(|n| n.to_string_lossy().into_owned())
                    .unwrap_or_else(|| task.remote_path.clone());
                let size = selected_entries
                    .iter()
                    .find(|e| e.name == fname)
                    .map(|e| e.size);
                queue_items.push(QueueItem::new(
                    TransferDirection::Download,
                    fname,
                    local_p,
                    task.remote_path,
                    task.allow_overwrite,
                    size,
                ));
            } else {
                // Recursive remote directory download expansion!
                match self.rt.block_on(client.walk_remote_dir(&task.remote_path)) {
                    Ok(files) => {
                        let base_local = PathBuf::from(&task.local_path);
                        for (rel_posix, size) in files {
                            let remote_file = join_remote_path(&task.remote_path, &rel_posix);
                            let mut local_file = base_local.clone();
                            for part in rel_posix.split('/').filter(|s| !s.is_empty()) {
                                local_file.push(part);
                            }
                            let fname = local_file
                                .file_name()
                                .map(|n| n.to_string_lossy().into_owned())
                                .unwrap_or(rel_posix);
                            queue_items.push(QueueItem::new(
                                TransferDirection::Download,
                                fname,
                                local_file,
                                remote_file,
                                task.allow_overwrite,
                                Some(size),
                            ));
                        }
                    }
                    Err(e) => {
                        self.toast_msg = format!("遍历远端目录失败 ({}): {e}", task.remote_path);
                    }
                }
            }
        }

        if queue_items.is_empty() {
            self.toast_msg = "所选远端目录中没有可下载的文件".to_string();
            self.update_status_bar();
            return;
        }

        let enqueued = queue_items.len();
        if let Some(p) = self.pane_by_id_mut(pid) {
            p.sftp.queue.enqueue(queue_items);
        }
        self.kick_sftp_queue(pid);
        self.toast_msg = format!("已加入 SFTP 下载队列（共 {enqueued} 个文件）");
        self.refresh_sftp_list_ui();
        self.sync_action_states();
        self.relayout();
        self.update_status_bar();
    }

    fn sftp_delete_selected(&mut self) {
        let sel_indices = self.selected_sftp_indices();
        if sel_indices.is_empty() {
            return;
        }
        let Some(tab) = self.active_pane_ref() else {
            return;
        };
        let Some(client) = tab.sftp.client.clone() else {
            return;
        };
        let vis = tab.sftp.visible_entries();
        let entries: Vec<_> = sel_indices
            .into_iter()
            .filter_map(|i| vis.get(i).map(|e| (*e).clone()))
            .collect();
        if entries.is_empty() {
            return;
        }
        let dir = tab.sftp.current_path.clone();
        let prompt_str = if entries.len() == 1 {
            let e = &entries[0];
            format!(
                "确定删除远端{} \"{}\" 吗？（目录将递归删除其全部子项）",
                if e.is_dir { "目录" } else { "文件" },
                e.name
            )
        } else {
            let preview: String = entries
                .iter()
                .take(4)
                .map(|e| e.name.as_str())
                .collect::<Vec<_>>()
                .join(", ");
            format!(
                "确定删除选中的 {} 个远端项吗？\n（{}{}；目录将递归删除）",
                entries.len(),
                preview,
                if entries.len() > 4 { " 等" } else { "" }
            )
        };
        let prompt = to_wide(&prompt_str);
        let title = to_wide("确认删除远端项");
        let answer = unsafe { MessageBoxW(self.hwnd, prompt.as_ptr(), title.as_ptr(), MB_YESNO | MB_ICONWARNING) };
        if answer != IDYES {
            return;
        }
        let wake = self.wake_callback();
        let tx = tab.sftp.async_tx.clone();
        self.rt.spawn(async move {
            let mut last_err = None;
            for entry in entries {
                let remote_path = join_remote_path(&dir, &entry.name);
                let res = if entry.is_dir && !entry.is_symlink {
                    client.remove_dir_recursive(&remote_path).await
                } else {
                    client.remove_file(&remote_path).await
                };
                if let Err(e) = res {
                    last_err = Some(e.to_string());
                }
            }
            if let Some(err) = last_err {
                let _ = tx.send(SftpAsyncMsg::OpError(format!("删除部分失败: {err}")));
            }
            if let Ok((abs, entries)) = client.list_dir(&dir).await {
                let _ = tx.send(SftpAsyncMsg::DirListed { path: abs, entries });
            }
            wake();
        });
    }

    // ==================== Command & Menu Handlers ====================

    fn handle_quick_connect(&mut self) {
        let raw = get_window_text(self.qc_target);
        let parsed = match parse_quick_connect_checked(&raw) {
            Ok(t) => t,
            Err(err_msg) => {
                self.toast_msg = err_msg.clone();
                self.update_status_bar();
                let w_msg = to_wide(&err_msg);
                let w_ttl = to_wide("快速连接参数错误");
                unsafe { MessageBoxW(self.hwnd, w_msg.as_ptr(), w_ttl.as_ptr(), MB_OK | MB_ICONWARNING) };
                return;
            }
        };
        let pwd = get_window_text(self.qc_pwd);
        let sess = match parsed.protocol {
            Protocol::LocalShell => {
                let kind = parsed.local_kind.unwrap_or(LocalShellKind::PowerShell);
                match build_local_shell_session(&kind, &self.settings.default_term_type) {
                    Ok(s) => s,
                    Err(e) => {
                        self.toast_msg = e.clone();
                        self.update_status_bar();
                        let w_msg = to_wide(&e);
                        let w_ttl = to_wide("无法启动本地终端");
                        unsafe { MessageBoxW(self.hwnd, w_msg.as_ptr(), w_ttl.as_ptr(), MB_OK | MB_ICONWARNING) };
                        return;
                    }
                }
            }
            Protocol::Serial => {
                let mut s = SessionConfig::new_serial(
                    &parsed.host,
                    &parsed.host,
                    parsed.serial_baud.unwrap_or(115200),
                );
                s.term_type = self.settings.default_term_type.clone();
                s
            }
            Protocol::Telnet => {
                let label = format!("telnet://{}", parsed.host);
                let mut s = SessionConfig::new_telnet(label, parsed.host, parsed.port);
                s.term_type = self.settings.default_term_type.clone();
                s
            }
            Protocol::RLogin => {
                let label = format!("rlogin://{}@{}", parsed.username, parsed.host);
                let mut s = SessionConfig::new_rlogin(label, parsed.host, parsed.port, parsed.username);
                s.term_type = self.settings.default_term_type.clone();
                s
            }
            Protocol::Rdp => {
                let label = format!("rdp://{}", parsed.host);
                SessionConfig::new_rdp(label, parsed.host, parsed.port, parsed.username)
            }
            Protocol::Web => SessionConfig::new_web(&parsed.host, &parsed.host),
            Protocol::Ssh => {
                let label = format!("{}@{}", parsed.username, parsed.host);
                let mut s = SessionConfig::new_ssh(label, parsed.host, parsed.port, parsed.username);
                s.term_type = self.settings.default_term_type.clone();
                s
            }
        };
        self.open_session(&sess, if pwd.is_empty() { None } else { Some(pwd) });
    }

    fn sftp_rename_selected(&mut self) {
        let sel_indices = self.selected_sftp_indices();
        let Some(&sel_idx) = sel_indices.first() else {
            return;
        };
        let Some(tab) = self.active_pane_ref() else {
            return;
        };
        let vis = tab.sftp.visible_entries();
        let Some(entry) = vis.get(sel_idx).map(|e| (*e).clone()) else {
            return;
        };
        let Some(client) = tab.sftp.client.clone() else {
            return;
        };
        let dir = tab.sftp.current_path.clone();
        let Some(new_name) = show_text_input_dialog(
            self.hinst,
            self.hwnd,
            self.sftp_host,
            "重命名远端项",
            &format!("将 \"{}\" 重命名为:", entry.name),
            &entry.name,
        ) else {
            return;
        };
        if new_name == entry.name || new_name.contains('/') {
            return;
        }
        let old_path = join_remote_path(&dir, &entry.name);
        let new_path = join_remote_path(&dir, &new_name);
        let tx = tab.sftp.async_tx.clone();
        let wake = self.wake_callback();
        self.rt.spawn(async move {
            match client.rename(&old_path, &new_path).await {
                Ok(()) => {
                    if let Ok((abs, entries)) = client.list_dir(&dir).await {
                        let _ = tx.send(SftpAsyncMsg::DirListed { path: abs, entries });
                    }
                }
                Err(e) => {
                    let _ = tx.send(SftpAsyncMsg::OpError(format!("重命名失败: {e}")));
                }
            }
            wake();
        });
    }

    fn handle_shortcut(&mut self, code: usize) {
        match code {
            1 => {
                // Ctrl+Tab -> next tab
                if self.workspaces.len() > 1 {
                    let next = (self.active_tab + 1) % self.workspaces.len();
                    self.activate_tab(next);
                }
            }
            2 => {
                // Ctrl+Shift+Tab -> previous tab
                if self.workspaces.len() > 1 {
                    let prev = (self.active_tab + self.workspaces.len() - 1) % self.workspaces.len();
                    self.activate_tab(prev);
                }
            }
            3 => {
                // Ctrl+Shift+T -> new local terminal
                let s = SessionConfig::new_local("PowerShell");
                self.open_session(&s, None);
            }
            4 => {
                // Ctrl+Shift+W -> close focused split pane or active tab
                let _ = self.close_focused_pane();
            }
            5 => {
                // Ctrl+Shift+F -> toggle Find bar
                let show = !self.find_bar_visible;
                self.toggle_find_bar(show);
            }
            6 => self.toggle_fullscreen(),
            7 => self.adjust_font_zoom(1),
            8 => self.adjust_font_zoom(-1),
            9 => self.adjust_font_zoom(0),
            10 => {
                // Ctrl+Shift+B -> toggle Command Input & Broadcast panel
                let show = !self.show_broadcast_bar;
                self.toggle_broadcast_bar(show);
            }
            _ => {}
        }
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
        if id == IDC_FIND_EDIT && notify == EN_CHANGE as u16 {
            self.run_find(true);
            return;
        }
        if id == IDC_BC_SCOPE && notify == CBN_SELCHANGE as u16 {
            self.update_broadcast_target_label();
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

        if id >= IDM_SHELL_BASE && (id as usize) < (IDM_SHELL_BASE as usize + 20) {
            let idx = (id - IDM_SHELL_BASE) as usize;
            if let Some(sh) = self.discovered_shells.get(idx).cloned() {
                match build_local_shell_session(&sh.kind, &self.settings.default_term_type) {
                    Ok(s) => self.open_session(&s, None),
                    Err(e) => {
                        self.toast_msg = e;
                        self.update_status_bar();
                    }
                }
            }
            return;
        }
        if id >= IDM_RECENT_BASE && (id as usize) < (IDM_RECENT_BASE as usize + 16) {
            let idx = (id - IDM_RECENT_BASE) as usize;
            if let Some(sid) = self.recent_session_ids.get(idx).cloned() {
                if let Some(s) = self.sessions.iter().find(|x| x.id == sid).cloned() {
                    self.open_session(&s, None);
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
                if let Some(saved) =
                    show_session_editor_dialog(self.hinst, self.hwnd, &draft, true, &self.sessions)
                {
                    if let Err(e) = self.storage.upsert_session(&saved) {
                        self.toast_msg = format!("保存会话失败: {e}");
                    } else {
                        self.sessions = self.storage.list_sessions().unwrap_or_default();
                        self.refresh_session_tree();
                        self.toast_msg = if self.storage.is_temporary() {
                            format!("已在临时模式添加「{}」（重启后不保留）", saved.name)
                        } else {
                            format!("已保存会话「{}」", saved.name)
                        };
                    }
                    self.update_status_bar();
                }
            }
            IDM_NEW_TELNET | IDM_NEW_RLOGIN | IDM_NEW_RDP | IDM_NEW_WEB => {
                let mut draft = match id {
                    IDM_NEW_TELNET => SessionConfig::new_telnet("新建 Telnet", "", 23),
                    IDM_NEW_RLOGIN => SessionConfig::new_rlogin("新建 RLogin", "", 513, "root"),
                    IDM_NEW_RDP => SessionConfig::new_rdp("新建 RDP", "", 3389, "Administrator"),
                    _ => SessionConfig::new_web("新建 Web", "https://"),
                };
                draft.term_type = self.settings.default_term_type.clone();
                if let Some(saved) =
                    show_session_editor_dialog(self.hinst, self.hwnd, &draft, true, &self.sessions)
                {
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
                if let Some(saved) =
                    show_session_editor_dialog(self.hinst, self.hwnd, &draft, true, &self.sessions)
                {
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
            IDM_IMPORT_LEGACY_DB => {
                if let Some(file) = rfd::FileDialog::new()
                    .add_filter("旧版 FOSTerm 资料库 (server.db)", &["db"])
                    .pick_file()
                {
                    match preview_legacy_server_db(&file) {
                        Ok(preview) => {
                            if let Some(policy) = show_import_preview_dialog(self.hinst, self.hwnd, &preview) {
                                let existing_names: HashSet<String> =
                                    self.sessions.iter().map(|s| s.name.clone()).collect();
                                let plan = resolve_import_duplicates(&preview.sessions, &existing_names, policy);
                                if let Err(e) = self.storage.import_sessions(&plan.to_insert) {
                                    self.toast_msg = format!("旧版迁移失败，已回滚本批会话 ({e})");
                                    self.update_status_bar();
                                    return;
                                }
                                self.sessions = match self.storage.list_sessions() {
                                    Ok(s) => s,
                                    Err(e) => {
                                        self.toast_msg = format!("迁移已写入，会话刷新失败 ({e})");
                                        self.update_status_bar();
                                        return;
                                    }
                                };
                                let blocked = plan.to_insert.iter()
                                    .filter(|s| s.ssh_route(&self.sessions).is_err()).count();
                                self.refresh_session_tree();
                                self.toast_msg = format!(
                                    "旧版迁移完成：导入 {} 个，跳过同名 {} 个，重命名 {} 个，暂不支持 {} 个，跳板机需重新配置 {blocked} 个",
                                    plan.to_insert.len(),
                                    plan.skipped_duplicates.len(),
                                    plan.renamed_duplicates.len(),
                                    preview.unsupported_items.len(),
                                );
                                self.update_status_bar();
                            }
                        }
                        Err(e) => {
                            let w_msg = to_wide(&e);
                            let w_ttl = to_wide("旧版资料库导入失败");
                            unsafe { MessageBoxW(self.hwnd, w_msg.as_ptr(), w_ttl.as_ptr(), MB_OK | MB_ICONWARNING) };
                        }
                    }
                }
            }
            IDM_OPEN_DATA_DIR => {
                let dir = Storage::default_data_dir();
                let _ = std::fs::create_dir_all(&dir);
                let _ = std::process::Command::new("explorer.exe").arg(&dir).spawn();
            }
            IDM_TAB_RECONNECT => {
                if let Some(pid) = self.active_pane_id() {
                    self.reconnect_pane(pid);
                }
            }
            IDM_TAB_RECONNECT_ALL => {
                let ids: Vec<PaneId> = self.panes.iter().map(|p| p.pane_id).collect();
                for id in ids {
                    self.reconnect_pane(id);
                }
            }
            IDM_TAB_DISCONNECT => {
                if let Some(pid) = self.active_pane_id() {
                    self.disconnect_pane(pid);
                }
            }
            IDM_SPLIT_RIGHT => self.split_focused_pane(SplitOrientation::Vertical),
            IDM_SPLIT_DOWN => self.split_focused_pane(SplitOrientation::Horizontal),
            IDM_SPLIT_MERGE_NEXT => self.merge_next_tab_into_current(),
            IDM_SPLIT_DETACH_PANE => self.detach_focused_pane_to_new_tab(),
            IDM_SPLIT_CLOSE_PANE => {
                let _ = self.close_focused_pane();
            }
            IDM_TOGGLE_BROADCAST_BAR => {
                let next = !self.show_broadcast_bar;
                self.toggle_broadcast_bar(next);
            }
            IDC_BC_SEND => self.send_broadcast_command(),
            IDC_BC_STOP => self.stop_broadcast(),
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
            IDM_EDIT_COPY => self.copy_active_selection(),
            IDM_EDIT_PASTE => self.paste_into_active_pane(),
            IDM_EDIT_COPY_ALL => {
                if let Some(pane) = self.active_pane_ref() {
                    let all = pane.engine.copy_all_text();
                    if !all.is_empty() {
                        clipboard_set_text(self.hwnd, &all);
                        self.toast_msg = format!("已复制全部缓冲（{} 字符）", all.chars().count());
                        self.update_status_bar();
                    }
                }
            }
            IDM_EDIT_FIND => {
                let next = !self.find_bar_visible;
                self.toggle_find_bar(next);
            }
            IDC_FIND_CASE => self.run_find(true),
            IDC_FIND_PREV => self.step_find(-1),
            IDC_FIND_NEXT => self.step_find(1),
            IDC_FIND_CLOSE => self.toggle_find_bar(false),
            IDM_EDIT_CLEAR => {
                if let Some(pane) = self.active_pane_mut() {
                    pane.engine.clear_screen_and_history();
                    pane.selection.clear();
                    pane.search_matches.clear();
                    pane.active_match = None;
                }
                self.sync_canvas_snapshot();
                self.toast_msg = "已清屏并清空回滚历史".to_string();
                self.update_status_bar();
            }
            IDM_EDIT_READONLY => {
                self.cancel_right_click_paste_timer();
                if let Some(pane) = self.active_pane_mut() {
                    let next = !pane.read_only;
                    pane.set_read_only(next);
                    self.toast_msg = if next {
                        "已启用只读模式（可选择复制，禁止写入）".to_string()
                    } else {
                        "已解除只读模式".to_string()
                    };
                }
                self.sync_action_states();
                self.update_broadcast_target_label();
                self.update_status_bar();
            }
            IDM_EDIT_LOG_TOGGLE => self.toggle_session_logging(),
            IDM_EDIT_LOG_OPEN => {
                if let Some(path) = self
                    .active_pane_ref()
                    .and_then(|p| p.logger.as_ref().map(|l| l.path().to_path_buf()))
                {
                    let _ = std::process::Command::new("notepad.exe").arg(&path).spawn();
                }
            }
            IDM_EDIT_CANCEL_PASTE => {
                if let Some(pane) = self.active_pane_mut() {
                    pane.cancel_paced_paste();
                    self.toast_msg = "已取消逐行粘贴".to_string();
                }
                self.sync_action_states();
                self.update_status_bar();
            }
            IDM_ZOOM_IN => self.adjust_font_zoom(1),
            IDM_ZOOM_OUT => self.adjust_font_zoom(-1),
            IDM_ZOOM_RESET => self.adjust_font_zoom(0),
            IDM_FULLSCREEN => self.toggle_fullscreen(),
            IDM_CONNECT_SFTP | IDC_SFTP_CONNECT => self.sftp_connect_current(),
            IDM_LOCATE_SFTP_CWD | IDC_SFTP_LOCATE => self.sftp_locate_cwd(),
            IDM_OPEN_STANDALONE_SFTP => {
                if let Some(cfg) = self.active_pane_ref().map(|p| p.launch_config.clone()) {
                    self.open_standalone_sftp_tab(&cfg);
                }
            }
            IDC_SFTP_HIDDEN => {
                if let Some(tab) = self.active_pane_mut() {
                    tab.sftp.show_hidden = !tab.sftp.show_hidden;
                    self.toast_msg = if tab.sftp.show_hidden {
                        "SFTP：显示隐藏文件 (.*)".to_string()
                    } else {
                        "SFTP：已隐藏点开头文件".to_string()
                    };
                }
                self.refresh_sftp_list_ui();
                self.update_status_bar();
            }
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
            IDC_SFTP_UPLOAD_DIR => {
                if let Some(dir) = rfd::FileDialog::new().pick_folder() {
                    self.sftp_upload_paths(vec![dir]);
                }
            }
            IDC_SFTP_DOWNLOAD => self.sftp_download_selected(),
            IDC_SFTP_QUEUE_DLG => self.open_sftp_queue_dialog(),
            IDC_SFTP_PAUSE => {
                if let Some(pid) = self.active_pane_id() {
                    let paused = self
                        .pane_by_id_mut(pid)
                        .map(|p| p.sftp.queue.toggle_pause())
                        .unwrap_or(false);
                    if !paused {
                        self.kick_sftp_queue(pid);
                    }
                    self.toast_msg = if paused {
                        "已暂停当前标签 SFTP 传输队列".to_string()
                    } else {
                        "已恢复当前标签 SFTP 传输队列".to_string()
                    };
                    self.refresh_sftp_list_ui();
                    self.update_status_bar();
                }
            }
            IDC_SFTP_RETRY => {
                if let Some(pid) = self.active_pane_id() {
                    let n = self
                        .pane_by_id_mut(pid)
                        .map(|p| p.sftp.queue.retry_failed())
                        .unwrap_or(0);
                    if n > 0 {
                        self.kick_sftp_queue(pid);
                        self.toast_msg = format!("已重试 {n} 个失败的 SFTP 任务");
                    }
                    self.refresh_sftp_list_ui();
                    self.sync_action_states();
                    self.relayout();
                    self.update_status_bar();
                }
            }
            IDC_SFTP_MKDIR => {
                if let Some(tab) = self.active_pane_ref() {
                    if let Some(client) = tab.sftp.client.clone() {
                        let dir = tab.sftp.current_path.clone();
                        let tx = tab.sftp.async_tx.clone();
                        if let Some(name) = show_text_input_dialog(
                            self.hinst,
                            self.hwnd,
                            self.sftp_host,
                            "新建远端文件夹",
                            "请输入新文件夹名称:",
                            "new_folder",
                        ) {
                            if !name.contains('/') {
                                let target = join_remote_path(&dir, &name);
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
                }
            }
            IDC_SFTP_CANCEL => {
                if let Some(tab) = self.active_pane_mut() {
                    tab.sftp.queue.cancel_all();
                }
                self.toast_msg = "已取消 SFTP 传输队列".to_string();
                self.refresh_sftp_list_ui();
                self.sync_action_states();
                self.relayout();
                self.update_status_bar();
            }
            IDC_QCMD_ADD => {
                if let Some(qc) = show_quick_cmd_dialog(self.hinst, self.hwnd, &self.active_qcmd_group, None) {
                    if self.storage.upsert_quick_command(&qc).is_ok() {
                        self.quick_commands = self.storage.list_quick_commands().unwrap_or_default();
                        self.active_qcmd_group = qc.group;
                        self.refresh_quick_cmd_groups();
                        self.relayout();
                    }
                }
            }
            IDC_QCMD_MANAGE | IDM_QCMD_MANAGE => {
                if let Some((updated, deleted_ids)) = show_quick_cmd_manager_dialog(
                    self.hinst,
                    self.hwnd,
                    &self.active_qcmd_group,
                    &self.quick_commands,
                ) {
                    for del_id in deleted_ids {
                        let _ = self.storage.delete_quick_command(&del_id);
                    }
                    for qc in updated {
                        let _ = self.storage.upsert_quick_command(&qc);
                    }
                    self.quick_commands = self.storage.list_quick_commands().unwrap_or_default();
                    self.refresh_quick_cmd_groups();
                    self.relayout();
                    self.toast_msg = "快捷命令列表已更新并保存".to_string();
                    self.update_status_bar();
                }
            }
            IDM_KNOWN_HOSTS_MGR => {
                let hosts = self.storage.list_known_hosts().unwrap_or_default();
                let deleted = show_known_hosts_dialog(self.hinst, self.hwnd, &hosts);
                if !deleted.is_empty() {
                    for (host, port) in &deleted {
                        let _ = self.storage.delete_known_host(host, *port);
                    }
                    self.toast_msg = format!("已移除 {} 条 SSH 主机指纹记录", deleted.len());
                    self.update_status_bar();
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
                    let pt = self.settings.font_size.round() as i32;
                    for pane in &mut self.panes {
                        if let Some(cs) = canvas_state_mut(pane.canvas_hwnd) {
                            cs.font_pt = pt;
                            cs.rebuild_fonts(pane.canvas_hwnd);
                            let (c, r) = cs.measure_grid(pane.canvas_hwnd);
                            pane.engine
                                .set_cell_metrics(cs.cell_w.max(1) as u16, cs.cell_h.max(1) as u16);
                            pane.resize_pty_if_changed(c, r);
                        }
                    }
                    self.build_menu();
                    self.apply_language_labels();
                    self.sync_tab_strip();
                    self.relayout();
                    self.sync_canvas_snapshot();
                    self.toast_msg = if self.storage.is_temporary() {
                        "系统选项已在临时模式生效（重启后不保留）".to_string()
                    } else {
                        "系统选项已保存并生效".to_string()
                    };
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
                        let is_ssh_sess = self
                            .sessions
                            .iter()
                            .find(|s| s.id == sid)
                            .map(|s| s.protocol == Protocol::Ssh)
                            .unwrap_or(false);
                        let pop = CreatePopupMenu();
                        append_menu_item(pop, IDM_CTX_SESS_CONNECT, "连接会话");
                        if is_ssh_sess {
                            append_menu_item(pop, IDM_CTX_SESS_OPEN_SFTP, "以独立 SFTP 标签打开");
                        }
                        append_menu_item(pop, IDM_CTX_SESS_EDIT, "编辑会话...");
                        append_menu_item(pop, IDM_CTX_SESS_RENAME, "重命名会话...");
                        append_menu_item(pop, IDM_CTX_SESS_DUPLICATE, "复制会话");
                        AppendMenuW(pop, MF_SEPARATOR, 0, ptr::null());
                        append_menu_item(pop, IDM_CTX_SESS_DELETE, "删除会话...");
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
                            IDM_CTX_SESS_OPEN_SFTP => {
                                if let Some(s) = self.sessions.iter().find(|s| s.id == sid).cloned() {
                                    self.open_standalone_sftp_tab(&s);
                                }
                            }
                            IDM_CTX_SESS_EDIT => {
                                if let Some(s) = self.sessions.iter().find(|s| s.id == sid).cloned() {
                                    if let Some(updated) = show_session_editor_dialog(
                                        self.hinst,
                                        self.hwnd,
                                        &s,
                                        false,
                                        &self.sessions,
                                    ) {
                                        if let Err(e) = self.storage.upsert_session(&updated) {
                                            self.toast_msg = format!("更新会话失败: {e}");
                                        } else {
                                            self.sessions = self.storage.list_sessions().unwrap_or_default();
                                            self.refresh_session_tree();
                                            for p in &mut self.panes {
                                                if p.session_id.as_deref() == Some(&sid) {
                                                    p.title = updated.name.clone();
                                                    p.launch_config = updated.clone();
                                                    p.input_overrides = updated.input_overrides.clone();
                                                    p.decoder.set_encoding(TextEncoding::from_name(&updated.encoding));
                                                }
                                            }
                                            self.sync_tab_strip();
                                        }
                                        self.update_status_bar();
                                    }
                                }
                            }
                            IDM_CTX_SESS_RENAME => {
                                if let Some(s) = self.sessions.iter().find(|s| s.id == sid).cloned() {
                                    if let Some(new_name) = show_text_input_dialog(
                                        self.hinst,
                                        self.hwnd,
                                        self.sess_host,
                                        "重命名会话",
                                        "请输入新的会话名称:",
                                        &s.name,
                                    ) {
                                        match self.storage.rename_session(&sid, &new_name) {
                                            Ok(()) => {
                                                self.sessions = self.storage.list_sessions().unwrap_or_default();
                                                self.refresh_session_tree();
                                                self.refresh_recent_menu();
                                                // Sync all open tabs bound to this immutable SessionId (Task 1.2)!
                                                for p in &mut self.panes {
                                                    if p.session_id.as_deref() == Some(&sid) {
                                                        p.title = new_name.clone();
                                                        p.launch_config.name = new_name.clone();
                                                    }
                                                }
                                                self.sync_tab_strip();
                                                self.toast_msg = format!("已重命名为「{new_name}」");
                                            }
                                            Err(e) => {
                                                self.toast_msg = format!("重命名失败: {e}");
                                            }
                                        }
                                        self.update_status_bar();
                                    }
                                }
                            }
                            IDM_CTX_SESS_DUPLICATE => {
                                if let Some(orig) = self.sessions.iter().find(|s| s.id == sid).cloned() {
                                    let existing: HashSet<String> =
                                        self.sessions.iter().map(|x| x.name.to_ascii_lowercase()).collect();
                                    let mut n = 2usize;
                                    let copy_name = loop {
                                        let cand = format!("{} (副本 {n})", orig.name);
                                        if !existing.contains(&cand.to_ascii_lowercase()) {
                                            break cand;
                                        }
                                        n += 1;
                                    };
                                    let mut dup = orig;
                                    dup.id = Uuid::new_v4().to_string();
                                    dup.name = copy_name.clone();
                                    if self.storage.upsert_session(&dup).is_ok() {
                                        self.sessions = self.storage.list_sessions().unwrap_or_default();
                                        self.refresh_session_tree();
                                        self.toast_msg = format!("已复制会话「{copy_name}」");
                                        self.update_status_bar();
                                    }
                                }
                            }
                            IDM_CTX_SESS_DELETE => {
                                if let Some(s) = self.sessions.iter().find(|x| x.id == sid).cloned() {
                                    let msg = to_wide(&format!("确定删除会话「{}」吗？", s.name));
                                    let ttl = to_wide("确认删除会话");
                                    if MessageBoxW(self.hwnd, msg.as_ptr(), ttl.as_ptr(), MB_YESNO | MB_ICONWARNING) == IDYES {
                                        if let Err(e) = self.storage.delete_session(&sid) {
                                            self.toast_msg = format!("删除失败 ({e})");
                                            self.update_status_bar();
                                            return;
                                        }
                                        // Detach deleted SessionId from open tabs so a later same-name session won't bind!
                                        for p in &mut self.panes {
                                            if p.session_id.as_deref() == Some(&sid) {
                                                p.session_id = None;
                                            }
                                        }
                                        self.sessions = self.storage.list_sessions().unwrap_or_default();
                                        self.refresh_session_tree();
                                        self.refresh_recent_menu();
                                    }
                                }
                            }
                            _ => {}
                        }
                    }
                }
            }
        } else if id == IDC_SFTP_LIST {
            if nm.code == NM_DBLCLK {
                let sel_indices = self.selected_sftp_indices();
                if let Some(&sel_idx) = sel_indices.first() {
                    if let Some(entry) = self
                        .active_pane_ref()
                        .and_then(|t| t.sftp.visible_entries().get(sel_idx).map(|e| (*e).clone()))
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
                    append_menu_item(pop, IDM_CTX_SFTP_RENAME, "重命名...");
                    AppendMenuW(pop, MF_SEPARATOR, 0, ptr::null());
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
                        IDM_CTX_SFTP_RENAME => self.sftp_rename_selected(),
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

            let ui = UiChromeLabels::for_lang(self.settings.language);
            draw_header(self.session_header_rc, ui.sessions_header);
            draw_header(self.sftp_header_rc, ui.sftp_header);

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
        self.stop_broadcast();
        self.cancel_right_click_paste_timer();
        if self.sync_timer_active {
            unsafe { KillTimer(self.hwnd, TIMER_ID_SYNC_FLUSH) };
        }
        for mut pane in self.panes.drain(..) {
            pane.shutdown();
            if !pane.canvas_hwnd.is_null() {
                unsafe { DestroyWindow(pane.canvas_hwnd) };
            }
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
        let Some(mut app) = MainApp::new(hinst, hwnd) else {
            return -1;
        };
        app.build_controls();
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, Box::into_raw(Box::new(app)) as isize);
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
            if matches!(mode, DragMode::ResizeLeft | DragMode::ResizeRight) {
                app.settings.left_sidebar_width = app.left_w;
                app.settings.right_sidebar_width = app.right_w;
                let _ = app.storage.save_settings(&app.settings);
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
        WM_DEVICECHANGE => {
            if wparam == DBT_DEVNODES_CHANGED {
                let fresh: Vec<String> = list_serial_ports()
                    .into_iter()
                    .map(|p| p.port_name)
                    .collect();
                if fresh != app.known_serial_ports {
                    app.known_serial_ports = fresh.clone();
                    app.toast_msg = if fresh.is_empty() {
                        "串口设备变动：当前无可用 COM 端口".to_string()
                    } else {
                        format!("检测到串口设备变动：{}", fresh.join(", "))
                    };
                    app.update_status_bar();
                }
            }
            0
        }
        WM_APP_NET_WAKE => {
            app.poll_all_events();
            0
        }
        WM_APP_INPUT_FAILED => {
            let id = PaneId(wparam as u64);
            if let Some(pane) = app.pane_by_id(id) {
                app.toast_msg = format!("{} 输入未发送，连接已关闭或发送缓冲区已满", pane.title);
                app.update_status_bar();
            }
            0
        }
        WM_APP_SHORTCUT => {
            app.handle_shortcut(wparam);
            0
        }
        WM_AUTOCOMPLETE_ACCEPT => {
            app.accept_autocomplete();
            0
        }
        WM_TIMER => {
            app.handle_timer(wparam);
            0
        }
        WM_CANVAS_EVENT => {
            if lparam != 0 {
                let ev = &*(lparam as *const CanvasEvent);
                app.handle_canvas_event(PaneId(wparam as u64), ev);
            }
            0
        }
        WM_TAB_ACTIVATE => {
            app.activate_tab(wparam);
            0
        }
        WM_TAB_CLOSE => {
            let _ = app.close_tab(wparam);
            0
        }
        WM_TAB_NEW => {
            let s = SessionConfig::new_local("PowerShell");
            app.open_session(&s, None);
            0
        }
        WM_TAB_REORDER => {
            app.reorder_tab(wparam, lparam as usize);
            0
        }
        WM_TAB_CONTEXT_MENU => {
            app.show_tab_context_menu(wparam);
            0
        }
        WM_DPICHANGED => {
            let new_dpi = (wparam & 0xFFFF) as u32;
            if new_dpi >= 72 {
                DeleteObject(app.ui_font);
                DeleteObject(app.ui_font_bold);
                app.ui_font = create_ui_font(new_dpi, 9, false);
                app.ui_font_bold = create_ui_font(new_dpi, 9, true);
                for pane in &app.panes {
                    if let Some(cs) = canvas_state_mut(pane.canvas_hwnd) {
                        cs.rebuild_fonts(pane.canvas_hwnd);
                    }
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
