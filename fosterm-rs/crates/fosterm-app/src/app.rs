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
use crate::dialogs::{
    show_auth_prompt_dialog, show_host_key_dialog, show_import_preview_dialog,
    show_known_hosts_dialog, show_multiline_paste_dialog, show_quick_cmd_dialog,
    show_quick_cmd_manager_dialog, show_session_editor_dialog, show_settings_dialog,
    show_sftp_conflict_dialog, show_storage_error_dialog, show_text_input_dialog,
    show_transfer_queue_dialog, StorageFailureAction, TransferQueueAction,
};
use crate::ext_launch::{launch_rdp_session, launch_vnc_session, launch_web_session};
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
use self::transfer::queue::QueueItem;
use crate::win_util::{
    apply_dark_titlebar, clipboard_get_text, clipboard_set_text, create_ui_font, get_window_text,
    rgb, scale_px, set_window_text, to_wide, window_dpi,
};
use fosterm_core::sftp_policy::{
    format_byte_size, join_remote_path, resolve_transfer_batch, ExistingEntry, TransferCandidate,
    TransferDirection,
};
use fosterm_core::{
    parse_quick_command_steps, parse_quick_connect_checked, AppSettings,
    AppTheme, EscapeMode, LocalShellKind, Protocol, QuickCommand, SessionConfig,
};
use fosterm_import::legacy::{preview_legacy_server_db, resolve_import_duplicates};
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
const WM_DOCK_CANVAS: u32 = WM_APP + 35;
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
const IDM_NEW_VNC: u16 = 1016;
const IDM_IMPORT_LEGACY_DB: u16 = 1008;
const IDM_IMPORT_CRT_SESSIONS: u16 = 1004;
const IDM_IMPORT_CRT_BUTTONS: u16 = 1005;
const IDM_IMPORT_WINDTERM: u16 = 1006;
const IDM_IMPORT_XSHELL: u16 = 1014;
const IDM_SESSION_MANAGER: u16 = 1015;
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
const IDM_TUNNEL_MGR: u16 = 1207;
const IDM_PLAYBOOK_MGR: u16 = 1208;
const IDM_PROFILE_BACKUP: u16 = 1209;
const IDM_PROFILE_RESTORE: u16 = 1210;
const IDM_PLAYBOOK_CANCEL: u16 = 1211;
const IDM_ABOUT: u16 = 1301;
const IDM_CHECK_UPDATE: u16 = 1302;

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
const IDM_TAB_FLOAT: u16 = 1808;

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

mod commands {
    pub(super) mod automation;
    mod broadcast;
    mod quick_command;
    mod dispatch;
}
pub(crate) mod input {
    mod router;
    mod permissions;
    pub(crate) mod shortcuts;
}
mod session {
    mod connection;
    mod migration;
    mod reconnect;
    mod events;
}
pub(crate) mod transfer {
    mod controller;
    mod conflict;
    pub(crate) mod queue;
}
mod workspace {
    mod floating;
    mod lifecycle;
    mod split;
    mod tabs;
}
mod layout;

use input::shortcuts;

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
    update_check: Option<commands::automation::UpdateCheck>,
    tunnel_runtime: fosterm_net::tunnel::StandaloneTunnelRuntime,
    playbook_cancel: Option<Arc<AtomicBool>>,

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
    floating: HashMap<PaneId, HWND>,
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
            update_check: None,
            tunnel_runtime: fosterm_net::tunnel::StandaloneTunnelRuntime::new(),
            playbook_cancel: None,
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
            floating: HashMap::new(),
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

    pub(in crate::app) fn apply_theme(&mut self) {
        self.dark_mode = !matches!(self.settings.theme, AppTheme::Light);
        apply_dark_titlebar(self.hwnd, self.dark_mode);
        let (bg_col, panel_col) = Self::palette_colors(self.dark_mode);
        unsafe {
            DeleteObject(self.bg_brush);
            DeleteObject(self.panel_brush);
            self.bg_brush = CreateSolidBrush(bg_col);
            self.panel_brush = CreateSolidBrush(panel_col);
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
            append_menu_item(file_menu, IDM_NEW_VNC, tr(lang, "新建 VNC 远程桌面...", "New VNC Session..."));
            append_menu_item(file_menu, IDM_NEW_WEB, tr(lang, "新建 Web 收藏...", "New Web Bookmark..."));
            append_menu_item(file_menu, IDM_NEW_LOCAL, &self.bindings.label(3, tr(lang, "新建默认本地终端(&L)", "New &Local Shell")));
            append_menu_item(file_menu, IDM_SESSION_MANAGER, tr(lang, "会话管理器 (搜索/批量/排序)...", "Session Manager..."));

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
            append_menu_item(file_menu, IDM_IMPORT_CRT_SESSIONS, tr(lang, "导入 SecureCRT 会话 (目录/XML)...", "Import SecureCRT Sessions (Dir/XML)..."));
            append_menu_item(file_menu, IDM_IMPORT_CRT_BUTTONS, tr(lang, "导入 SecureCRT 快捷按钮 (.ini)...", "Import SecureCRT ButtonBar (.ini)..."));
            append_menu_item(file_menu, IDM_IMPORT_WINDTERM, tr(lang, "导入 WindTerm 会话 (文件/目录)...", "Import WindTerm Sessions (File/Dir)..."));
            append_menu_item(file_menu, IDM_IMPORT_XSHELL, tr(lang, "导入 XShell 会话目录...", "Import XShell Sessions..."));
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
            append_menu_item(tools_menu, IDM_TUNNEL_MGR, tr(lang, "独立 SSH 隧道管理...", "SSH Tunnel Manager..."));
            append_menu_item(tools_menu, IDM_PLAYBOOK_MGR, tr(lang, "Playbook 自动化剧本...", "Playbook Automation..."));
            append_menu_item(tools_menu, IDM_PLAYBOOK_CANCEL, tr(lang, "取消运行中的 Playbook", "Cancel Running Playbook"));
            AppendMenuW(tools_menu, MF_SEPARATOR, 0, ptr::null());
            append_menu_item(tools_menu, IDM_PROFILE_BACKUP, tr(lang, "备份资料库...", "Backup Profile Database..."));
            append_menu_item(tools_menu, IDM_PROFILE_RESTORE, tr(lang, "恢复资料库...", "Restore Profile Database..."));
            AppendMenuW(tools_menu, MF_SEPARATOR, 0, ptr::null());
            append_menu_item(tools_menu, IDM_TAB_RECONNECT, tr(lang, "重新连接当前窗格", "Reconnect Current Pane"));
            append_menu_item(tools_menu, IDM_TAB_RECONNECT_ALL, tr(lang, "重新连接全部窗格", "Reconnect All Panes"));
            append_menu_item(tools_menu, IDM_TAB_DISCONNECT, tr(lang, "断开当前窗格", "Disconnect Current Pane"));
            AppendMenuW(tools_menu, MF_SEPARATOR, 0, ptr::null());
            append_menu_item(tools_menu, IDM_SETTINGS, tr(lang, "系统选项(&O)...", "&Options..."));
            append_submenu(menu, tools_menu, ui.menu_tools);

            let help_menu = CreatePopupMenu();
            append_menu_item(help_menu, IDM_CHECK_UPDATE, tr(lang, "检查内网更新(&U)...", "Check for &Updates..."));
            AppendMenuW(help_menu, MF_SEPARATOR, 0, ptr::null());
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
            .map(|p| p.protocol.is_ssh_family() && p.status == TabStatus::Connected)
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
                pane.map(|p| p.protocol.is_ssh_family()).unwrap_or(false),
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

        if self.settings.auto_check_updates {
            self.start_update_check(false);
        }
        if !self.restore_startup_workspace() {
            let welcome = SessionConfig::new_local("Local PowerShell");
            self.open_session(&welcome, None);
        }
        self.relayout();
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
                    Protocol::Sftp => "[SFTP]",
                    Protocol::Telnet => "[TLN]",
                    Protocol::RLogin => "[RLG]",
                    Protocol::Serial => "[COM]",
                    Protocol::LocalShell => "[LOC]",
                    Protocol::Rdp => "[RDP]",
                    Protocol::Vnc => "[VNC]",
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
        WM_DOCK_CANVAS => {
            app.dock_canvas(wparam as HWND);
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
            if app.panes.iter().any(|p| p.sftp.is_scanning() || p.sftp.queue.has_active_work() || p.sftp.queue.failed_count() > 0) {
                let msg = to_wide("仍有未完成的文件传输。退出将放弃本次续传记录，确定退出吗？");
                let title = to_wide("确认退出");
                if MessageBoxW(hwnd, msg.as_ptr(), title.as_ptr(), MB_YESNO | MB_ICONWARNING) != IDYES {
                    return 0;
                }
            }
            app.save_workspace_snapshot();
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
