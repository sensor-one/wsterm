//! Pure Win32 native modal dialogs:
//! - Panel-scoped SFTP duplicate-file conflict dialog (strictly centered in SFTP panel HWND)
//! - Session Editor (SSH / Serial / Local Shell, `$TERM` dropdown, DPAPI password encryption)
//! - Quick Command Editor (Group, Label, Command, Auto-Enter, Escape/SecureCRT mode)
//! - System Options Dialog (Theme, Font Size, Default `$TERM`, Quick Button Width, Tab Widths, Keepalive)

#![allow(unsafe_code)]

use crate::app::transfer::queue::QueueItem;
use crate::win_util::{
    center_pos_in_hwnd, create_ui_font, fit_modal_dpi, get_window_text, monitor_work_size,
    scale_px, set_window_text, to_wide, window_dpi,
};
use fosterm_core::sftp_policy::{
    format_byte_size, ConflictAction, ConflictChoice, TransferDirection,
};
use fosterm_core::{
    format_tunnel_rules, normalize_term_type, parse_tunnel_rules, AppLanguage, AppSettings,
    AppTheme, AuthMethod, InputSettings, Protocol, QuickCommand, SerialFlowControl, SerialParity,
    SessionConfig, TuiRightClickMode, SUPPORTED_TERM_TYPES,
};
use fosterm_import::legacy::{DuplicatePolicy, LegacyImportPreview};
use fosterm_net::serial::list_serial_ports;
use fosterm_net::{AuthPromptQuestion, HostKeyDecision};
use fosterm_storage::KnownHostRecord;
use fosterm_vault::{protect_secret, unprotect_secret};
use std::ptr;
use windows_sys::Win32::Foundation::{HINSTANCE, HWND, LPARAM, LRESULT, WPARAM};
use windows_sys::Win32::Graphics::Gdi::{DeleteObject, GetSysColorBrush, HFONT, COLOR_BTNFACE};
use windows_sys::Win32::UI::Controls::{BST_CHECKED, BST_UNCHECKED};
use windows_sys::Win32::UI::Input::KeyboardAndMouse::{EnableWindow, GetFocus, SetFocus, VK_ESCAPE};
use windows_sys::Win32::UI::WindowsAndMessaging::{
    CreateWindowExW, DefWindowProcW, DestroyWindow, DispatchMessageW, GetMessageW,
    GetNextDlgTabItem, GetWindowLongPtrW, IsChild, IsDialogMessageW, LoadCursorW, RegisterClassW,
    SendMessageW, SetWindowLongPtrW, ShowWindow, TranslateMessage, BM_GETCHECK, BM_SETCHECK,
    BS_AUTOCHECKBOX,
    BS_DEFPUSHBUTTON, BS_PUSHBUTTON, CBS_DROPDOWNLIST, CB_ADDSTRING, CB_GETCURSEL, CB_RESETCONTENT,
    CB_SETCURSEL,
    ES_AUTOHSCROLL, ES_MULTILINE, ES_PASSWORD, ES_READONLY, ES_WANTRETURN, GWLP_USERDATA,
    IDC_ARROW, LBS_EXTENDEDSEL, LBS_NOINTEGRALHEIGHT, LBS_NOTIFY, LB_ADDSTRING, LB_GETCURSEL,
    LB_GETSELCOUNT, LB_GETSELITEMS, LB_RESETCONTENT, LB_SETCURSEL, MSG, SW_SHOW, WM_CLOSE,
    WM_COMMAND, WM_KEYDOWN, WM_SETFONT, WNDCLASSW, WS_BORDER,
    WS_CAPTION, WS_CHILD, WS_EX_DLGMODALFRAME, WS_POPUP, WS_SYSMENU, WS_TABSTOP, WS_VISIBLE,
    WS_VSCROLL,
};

const MODAL_CLASS: &str = "FOSTermModalDlg";

struct ModalLoopState {
    done: bool,
    result_cmd: u16,
    on_cmd: Option<Box<dyn FnMut(HWND, u16) -> Option<u16>>>,
}

pub fn register_modal_class(hinst: HINSTANCE) {
    let name = to_wide(MODAL_CLASS);
    unsafe {
        let wc = WNDCLASSW {
            style: 0,
            lpfnWndProc: Some(modal_wnd_proc),
            cbClsExtra: 0,
            cbWndExtra: 0,
            hInstance: hinst,
            hIcon: ptr::null_mut(),
            hCursor: LoadCursorW(ptr::null_mut(), IDC_ARROW),
            hbrBackground: GetSysColorBrush(COLOR_BTNFACE),
            lpszMenuName: ptr::null(),
            lpszClassName: name.as_ptr(),
        };
        RegisterClassW(&wc);
    }
}

unsafe extern "system" fn modal_wnd_proc(
    hwnd: HWND,
    msg: u32,
    wparam: WPARAM,
    lparam: LPARAM,
) -> LRESULT {
    let st_ptr = GetWindowLongPtrW(hwnd, GWLP_USERDATA) as *mut ModalLoopState;
    if st_ptr.is_null() {
        return DefWindowProcW(hwnd, msg, wparam, lparam);
    }
    let st = &mut *st_ptr;
    match msg {
        WM_COMMAND => {
            let cmd = (wparam & 0xFFFF) as u16;
            if let Some(cb) = st.on_cmd.as_mut() {
                if let Some(done_cmd) = cb(hwnd, cmd) {
                    st.result_cmd = done_cmd;
                    st.done = true;
                }
            }
            0
        }
        WM_CLOSE => {
            st.result_cmd = 0;
            st.done = true;
            0
        }
        _ => DefWindowProcW(hwnd, msg, wparam, lparam),
    }
}

fn run_modal_window<FBuild, FCmd>(
    hinst: HINSTANCE,
    owner: HWND,
    anchor: HWND,
    title: &str,
    w_96: i32,
    h_96: i32,
    build: FBuild,
    on_cmd: FCmd,
) -> u16
where
    FBuild: FnOnce(HWND, HFONT, u32),
    FCmd: FnMut(HWND, u16) -> Option<u16> + 'static,
{
    let ref_hwnd = if !anchor.is_null() { anchor } else { owner };
    let raw_dpi = window_dpi(ref_hwnd);
    let (work_w, work_h) = monitor_work_size(ref_hwnd);
    let (dpi, w, h) = fit_modal_dpi(w_96, h_96, raw_dpi, work_w, work_h);
    let (x, y) = center_pos_in_hwnd(ref_hwnd, w, h);

    let cls = to_wide(MODAL_CLASS);
    let ttl = to_wide(title);
    let font = create_ui_font(dpi, 9, false);

    let mut loop_state = Box::new(ModalLoopState {
        done: false,
        result_cmd: 0,
        on_cmd: Some(Box::new(on_cmd)),
    });
    let st_ptr = &mut *loop_state as *mut ModalLoopState;

    unsafe {
        if !owner.is_null() {
            EnableWindow(owner, 0);
        }
        let dlg = CreateWindowExW(
            WS_EX_DLGMODALFRAME,
            cls.as_ptr(),
            ttl.as_ptr(),
            WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_VISIBLE,
            x,
            y,
            w,
            h,
            owner,
            ptr::null_mut(),
            hinst,
            ptr::null(),
        );
        SetWindowLongPtrW(dlg, GWLP_USERDATA, st_ptr as isize);
        build(dlg, font, dpi);
        ShowWindow(dlg, SW_SHOW);
        // Preserve focus set by `build` on a child control; otherwise focus the first tab-stop control.
        let cur_focus = GetFocus();
        if cur_focus.is_null() || IsChild(dlg, cur_focus) == 0 {
            let first_tab = GetNextDlgTabItem(dlg, ptr::null_mut(), 0);
            if !first_tab.is_null() {
                SetFocus(first_tab);
            } else {
                SetFocus(dlg);
            }
        }

        let mut msg: MSG = std::mem::zeroed();
        while !(*st_ptr).done && GetMessageW(&mut msg, ptr::null_mut(), 0, 0) > 0 {
            if msg.message == WM_KEYDOWN && (msg.wParam as u16) == VK_ESCAPE {
                (*st_ptr).result_cmd = 0;
                (*st_ptr).done = true;
                break;
            }
            if IsDialogMessageW(dlg, &msg) == 0 {
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
        }

        let res = (*st_ptr).result_cmd;
        if !owner.is_null() {
            EnableWindow(owner, 1);
            SetFocus(owner);
        }
        DestroyWindow(dlg);
        DeleteObject(font);
        res
    }
}

fn mk_ctrl(
    hinst: HINSTANCE,
    parent: HWND,
    font: HFONT,
    class: &str,
    text: &str,
    style: u32,
    x: i32,
    y: i32,
    w: i32,
    h: i32,
    id: u16,
) -> HWND {
    let cls = to_wide(class);
    let txt = to_wide(text);
    unsafe {
        let ctrl = CreateWindowExW(
            0,
            cls.as_ptr(),
            txt.as_ptr(),
            WS_CHILD | WS_VISIBLE | style,
            x,
            y,
            w,
            h,
            parent,
            id as usize as _,
            hinst,
            ptr::null(),
        );
        SendMessageW(ctrl, WM_SETFONT, font as usize, 1);
        ctrl
    }
}

fn add_combo_items(combo: HWND, items: &[&str], selected: usize) {
    unsafe {
        for &item in items {
            let w = to_wide(item);
            SendMessageW(combo, CB_ADDSTRING, 0, w.as_ptr() as isize);
        }
        SendMessageW(combo, CB_SETCURSEL, selected, 0);
    }
}

/// Show SFTP upload/download duplicate-file confirmation strictly centered inside `sftp_panel_hwnd`!
pub fn show_sftp_conflict_dialog(
    hinst: HINSTANCE,
    owner: HWND,
    sftp_panel_hwnd: HWND,
    direction: TransferDirection,
    file_name: &str,
    src_size: u64,
    dst_size: u64,
    type_mismatch: bool,
    remaining_conflicts: usize,
) -> ConflictChoice {
    const ID_OVERWRITE: u16 = 101;
    const ID_SKIP: u16 = 102;
    const ID_CANCEL: u16 = 103;
    const ID_APPLY_ALL: u16 = 104;

    let mut chk_hwnd: HWND = ptr::null_mut();
    let dir_txt = match direction {
        TransferDirection::Upload => "上传",
        TransferDirection::Download => "下载",
    };
    let headline = if type_mismatch {
        format!("目标路径已存在不同类型的同名条目 \"{file_name}\"，无法覆盖。")
    } else {
        format!("目标路径已存在同名文件 \"{file_name}\"，是否覆盖？（{dir_txt}）")
    };
    let detail = format!(
        "源文件大小：{}    |    已存在大小：{}",
        format_byte_size(src_size),
        format_byte_size(dst_size)
    );

    let chk_cell = std::rc::Rc::new(std::cell::Cell::new(false));
    let chk_cell_cb = chk_cell.clone();
    let chk_hwnd_cell = std::rc::Rc::new(std::cell::Cell::new(ptr::null_mut::<std::ffi::c_void>()));
    let chk_hwnd_cb = chk_hwnd_cell.clone();

    let cmd = run_modal_window(
        hinst,
        owner,
        sftp_panel_hwnd,
        "文件已存在",
        330,
        185,
        |dlg, font, dpi| {
            let s = |v| scale_px(v, dpi);
            mk_ctrl(hinst, dlg, font, "STATIC", &headline, 0, s(12), s(12), s(296), s(36), 0);
            mk_ctrl(hinst, dlg, font, "STATIC", &detail, 0, s(12), s(54), s(296), s(20), 0);
            if remaining_conflicts > 1 && !type_mismatch {
                let lbl = format!("对后续 {remaining_conflicts} 个同名冲突应用此操作");
                chk_hwnd = mk_ctrl(
                    hinst,
                    dlg,
                    font,
                    "BUTTON",
                    &lbl,
                    BS_AUTOCHECKBOX as u32 | WS_TABSTOP,
                    s(12),
                    s(82),
                    s(290),
                    s(22),
                    ID_APPLY_ALL,
                );
                chk_hwnd_cell.set(chk_hwnd);
            }
            if !type_mismatch {
                mk_ctrl(
                    hinst,
                    dlg,
                    font,
                    "BUTTON",
                    "覆盖",
                    BS_DEFPUSHBUTTON as u32 | WS_TABSTOP,
                    s(78),
                    s(114),
                    s(72),
                    s(26),
                    ID_OVERWRITE,
                );
            }
            mk_ctrl(
                hinst,
                dlg,
                font,
                "BUTTON",
                "跳过",
                BS_PUSHBUTTON as u32 | WS_TABSTOP,
                s(158),
                s(114),
                s(72),
                s(26),
                ID_SKIP,
            );
            mk_ctrl(
                hinst,
                dlg,
                font,
                "BUTTON",
                "取消",
                BS_PUSHBUTTON as u32 | WS_TABSTOP,
                s(238),
                s(114),
                s(72),
                s(26),
                ID_CANCEL,
            );
        },
        move |_dlg, cmd| match cmd {
            ID_OVERWRITE | ID_SKIP | ID_CANCEL => {
                let h = chk_hwnd_cb.get();
                if !h.is_null() {
                    let checked = unsafe { SendMessageW(h, BM_GETCHECK, 0, 0) == BST_CHECKED as isize };
                    chk_cell_cb.set(checked);
                }
                Some(cmd)
            }
            _ => None,
        },
    );

    let action = match cmd {
        ID_OVERWRITE => ConflictAction::Overwrite,
        ID_SKIP => ConflictAction::Skip,
        _ => ConflictAction::Cancel,
    };
    ConflictChoice {
        action,
        apply_to_all: chk_cell.get(),
    }
}

/// Native Win32 Session Editor Dialog (SSH / Telnet / RLogin / Serial / Local / RDP / Web).
pub fn show_session_editor_dialog(
    hinst: HINSTANCE,
    owner: HWND,
    initial: &SessionConfig,
    is_new: bool,
    all_sessions: &[SessionConfig],
) -> Option<SessionConfig> {
    const ID_OK: u16 = 201;
    const ID_CANCEL: u16 = 202;
    const ID_BROWSE_KEY: u16 = 203;
    const ID_REFRESH_COM: u16 = 204;
    const ID_PROTO: u16 = 210;
    const ID_NAME: u16 = 211;
    const ID_GROUP: u16 = 212;
    const ID_HOST: u16 = 213;
    const ID_PORT: u16 = 214;
    const ID_USER: u16 = 215;
    const ID_PWD: u16 = 216;
    const ID_KEY: u16 = 217;
    const ID_TERM: u16 = 218;
    const ID_COM: u16 = 219;
    const ID_BAUD: u16 = 220;

    let mut out_session = initial.clone();
    let plain_pwd = initial
        .encrypted_password
        .as_deref()
        .and_then(|c| unprotect_secret(c).ok())
        .unwrap_or_default();

    let collect_ports = |preferred: &str| -> Vec<String> {
        let mut list: Vec<String> = list_serial_ports()
            .into_iter()
            .map(|p| p.port_name)
            .collect();
        if !preferred.is_empty() && !list.iter().any(|p| p.eq_ignore_ascii_case(preferred)) {
            list.insert(0, preferred.to_ascii_uppercase());
        }
        if list.is_empty() {
            list.push("COM1".to_string());
        }
        list
    };
    let com_labels = std::rc::Rc::new(std::cell::RefCell::new(collect_ports(
        &initial.serial.port_name,
    )));
    let com_labels_build = com_labels.clone();
    let com_labels_cmd = com_labels.clone();

    let bauds = ["9600", "19200", "38400", "57600", "115200", "230400", "460800", "921600"];
    let data_bits_opts = ["8", "7", "6", "5"];
    let stop_bits_opts = ["1", "2"];
    let parity_opts = ["无校验", "奇校验", "偶校验"];
    let flow_opts = ["无流控", "XON/XOFF", "RTS/CTS"];

    let mut jump_ids: Vec<Option<String>> = vec![None];
    let mut jump_labels: Vec<String> = vec!["(直连 / 不使用跳板机)".to_string()];
    for s in all_sessions {
        if s.protocol == Protocol::Ssh && s.id != initial.id {
            jump_ids.push(Some(s.id.clone()));
            jump_labels.push(format!("{} ({}@{}:{})", s.name, s.username, s.host, s.port));
        }
    }
    if let Some(id) = &initial.jump_session_id {
        if !jump_ids.iter().any(|entry| entry.as_ref() == Some(id)) {
            jump_ids.push(Some(id.clone()));
            jump_labels.push(format!("跳板机不可用，请重新选择 ({id})"));
        }
    }
    let mut term_labels: Vec<&str> = vec!["继承全局设置"];
    let mut term_values: Vec<String> = vec![String::new()];
    for &t in SUPPORTED_TERM_TYPES {
        term_labels.push(t);
        term_values.push(t.to_string());
    }
    let init_term_trim = initial.term_type.trim();
    if !init_term_trim.is_empty()
        && !term_values
            .iter()
            .skip(1)
            .any(|name| name.eq_ignore_ascii_case(init_term_trim))
    {
        term_labels.push(init_term_trim);
        term_values.push(init_term_trim.to_string());
    }
    let term_names_for_save = term_values;
    let jump_idx = initial
        .jump_session_id
        .as_ref()
        .and_then(|jid| jump_ids.iter().position(|x| x.as_deref() == Some(jid.as_str())))
        .unwrap_or(0);
    let tunnel_init = format_tunnel_rules(&initial.local_forwards);

    let ctrls = std::rc::Rc::new(std::cell::RefCell::new(
        [ptr::null_mut::<std::ffi::c_void>(); 20],
    ));
    let ctrls_build = ctrls.clone();
    let ctrls_cmd = ctrls.clone();

    let result_slot = std::rc::Rc::new(std::cell::RefCell::new(None::<SessionConfig>));
    let result_cmd = result_slot.clone();

    let title = if is_new { "新建会话" } else { "编辑会话" };
    let cmd = run_modal_window(
        hinst,
        owner,
        owner,
        title,
        460,
        610,
        |dlg, font, dpi| {
            let s = |v| scale_px(v, dpi);
            let mut y = 10;
            let row = |y: &mut i32, lbl: &str| {
                mk_ctrl(hinst, dlg, font, "STATIC", lbl, 0, s(14), s(*y + 3), s(110), s(20), 0);
                let cur = *y;
                *y += 28;
                cur
            };

            let y0 = row(&mut y, "协议:");
            let h_proto = mk_ctrl(hinst, dlg, font, "COMBOBOX", "", CBS_DROPDOWNLIST as u32 | WS_TABSTOP, s(128), s(y0), s(300), s(180), ID_PROTO);
            add_combo_items(
                h_proto,
                &[
                    "SSH",
                    "SFTP (仅文件传输)",
                    "Telnet",
                    "RLogin",
                    "Serial (串口)",
                    "Local Shell (本地终端)",
                    "RDP (远程桌面)",
                    "Web (浏览器 URL)",
                    "VNC (暂未内置)",
                ],
                match initial.protocol {
                    Protocol::Ssh => 0,
                    Protocol::Sftp => 1,
                    Protocol::Telnet => 2,
                    Protocol::RLogin => 3,
                    Protocol::Serial => 4,
                    Protocol::LocalShell => 5,
                    Protocol::Rdp => 6,
                    Protocol::Web => 7,
                    Protocol::Vnc => 8,
                },
            );

            let y1 = row(&mut y, "会话名称:");
            let h_name = mk_ctrl(hinst, dlg, font, "EDIT", &initial.name, WS_BORDER | ES_AUTOHSCROLL as u32 | WS_TABSTOP, s(128), s(y1), s(300), s(22), ID_NAME);

            let y2 = row(&mut y, "分组 (支持 A/B):");
            let h_group = mk_ctrl(hinst, dlg, font, "EDIT", &initial.group, WS_BORDER | ES_AUTOHSCROLL as u32 | WS_TABSTOP, s(128), s(y2), s(300), s(22), ID_GROUP);

            let y3 = row(&mut y, "主机 / URL / 端口:");
            let h_host = mk_ctrl(hinst, dlg, font, "EDIT", &initial.host, WS_BORDER | ES_AUTOHSCROLL as u32 | WS_TABSTOP, s(128), s(y3), s(220), s(22), ID_HOST);
            let def_port = match initial.protocol {
                Protocol::Telnet => 23,
                Protocol::RLogin => 513,
                Protocol::Rdp => 3389,
                Protocol::Vnc => 5900,
                _ => 22,
            };
            let port_str = if initial.port == 0 { def_port.to_string() } else { initial.port.to_string() };
            let h_port = mk_ctrl(hinst, dlg, font, "EDIT", &port_str, WS_BORDER | ES_AUTOHSCROLL as u32 | WS_TABSTOP, s(354), s(y3), s(74), s(22), ID_PORT);

            let y4 = row(&mut y, "用户名:");
            let h_user = mk_ctrl(hinst, dlg, font, "EDIT", &initial.username, WS_BORDER | ES_AUTOHSCROLL as u32 | WS_TABSTOP, s(128), s(y4), s(300), s(22), ID_USER);

            let y5 = row(&mut y, "密码:");
            let h_pwd = mk_ctrl(hinst, dlg, font, "EDIT", &plain_pwd, WS_BORDER | ES_PASSWORD as u32 | ES_AUTOHSCROLL as u32 | WS_TABSTOP, s(128), s(y5), s(300), s(22), ID_PWD);

            let y6 = row(&mut y, "私钥文件(可选):");
            let key_init = initial.private_key_path.as_deref().unwrap_or("");
            let h_key = mk_ctrl(hinst, dlg, font, "EDIT", key_init, WS_BORDER | ES_AUTOHSCROLL as u32 | WS_TABSTOP, s(128), s(y6), s(232), s(22), ID_KEY);
            mk_ctrl(hinst, dlg, font, "BUTTON", "浏览...", BS_PUSHBUTTON as u32 | WS_TABSTOP, s(366), s(y6), s(62), s(22), ID_BROWSE_KEY);

            let y_jump = row(&mut y, "SSH 跳板机:");
            let h_jump = mk_ctrl(hinst, dlg, font, "COMBOBOX", "", CBS_DROPDOWNLIST as u32 | WS_TABSTOP, s(128), s(y_jump), s(300), s(160), 224);
            let jump_refs: Vec<&str> = jump_labels.iter().map(|s| s.as_str()).collect();
            add_combo_items(h_jump, &jump_refs, jump_idx);

            let y_tun = row(&mut y, "本地转发 (-L):");
            let h_tun = mk_ctrl(hinst, dlg, font, "EDIT", &tunnel_init, WS_BORDER | ES_AUTOHSCROLL as u32 | WS_TABSTOP, s(128), s(y_tun), s(300), s(22), 225);

            let y7 = row(&mut y, "终端类型 / 编码:");
            let h_term = mk_ctrl(hinst, dlg, font, "COMBOBOX", "", CBS_DROPDOWNLIST as u32 | WS_TABSTOP, s(128), s(y7), s(174), s(200), ID_TERM);
            let term_idx = if initial.term_type.trim().is_empty() {
                0
            } else {
                term_labels
                    .iter()
                    .enumerate()
                    .skip(1)
                    .find(|(_, t)| t.eq_ignore_ascii_case(initial.term_type.trim()))
                    .map(|(i, _)| i)
                    .unwrap_or(0)
            };
            add_combo_items(h_term, &term_labels, term_idx);

            let h_enc = mk_ctrl(hinst, dlg, font, "COMBOBOX", "", CBS_DROPDOWNLIST as u32 | WS_TABSTOP, s(308), s(y7), s(120), s(100), 221);
            let enc_idx = if initial.encoding.eq_ignore_ascii_case("GBK") { 1 } else { 0 };
            add_combo_items(h_enc, &["UTF-8", "GBK"], enc_idx);

            let y8 = row(&mut y, "串口 / 波特率:");
            let h_com = mk_ctrl(hinst, dlg, font, "COMBOBOX", "", CBS_DROPDOWNLIST as u32 | WS_TABSTOP, s(128), s(y8), s(112), s(160), ID_COM);
            {
                let cl = com_labels_build.borrow();
                let com_refs: Vec<&str> = cl.iter().map(|s| s.as_str()).collect();
                let com_idx = cl
                    .iter()
                    .position(|p| p.eq_ignore_ascii_case(&initial.serial.port_name))
                    .unwrap_or(0);
                add_combo_items(h_com, &com_refs, com_idx);
            }
            mk_ctrl(hinst, dlg, font, "BUTTON", "刷新", BS_PUSHBUTTON as u32 | WS_TABSTOP, s(244), s(y8), s(46), s(22), ID_REFRESH_COM);

            let h_baud = mk_ctrl(hinst, dlg, font, "COMBOBOX", "", CBS_DROPDOWNLIST as u32 | WS_TABSTOP, s(296), s(y8), s(132), s(160), ID_BAUD);
            let baud_str = initial.serial.baud_rate.to_string();
            let baud_idx = bauds.iter().position(|&b| b == baud_str).unwrap_or(4);
            add_combo_items(h_baud, &bauds, baud_idx);

            let y8b = row(&mut y, "数据/停止/校验/流:");
            let h_dbits = mk_ctrl(hinst, dlg, font, "COMBOBOX", "", CBS_DROPDOWNLIST as u32 | WS_TABSTOP, s(128), s(y8b), s(52), s(120), 226);
            let db_idx = match initial.serial.data_bits { 7 => 1, 6 => 2, 5 => 3, _ => 0 };
            add_combo_items(h_dbits, &data_bits_opts, db_idx);

            let h_sbits = mk_ctrl(hinst, dlg, font, "COMBOBOX", "", CBS_DROPDOWNLIST as u32 | WS_TABSTOP, s(184), s(y8b), s(48), s(100), 227);
            let sb_idx = if initial.serial.stop_bits == 2 { 1 } else { 0 };
            add_combo_items(h_sbits, &stop_bits_opts, sb_idx);

            let h_parity = mk_ctrl(hinst, dlg, font, "COMBOBOX", "", CBS_DROPDOWNLIST as u32 | WS_TABSTOP, s(236), s(y8b), s(86), s(100), 228);
            let par_idx = match initial.serial.parity {
                SerialParity::None => 0,
                SerialParity::Odd => 1,
                SerialParity::Even => 2,
            };
            add_combo_items(h_parity, &parity_opts, par_idx);

            let h_flow = mk_ctrl(hinst, dlg, font, "COMBOBOX", "", CBS_DROPDOWNLIST as u32 | WS_TABSTOP, s(326), s(y8b), s(102), s(100), 229);
            let flow_idx = match initial.serial.flow_control {
                SerialFlowControl::None => 0,
                SerialFlowControl::Software => 1,
                SerialFlowControl::Hardware => 2,
            };
            add_combo_items(h_flow, &flow_opts, flow_idx);

            let y9 = row(&mut y, "TUI 右键策略:");
            let h_rc = mk_ctrl(hinst, dlg, font, "COMBOBOX", "", CBS_DROPDOWNLIST as u32 | WS_TABSTOP, s(128), s(y9), s(300), s(140), 222);
            let rc_idx = match initial.input_overrides.tui_right_click_mode {
                None => 0,
                Some(TuiRightClickMode::PasteMiddleMenu) => 1,
                Some(TuiRightClickMode::AppPassthrough) => 2,
                Some(TuiRightClickMode::SinglePasteDoubleApp) => 3,
            };
            add_combo_items(
                h_rc,
                &[
                    "继承全局设置",
                    "右键粘贴 / 中键菜单",
                    "右键直通应用 / 中键粘贴 (Herdr 推荐)",
                    "单击粘贴 / 双击应用右键",
                ],
                rc_idx,
            );

            let y10 = row(&mut y, "OSC 52 剪贴板:");
            let h_osc = mk_ctrl(hinst, dlg, font, "COMBOBOX", "", CBS_DROPDOWNLIST as u32 | WS_TABSTOP, s(128), s(y10), s(300), s(120), 223);
            let osc_idx = match initial.input_overrides.allow_osc52_write {
                None => 0,
                Some(true) => 1,
                Some(false) => 2,
            };
            add_combo_items(h_osc, &["继承全局设置", "允许远端写入", "禁止远端写入"], osc_idx);

            mk_ctrl(hinst, dlg, font, "STATIC", "提示: 本地转发格式如 127.0.0.1:8080->10.0.0.2:80 (多项逗号分隔)", 0, s(14), s(y + 4), s(416), s(18), 0);

            mk_ctrl(hinst, dlg, font, "BUTTON", "保存", BS_DEFPUSHBUTTON as u32 | WS_TABSTOP, s(264), s(y + 30), s(78), s(28), ID_OK);
            mk_ctrl(hinst, dlg, font, "BUTTON", "取消", BS_PUSHBUTTON as u32 | WS_TABSTOP, s(350), s(y + 30), s(78), s(28), ID_CANCEL);

            *ctrls_build.borrow_mut() = [
                h_proto, h_name, h_group, h_host, h_port, h_user, h_pwd, h_key, h_term, h_com,
                h_baud, h_enc, h_rc, h_osc, h_jump, h_tun, h_dbits, h_sbits, h_parity, h_flow,
            ];
        },
        move |_dlg, cmd| {
            let cs = *ctrls_cmd.borrow();
            match cmd {
                ID_BROWSE_KEY => {
                    if let Some(p) = rfd::FileDialog::new().pick_file() {
                        set_window_text(cs[7], &p.display().to_string());
                    }
                    None
                }
                ID_REFRESH_COM => {
                    let cur_idx = unsafe { SendMessageW(cs[9], CB_GETCURSEL, 0, 0) }.max(0) as usize;
                    let prev_name = com_labels_cmd.borrow().get(cur_idx).cloned().unwrap_or_default();
                    let fresh = collect_ports(&prev_name);
                    let sel = fresh
                        .iter()
                        .position(|p| p.eq_ignore_ascii_case(&prev_name))
                        .unwrap_or(0);
                    unsafe { SendMessageW(cs[9], CB_RESETCONTENT, 0, 0) };
                    let refs: Vec<&str> = fresh.iter().map(|s| s.as_str()).collect();
                    add_combo_items(cs[9], &refs, sel);
                    *com_labels_cmd.borrow_mut() = fresh;
                    None
                }
                ID_OK => {
                    let proto_sel = unsafe { SendMessageW(cs[0], CB_GETCURSEL, 0, 0) };
                    out_session.protocol = match proto_sel {
                        1 => Protocol::Sftp,
                        2 => Protocol::Telnet,
                        3 => Protocol::RLogin,
                        4 => Protocol::Serial,
                        5 => Protocol::LocalShell,
                        6 => Protocol::Rdp,
                        7 => Protocol::Web,
                        8 => Protocol::Vnc,
                        _ => Protocol::Ssh,
                    };
                    let name = get_window_text(cs[1]).trim().to_string();
                    if name.is_empty() {
                        return None;
                    }
                    out_session.name = name;
                    let grp = get_window_text(cs[2]).trim().to_string();
                    out_session.group = if grp.is_empty() { "Default".into() } else { grp };
                    out_session.host = get_window_text(cs[3]).trim().to_string();
                    let def_p = match out_session.protocol {
                        Protocol::Telnet => 23,
                        Protocol::RLogin => 513,
                        Protocol::Rdp => 3389,
                        Protocol::Vnc => 5900,
                        Protocol::Ssh | Protocol::Sftp => 22,
                        _ => 0,
                    };
                    out_session.port = get_window_text(cs[4]).trim().parse().unwrap_or(def_p);
                    out_session.username = get_window_text(cs[5]).trim().to_string();
                    let pwd = get_window_text(cs[6]);
                    out_session.encrypted_password = if pwd.is_empty() {
                        None
                    } else {
                        protect_secret(&pwd).ok()
                    };
                    let key_p = get_window_text(cs[7]).trim().to_string();
                    if key_p.is_empty() {
                        out_session.private_key_path = None;
                        out_session.auth_method = AuthMethod::Password;
                    } else {
                        out_session.private_key_path = Some(key_p);
                        out_session.auth_method = AuthMethod::PrivateKey;
                    }
                    let term_idx = unsafe { SendMessageW(cs[8], CB_GETCURSEL, 0, 0) }.max(0) as usize;
                    let raw_term = term_names_for_save
                        .get(term_idx)
                        .map(String::as_str)
                        .unwrap_or("");
                    out_session.term_type = if raw_term.trim().is_empty() {
                        String::new()
                    } else {
                        normalize_term_type(raw_term)
                    };
                    let com_idx = unsafe { SendMessageW(cs[9], CB_GETCURSEL, 0, 0) }.max(0) as usize;
                    if let Some(p) = com_labels_cmd.borrow().get(com_idx) {
                        out_session.serial.port_name = p.clone();
                    }
                    let baud_idx = unsafe { SendMessageW(cs[10], CB_GETCURSEL, 0, 0) }.max(0) as usize;
                    if let Some(&b) = bauds.get(baud_idx) {
                        out_session.serial.baud_rate = b.parse().unwrap_or(115200);
                    }
                    let enc_idx = unsafe { SendMessageW(cs[11], CB_GETCURSEL, 0, 0) };
                    out_session.encoding = if enc_idx == 1 { "GBK".into() } else { "UTF-8".into() };
                    let rc_idx = unsafe { SendMessageW(cs[12], CB_GETCURSEL, 0, 0) };
                    out_session.input_overrides.tui_right_click_mode = match rc_idx {
                        1 => Some(TuiRightClickMode::PasteMiddleMenu),
                        2 => Some(TuiRightClickMode::AppPassthrough),
                        3 => Some(TuiRightClickMode::SinglePasteDoubleApp),
                        _ => None,
                    };
                    let osc_idx = unsafe { SendMessageW(cs[13], CB_GETCURSEL, 0, 0) };
                    out_session.input_overrides.allow_osc52_write = match osc_idx {
                        1 => Some(true),
                        2 => Some(false),
                        _ => None,
                    };
                    let j_idx = unsafe { SendMessageW(cs[14], CB_GETCURSEL, 0, 0) }.max(0) as usize;
                    out_session.jump_session_id = jump_ids.get(j_idx).cloned().flatten();

                    let tun_raw = get_window_text(cs[15]);
                    match parse_tunnel_rules(&tun_raw) {
                        Ok(rules) => out_session.local_forwards = rules,
                        Err(_) => return None,
                    }

                    let db_i = unsafe { SendMessageW(cs[16], CB_GETCURSEL, 0, 0) };
                    out_session.serial.data_bits = match db_i { 1 => 7, 2 => 6, 3 => 5, _ => 8 };
                    let sb_i = unsafe { SendMessageW(cs[17], CB_GETCURSEL, 0, 0) };
                    out_session.serial.stop_bits = if sb_i == 1 { 2 } else { 1 };
                    let par_i = unsafe { SendMessageW(cs[18], CB_GETCURSEL, 0, 0) };
                    out_session.serial.parity = match par_i {
                        1 => SerialParity::Odd,
                        2 => SerialParity::Even,
                        _ => SerialParity::None,
                    };
                    let fl_i = unsafe { SendMessageW(cs[19], CB_GETCURSEL, 0, 0) };
                    out_session.serial.flow_control = match fl_i {
                        1 => SerialFlowControl::Software,
                        2 => SerialFlowControl::Hardware,
                        _ => SerialFlowControl::None,
                    };

                    *result_cmd.borrow_mut() = Some(out_session.clone());
                    Some(ID_OK)
                }
                ID_CANCEL => Some(ID_CANCEL),
                _ => None,
            }
        },
    );

    if cmd == ID_OK {
        result_slot.borrow_mut().take()
    } else {
        None
    }
}

/// SSH Known Hosts & Ed25519 Key Generator Manager dialog (Task 5.1).
/// Returns `(host, port)` records deleted by the user.
pub fn show_known_hosts_dialog(
    hinst: HINSTANCE,
    owner: HWND,
    initial: &[KnownHostRecord],
) -> Vec<(String, u16)> {
    const ID_DEL: u16 = 631;
    const ID_GEN_KEY: u16 = 632;
    const ID_CLOSE: u16 = 633;

    let records = std::rc::Rc::new(std::cell::RefCell::new(initial.to_vec()));
    let deleted = std::rc::Rc::new(std::cell::RefCell::new(Vec::<(String, u16)>::new()));
    let list_cell = std::rc::Rc::new(std::cell::Cell::new(ptr::null_mut::<std::ffi::c_void>()));
    let status_cell = std::rc::Rc::new(std::cell::Cell::new(ptr::null_mut::<std::ffi::c_void>()));

    let fill_list = |lb: HWND, vec: &[KnownHostRecord]| unsafe {
        SendMessageW(lb, LB_RESETCONTENT, 0, 0);
        for rec in vec {
            let line = format!("{}:{}  [{}]  {}", rec.host, rec.port, rec.key_type, rec.fingerprint);
            let w = to_wide(&line);
            SendMessageW(lb, LB_ADDSTRING, 0, w.as_ptr() as isize);
        }
        if !vec.is_empty() {
            SendMessageW(lb, LB_SETCURSEL, 0, 0);
        }
    };

    let rec_build = records.clone();
    let lb_build = list_cell.clone();
    let st_build = status_cell.clone();
    let rec_cmd = records.clone();
    let del_cmd = deleted.clone();
    let lb_cmd = list_cell.clone();
    let st_cmd = status_cell.clone();

    let _ = run_modal_window(
        hinst,
        owner,
        owner,
        "SSH 主机指纹 (known_hosts) 与密钥管理",
        560,
        360,
        |dlg, font, dpi| {
            let s = |v| scale_px(v, dpi);
            mk_ctrl(
                hinst,
                dlg,
                font,
                "STATIC",
                "已信任 SSH 主机指纹（设备重装后可删除旧记录再重新确认）：",
                0,
                s(14),
                s(10),
                s(516),
                s(18),
                0,
            );
            let lb = mk_ctrl(
                hinst,
                dlg,
                font,
                "LISTBOX",
                "",
                WS_BORDER | WS_VSCROLL | LBS_NOTIFY as u32 | LBS_NOINTEGRALHEIGHT as u32 | WS_TABSTOP,
                s(14),
                s(32),
                s(516),
                s(220),
                630,
            );
            lb_build.set(lb);
            fill_list(lb, &rec_build.borrow());

            let st = mk_ctrl(hinst, dlg, font, "STATIC", "", 0, s(14), s(258), s(516), s(18), 0);
            st_build.set(st);

            mk_ctrl(hinst, dlg, font, "BUTTON", "删除选中指纹", BS_PUSHBUTTON as u32 | WS_TABSTOP, s(14), s(284), s(106), s(28), ID_DEL);
            mk_ctrl(hinst, dlg, font, "BUTTON", "生成 Ed25519 密钥对...", BS_PUSHBUTTON as u32 | WS_TABSTOP, s(128), s(284), s(156), s(28), ID_GEN_KEY);
            mk_ctrl(hinst, dlg, font, "BUTTON", "关闭", BS_DEFPUSHBUTTON as u32 | WS_TABSTOP, s(446), s(284), s(84), s(28), ID_CLOSE);
        },
        move |_dlg, cmd| match cmd {
            ID_DEL => {
                let lb = lb_cmd.get();
                let sel = unsafe { SendMessageW(lb, LB_GETCURSEL, 0, 0) };
                if sel >= 0 {
                    let mut v = rec_cmd.borrow_mut();
                    let idx = sel as usize;
                    if idx < v.len() {
                        let rem = v.remove(idx);
                        del_cmd.borrow_mut().push((rem.host.clone(), rem.port));
                        fill_list(lb, &v);
                        set_window_text(st_cmd.get(), &format!("已移除 {}:{}", rem.host, rem.port));
                    }
                }
                None
            }
            ID_GEN_KEY => {
                if let Some(save_path) = rfd::FileDialog::new()
                    .set_file_name("id_ed25519_fosterm")
                    .save_file()
                {
                    let out = std::process::Command::new("ssh-keygen.exe")
                        .args(["-t", "ed25519", "-N", "", "-f"])
                        .arg(&save_path)
                        .output();
                    match out {
                        Ok(o) if o.status.success() => {
                            set_window_text(
                                st_cmd.get(),
                                &format!("已生成密钥对: {} (+ .pub)", save_path.display()),
                            );
                        }
                        Ok(o) => {
                            let err = String::from_utf8_lossy(&o.stderr);
                            set_window_text(st_cmd.get(), &format!("ssh-keygen 失败: {}", err.trim()));
                        }
                        Err(e) => {
                            set_window_text(st_cmd.get(), &format!("未找到系统 ssh-keygen.exe: {e}"));
                        }
                    }
                }
                None
            }
            ID_CLOSE => Some(ID_CLOSE),
            _ => None,
        },
    );

    let out = deleted.borrow().clone();
    out
}

/// Native Win32 Quick Command Editor Dialog (supports both Add and Edit).
pub fn show_quick_cmd_dialog(
    hinst: HINSTANCE,
    owner: HWND,
    default_group: &str,
    existing: Option<&QuickCommand>,
) -> Option<QuickCommand> {
    const ID_OK: u16 = 301;
    const ID_CANCEL: u16 = 302;

    let init_grp = existing
        .map(|c| c.group.clone())
        .unwrap_or_else(|| default_group.to_string());
    let init_lbl = existing.map(|c| c.label.clone()).unwrap_or_default();
    let init_cmd = existing.map(|c| c.command.clone()).unwrap_or_default();
    let init_enter = existing.map(|c| c.auto_enter).unwrap_or(true);
    let init_esc = existing.map(|c| c.parse_escapes).unwrap_or(false);
    let init_crt = existing.map(|c| c.securecrt_mode).unwrap_or(false);
    let existing_id = existing.map(|c| c.id.clone());
    let existing_order = existing.map(|c| c.sort_order).unwrap_or(0);
    let title = if existing.is_some() {
        "编辑快捷命令"
    } else {
        "添加快捷命令"
    };

    let ctrls = std::rc::Rc::new(std::cell::RefCell::new([ptr::null_mut::<std::ffi::c_void>(); 6]));
    let ctrls_build = ctrls.clone();
    let ctrls_cmd = ctrls.clone();
    let out_slot = std::rc::Rc::new(std::cell::RefCell::new(None::<QuickCommand>));
    let out_cmd = out_slot.clone();

    let cmd = run_modal_window(
        hinst,
        owner,
        owner,
        title,
        400,
        300,
        |dlg, font, dpi| {
            let s = |v| scale_px(v, dpi);
            mk_ctrl(hinst, dlg, font, "STATIC", "分组:", 0, s(14), s(16), s(60), s(20), 0);
            let h_grp = mk_ctrl(hinst, dlg, font, "EDIT", &init_grp, WS_BORDER | ES_AUTOHSCROLL as u32 | WS_TABSTOP, s(78), s(12), s(294), s(22), 310);

            mk_ctrl(hinst, dlg, font, "STATIC", "名称:", 0, s(14), s(46), s(60), s(20), 0);
            let h_lbl = mk_ctrl(hinst, dlg, font, "EDIT", &init_lbl, WS_BORDER | ES_AUTOHSCROLL as u32 | WS_TABSTOP, s(78), s(42), s(294), s(22), 311);

            mk_ctrl(hinst, dlg, font, "STATIC", "命令内容 (支持 @delay 秒数 或 SecureCRT \\r / \\p):", 0, s(14), s(74), s(358), s(20), 0);
            let h_cmd = mk_ctrl(
                hinst,
                dlg,
                font,
                "EDIT",
                &init_cmd,
                WS_BORDER | ES_MULTILINE as u32 | ES_WANTRETURN as u32 | WS_VSCROLL | WS_TABSTOP,
                s(14),
                s(96),
                s(358),
                s(88),
                312,
            );

            let h_enter = mk_ctrl(hinst, dlg, font, "BUTTON", "自动回车", BS_AUTOCHECKBOX as u32 | WS_TABSTOP, s(14), s(192), s(96), s(22), 313);
            let h_esc = mk_ctrl(hinst, dlg, font, "BUTTON", "解析转义", BS_AUTOCHECKBOX as u32 | WS_TABSTOP, s(116), s(192), s(96), s(22), 314);
            let h_crt = mk_ctrl(hinst, dlg, font, "BUTTON", "SecureCRT 模式", BS_AUTOCHECKBOX as u32 | WS_TABSTOP, s(218), s(192), s(140), s(22), 315);
            unsafe {
                SendMessageW(h_enter, BM_SETCHECK, if init_enter { BST_CHECKED } else { BST_UNCHECKED } as usize, 0);
                SendMessageW(h_esc, BM_SETCHECK, if init_esc { BST_CHECKED } else { BST_UNCHECKED } as usize, 0);
                SendMessageW(h_crt, BM_SETCHECK, if init_crt { BST_CHECKED } else { BST_UNCHECKED } as usize, 0);
            }

            mk_ctrl(hinst, dlg, font, "BUTTON", "保存", BS_DEFPUSHBUTTON as u32 | WS_TABSTOP, s(210), s(226), s(76), s(26), ID_OK);
            mk_ctrl(hinst, dlg, font, "BUTTON", "取消", BS_PUSHBUTTON as u32 | WS_TABSTOP, s(296), s(226), s(76), s(26), ID_CANCEL);

            *ctrls_build.borrow_mut() = [h_grp, h_lbl, h_cmd, h_enter, h_esc, h_crt];
        },
        move |_dlg, cmd| {
            let cs = *ctrls_cmd.borrow();
            match cmd {
                ID_OK => {
                    let grp = get_window_text(cs[0]).trim().to_string();
                    let lbl = get_window_text(cs[1]).trim().to_string();
                    let text = get_window_text(cs[2]);
                    if lbl.is_empty() || text.is_empty() {
                        return None;
                    }
                    let mut qc = QuickCommand::new(
                        if grp.is_empty() { "Default".into() } else { grp },
                        lbl,
                        text,
                    );
                    if let Some(id) = existing_id.as_ref() {
                        qc.id = id.clone();
                        qc.sort_order = existing_order;
                    }
                    qc.auto_enter = unsafe { SendMessageW(cs[3], BM_GETCHECK, 0, 0) == BST_CHECKED as isize };
                    qc.parse_escapes = unsafe { SendMessageW(cs[4], BM_GETCHECK, 0, 0) == BST_CHECKED as isize };
                    qc.securecrt_mode = unsafe { SendMessageW(cs[5], BM_GETCHECK, 0, 0) == BST_CHECKED as isize };
                    *out_cmd.borrow_mut() = Some(qc);
                    Some(ID_OK)
                }
                ID_CANCEL => Some(ID_CANCEL),
                _ => None,
            }
        },
    );

    if cmd == ID_OK {
        out_slot.borrow_mut().take()
    } else {
        None
    }
}

/// Quick Command Manager dialog (Task 3.3): Add / Edit / Delete / Move Up / Move Down.
/// Returns `Some((updated_commands_with_sort_order, deleted_ids))` when saved.
pub fn show_quick_cmd_manager_dialog(
    hinst: HINSTANCE,
    owner: HWND,
    current_group: &str,
    initial: &[QuickCommand],
) -> Option<(Vec<QuickCommand>, Vec<String>)> {
    const ID_ADD: u16 = 341;
    const ID_EDIT: u16 = 342;
    const ID_DEL: u16 = 343;
    const ID_UP: u16 = 344;
    const ID_DOWN: u16 = 345;
    const ID_OK: u16 = 346;
    const ID_CANCEL: u16 = 347;

    let items = std::rc::Rc::new(std::cell::RefCell::new(initial.to_vec()));
    let deleted = std::rc::Rc::new(std::cell::RefCell::new(Vec::<String>::new()));
    let list_cell = std::rc::Rc::new(std::cell::Cell::new(ptr::null_mut::<std::ffi::c_void>()));
    let default_grp = current_group.to_string();

    let populate_list = |lb: HWND, vec: &[QuickCommand], sel: Option<usize>| unsafe {
        SendMessageW(lb, LB_RESETCONTENT, 0, 0);
        for c in vec {
            let preview: String = c
                .command
                .replace(['\r', '\n'], " ")
                .chars()
                .take(40)
                .collect();
            let row = format!("[{}] {}  —  {}", c.group, c.label, preview);
            let w = to_wide(&row);
            SendMessageW(lb, LB_ADDSTRING, 0, w.as_ptr() as isize);
        }
        if let Some(i) = sel {
            if i < vec.len() {
                SendMessageW(lb, LB_SETCURSEL, i, 0);
            }
        } else if !vec.is_empty() {
            SendMessageW(lb, LB_SETCURSEL, 0, 0);
        }
    };

    let items_build = items.clone();
    let list_build = list_cell.clone();
    let items_cmd = items.clone();
    let del_cmd = deleted.clone();
    let list_cmd = list_cell.clone();

    let cmd = run_modal_window(
        hinst,
        owner,
        owner,
        "管理快捷命令（新建 / 编辑 / 删除 / 排序）",
        540,
        365,
        |dlg, font, dpi| {
            let s = |v| scale_px(v, dpi);
            mk_ctrl(
                hinst,
                dlg,
                font,
                "STATIC",
                "快捷命令列表（按分组与顺序显示在底部快捷栏）：",
                0,
                s(14),
                s(10),
                s(490),
                s(18),
                0,
            );
            let lb = mk_ctrl(
                hinst,
                dlg,
                font,
                "LISTBOX",
                "",
                WS_BORDER | WS_VSCROLL | LBS_NOTIFY as u32 | LBS_NOINTEGRALHEIGHT as u32 | WS_TABSTOP,
                s(14),
                s(32),
                s(402),
                s(248),
                340,
            );
            list_build.set(lb);
            populate_list(lb, &items_build.borrow(), Some(0));

            let bx = s(426);
            let bw = s(86);
            let bh = s(26);
            mk_ctrl(hinst, dlg, font, "BUTTON", "新增...", BS_PUSHBUTTON as u32 | WS_TABSTOP, bx, s(32), bw, bh, ID_ADD);
            mk_ctrl(hinst, dlg, font, "BUTTON", "编辑...", BS_PUSHBUTTON as u32 | WS_TABSTOP, bx, s(66), bw, bh, ID_EDIT);
            mk_ctrl(hinst, dlg, font, "BUTTON", "删除", BS_PUSHBUTTON as u32 | WS_TABSTOP, bx, s(100), bw, bh, ID_DEL);
            mk_ctrl(hinst, dlg, font, "BUTTON", "上移", BS_PUSHBUTTON as u32 | WS_TABSTOP, bx, s(146), bw, bh, ID_UP);
            mk_ctrl(hinst, dlg, font, "BUTTON", "下移", BS_PUSHBUTTON as u32 | WS_TABSTOP, bx, s(180), bw, bh, ID_DOWN);

            mk_ctrl(hinst, dlg, font, "BUTTON", "保存修改", BS_DEFPUSHBUTTON as u32 | WS_TABSTOP, s(336), s(292), s(84), s(28), ID_OK);
            mk_ctrl(hinst, dlg, font, "BUTTON", "取消", BS_PUSHBUTTON as u32 | WS_TABSTOP, s(428), s(292), s(84), s(28), ID_CANCEL);
        },
        move |dlg, cmd| {
            let lb = list_cmd.get();
            let cur_sel = unsafe { SendMessageW(lb, LB_GETCURSEL, 0, 0) };
            let sel_idx = if cur_sel >= 0 { Some(cur_sel as usize) } else { None };
            match cmd {
                ID_ADD => {
                    if let Some(qc) = show_quick_cmd_dialog(hinst, dlg, &default_grp, None) {
                        let mut v = items_cmd.borrow_mut();
                        v.push(qc);
                        let new_idx = v.len() - 1;
                        populate_list(lb, &v, Some(new_idx));
                    }
                    None
                }
                ID_EDIT => {
                    if let Some(idx) = sel_idx {
                        let existing = items_cmd.borrow().get(idx).cloned();
                        if let Some(orig) = existing {
                            if let Some(updated) = show_quick_cmd_dialog(hinst, dlg, &orig.group, Some(&orig)) {
                                let mut v = items_cmd.borrow_mut();
                                if idx < v.len() {
                                    v[idx] = updated;
                                    populate_list(lb, &v, Some(idx));
                                }
                            }
                        }
                    }
                    None
                }
                ID_DEL => {
                    if let Some(idx) = sel_idx {
                        let mut v = items_cmd.borrow_mut();
                        if idx < v.len() {
                            let removed = v.remove(idx);
                            del_cmd.borrow_mut().push(removed.id);
                            let next = if v.is_empty() { None } else { Some(idx.min(v.len() - 1)) };
                            populate_list(lb, &v, next);
                        }
                    }
                    None
                }
                ID_UP => {
                    if let Some(idx) = sel_idx {
                        let mut v = items_cmd.borrow_mut();
                        if idx > 0 && idx < v.len() {
                            v.swap(idx, idx - 1);
                            populate_list(lb, &v, Some(idx - 1));
                        }
                    }
                    None
                }
                ID_DOWN => {
                    if let Some(idx) = sel_idx {
                        let mut v = items_cmd.borrow_mut();
                        if idx + 1 < v.len() {
                            v.swap(idx, idx + 1);
                            populate_list(lb, &v, Some(idx + 1));
                        }
                    }
                    None
                }
                ID_OK => Some(ID_OK),
                ID_CANCEL => Some(ID_CANCEL),
                _ => None,
            }
        },
    );

    if cmd == ID_OK {
        let mut final_list = items.borrow().clone();
        for (i, c) in final_list.iter_mut().enumerate() {
            c.sort_order = i as i32;
        }
        Some((final_list, deleted.borrow().clone()))
    } else {
        None
    }
}


/// Action chosen when opening the SQLite database fails (Task 0.2).
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum StorageFailureAction {
    Retry,
    OpenDataDir,
    TemporaryMemoryMode,
    Exit,
}

/// Explicit startup storage failure dialog — never silently falls back to an empty in-memory DB!
pub fn show_storage_error_dialog(
    hinst: HINSTANCE,
    owner: HWND,
    db_path: &str,
    error_detail: &str,
) -> StorageFailureAction {
    const ID_RETRY: u16 = 501;
    const ID_OPEN_DIR: u16 = 502;
    const ID_TEMP: u16 = 503;
    const ID_EXIT: u16 = 504;

    let msg = format!(
        "无法打开或校验 FOSTerm 资料库，已阻止静默进入空库以防覆盖已有数据。\r\n\r\n\
         数据库路径：{db_path}\r\n\
         错误原因：{error_detail}\r\n\r\n\
         您可以重试、打开数据目录检查文件权限/损坏情况，或明确进入「临时模式」（本次修改不会保存）。"
    );

    let cmd = run_modal_window(
        hinst,
        owner,
        owner,
        "资料库打开失败",
        470,
        240,
        |dlg, font, dpi| {
            let s = |v| scale_px(v, dpi);
            mk_ctrl(
                hinst,
                dlg,
                font,
                "EDIT",
                &msg,
                WS_BORDER | ES_MULTILINE as u32 | ES_READONLY as u32 | WS_VSCROLL,
                s(14),
                s(12),
                s(426),
                s(136),
                0,
            );
            mk_ctrl(hinst, dlg, font, "BUTTON", "重试打开", BS_DEFPUSHBUTTON as u32 | WS_TABSTOP, s(14), s(160), s(86), s(28), ID_RETRY);
            mk_ctrl(hinst, dlg, font, "BUTTON", "打开数据目录", BS_PUSHBUTTON as u32 | WS_TABSTOP, s(108), s(160), s(100), s(28), ID_OPEN_DIR);
            mk_ctrl(hinst, dlg, font, "BUTTON", "临时模式运行", BS_PUSHBUTTON as u32 | WS_TABSTOP, s(216), s(160), s(104), s(28), ID_TEMP);
            mk_ctrl(hinst, dlg, font, "BUTTON", "退出", BS_PUSHBUTTON as u32 | WS_TABSTOP, s(360), s(160), s(80), s(28), ID_EXIT);
        },
        move |_dlg, cmd| match cmd {
            ID_RETRY | ID_OPEN_DIR | ID_TEMP | ID_EXIT => Some(cmd),
            _ => None,
        },
    );

    match cmd {
        ID_RETRY => StorageFailureAction::Retry,
        ID_OPEN_DIR => StorageFailureAction::OpenDataDir,
        ID_TEMP => StorageFailureAction::TemporaryMemoryMode,
        _ => StorageFailureAction::Exit,
    }
}

/// Interactive SSH host key verification dialog (TOFU & MITM key-change warning, Task 0.3).
pub fn show_host_key_dialog(
    hinst: HINSTANCE,
    owner: HWND,
    host: &str,
    port: u16,
    key_type: &str,
    fingerprint: &str,
    previous_fingerprint: Option<&str>,
) -> HostKeyDecision {
    const ID_TRUST_SAVE: u16 = 521;
    const ID_TRUST_ONCE: u16 = 522;
    const ID_REJECT: u16 = 523;

    let (title, body) = if let Some(prev) = previous_fingerprint {
        (
            "警告：SSH 主机密钥已发生变化！",
            format!(
                "【高风险安全告警】主机 {host}:{port} 的 SSH 主机指纹与上次信任记录不一致！\r\n\
                 这可能表示服务器重装了系统，或存在中间人攻击（MITM）。\r\n\r\n\
                 密钥算法：{key_type}\r\n\
                 原有指纹：{prev}\r\n\
                 当前指纹：{fingerprint}\r\n\r\n\
                 若无法确认服务器曾变更密钥，请立即点击「拒绝连接」。"
            ),
        )
    } else {
        (
            "首次连接：确认 SSH 主机指纹",
            format!(
                "正在首次连接到主机 {host}:{port}，本地尚未记录该主机指纹。\r\n\r\n\
                 密钥算法：{key_type}\r\n\
                 SHA-256 指纹：{fingerprint}\r\n\r\n\
                 确认指纹无误后，选择「信任并保存」以继续登录，或点击「拒绝」中止连接。"
            ),
        )
    };

    let cmd = run_modal_window(
        hinst,
        owner,
        owner,
        title,
        470,
        248,
        |dlg, font, dpi| {
            let s = |v| scale_px(v, dpi);
            mk_ctrl(
                hinst,
                dlg,
                font,
                "EDIT",
                &body,
                WS_BORDER | ES_MULTILINE as u32 | ES_READONLY as u32 | WS_VSCROLL,
                s(14),
                s(12),
                s(426),
                s(144),
                0,
            );
            let default_reject = previous_fingerprint.is_some();
            mk_ctrl(
                hinst,
                dlg,
                font,
                "BUTTON",
                if default_reject { "更新并信任" } else { "信任并保存" },
                if default_reject { BS_PUSHBUTTON as u32 } else { BS_DEFPUSHBUTTON as u32 } | WS_TABSTOP,
                s(108),
                s(168),
                s(104),
                s(28),
                ID_TRUST_SAVE,
            );
            mk_ctrl(hinst, dlg, font, "BUTTON", "仅本次信任", BS_PUSHBUTTON as u32 | WS_TABSTOP, s(220), s(168), s(100), s(28), ID_TRUST_ONCE);
            mk_ctrl(
                hinst,
                dlg,
                font,
                "BUTTON",
                "拒绝连接",
                if default_reject { BS_DEFPUSHBUTTON as u32 } else { BS_PUSHBUTTON as u32 } | WS_TABSTOP,
                s(328),
                s(168),
                s(112),
                s(28),
                ID_REJECT,
            );
        },
        move |_dlg, cmd| match cmd {
            ID_TRUST_SAVE | ID_TRUST_ONCE | ID_REJECT => Some(cmd),
            _ => None,
        },
    );

    match cmd {
        ID_TRUST_SAVE => HostKeyDecision::TrustAndSave,
        ID_TRUST_ONCE => HostKeyDecision::TrustOnce,
        _ => HostKeyDecision::Reject,
    }
}

/// Multi-question interactive SSH authentication dialog (password / passphrase / 2FA OTP, Task 0.3).
pub fn show_auth_prompt_dialog(
    hinst: HINSTANCE,
    owner: HWND,
    title: &str,
    instruction: &str,
    questions: &[AuthPromptQuestion],
) -> Option<Vec<String>> {
    const ID_OK: u16 = 541;
    const ID_CANCEL: u16 = 542;

    let count = questions.len().max(1);
    let has_instr = !instruction.trim().is_empty();
    let dlg_h = 115 + if has_instr { 40 } else { 0 } + (count as i32) * 52;

    let edits = std::rc::Rc::new(std::cell::RefCell::new(Vec::<HWND>::new()));
    let edits_build = edits.clone();
    let edits_cmd = edits.clone();
    let out_slot = std::rc::Rc::new(std::cell::RefCell::new(None::<Vec<String>>));
    let out_cmd = out_slot.clone();

    let cmd = run_modal_window(
        hinst,
        owner,
        owner,
        title,
        420,
        dlg_h.clamp(165, 420),
        |dlg, font, dpi| {
            let s = |v| scale_px(v, dpi);
            let mut y = 12;
            if has_instr {
                mk_ctrl(hinst, dlg, font, "STATIC", instruction, 0, s(14), s(y), s(376), s(34), 0);
                y += 40;
            }
            let mut list = Vec::new();
            for (i, q) in questions.iter().enumerate() {
                let lbl = if q.prompt.trim().is_empty() { "请输入:" } else { q.prompt.trim() };
                mk_ctrl(hinst, dlg, font, "STATIC", lbl, 0, s(14), s(y), s(376), s(18), 0);
                let mut style = WS_BORDER | ES_AUTOHSCROLL as u32 | WS_TABSTOP;
                if !q.echo {
                    style |= ES_PASSWORD as u32;
                }
                let h_ed = mk_ctrl(hinst, dlg, font, "EDIT", "", style, s(14), s(y + 20), s(376), s(24), 550 + i as u16);
                list.push(h_ed);
                y += 52;
            }
            if let Some(&first) = list.first() {
                unsafe { SetFocus(first) };
            }
            mk_ctrl(hinst, dlg, font, "BUTTON", "确定", BS_DEFPUSHBUTTON as u32 | WS_TABSTOP, s(222), s(y + 6), s(80), s(28), ID_OK);
            mk_ctrl(hinst, dlg, font, "BUTTON", "取消", BS_PUSHBUTTON as u32 | WS_TABSTOP, s(310), s(y + 6), s(80), s(28), ID_CANCEL);
            *edits_build.borrow_mut() = list;
        },
        move |_dlg, cmd| match cmd {
            ID_OK => {
                let answers: Vec<String> = edits_cmd.borrow().iter().map(|&h| get_window_text(h)).collect();
                *out_cmd.borrow_mut() = Some(answers);
                Some(ID_OK)
            }
            ID_CANCEL => Some(ID_CANCEL),
            _ => None,
        },
    );

    if cmd == ID_OK {
        out_slot.borrow_mut().take()
    } else {
        None
    }
}


/// Reusable single-line text prompt dialog (for SFTP MkDir, SFTP Rename, Session Rename, Save-As).
pub fn show_text_input_dialog(
    hinst: HINSTANCE,
    owner: HWND,
    anchor: HWND,
    title: &str,
    prompt: &str,
    initial_value: &str,
) -> Option<String> {
    const ID_OK: u16 = 561;
    const ID_CANCEL: u16 = 562;

    let edit_cell = std::rc::Rc::new(std::cell::Cell::new(ptr::null_mut::<std::ffi::c_void>()));
    let edit_build = edit_cell.clone();
    let edit_cmd = edit_cell.clone();
    let out_slot = std::rc::Rc::new(std::cell::RefCell::new(None::<String>));
    let out_cmd = out_slot.clone();

    let cmd = run_modal_window(
        hinst,
        owner,
        anchor,
        title,
        360,
        152,
        |dlg, font, dpi| {
            let s = |v| scale_px(v, dpi);
            mk_ctrl(hinst, dlg, font, "STATIC", prompt, 0, s(14), s(14), s(316), s(20), 0);
            let h_ed = mk_ctrl(
                hinst,
                dlg,
                font,
                "EDIT",
                initial_value,
                WS_BORDER | ES_AUTOHSCROLL as u32 | WS_TABSTOP,
                s(14),
                s(38),
                s(316),
                s(24),
                565,
            );
            edit_build.set(h_ed);
            unsafe { SetFocus(h_ed) };
            mk_ctrl(hinst, dlg, font, "BUTTON", "确定", BS_DEFPUSHBUTTON as u32 | WS_TABSTOP, s(166), s(74), s(78), s(26), ID_OK);
            mk_ctrl(hinst, dlg, font, "BUTTON", "取消", BS_PUSHBUTTON as u32 | WS_TABSTOP, s(252), s(74), s(78), s(26), ID_CANCEL);
        },
        move |_dlg, cmd| match cmd {
            ID_OK => {
                let txt = get_window_text(edit_cmd.get()).trim().to_string();
                if txt.is_empty() {
                    return None;
                }
                *out_cmd.borrow_mut() = Some(txt);
                Some(ID_OK)
            }
            ID_CANCEL => Some(ID_CANCEL),
            _ => None,
        },
    );

    if cmd == ID_OK {
        out_slot.borrow_mut().take()
    } else {
        None
    }
}


/// Legacy `server.db` import preview & duplicate-policy selection dialog (Task 1.1).
pub fn show_import_preview_dialog(
    hinst: HINSTANCE,
    owner: HWND,
    preview: &LegacyImportPreview,
) -> Option<DuplicatePolicy> {
    show_import_preview_dialog_titled(hinst, owner, "预览并导入旧版 FOSTerm 资料库", preview)
}

/// Unified session import preview & duplicate-policy dialog (Legacy DB / WindTerm / SecureCRT / XShell).
pub fn show_import_preview_dialog_titled(
    hinst: HINSTANCE,
    owner: HWND,
    title: &str,
    preview: &LegacyImportPreview,
) -> Option<DuplicatePolicy> {
    const ID_OK: u16 = 581;
    const ID_CANCEL: u16 = 582;

    let parsed_total = if preview.parsed_count > 0 {
        preview.parsed_count
    } else {
        preview.sessions.len() + preview.unsupported_items.len()
    };
    let mut summary = format!(
        "来源路径：{}\r\n\
         解析成功会话：{} 个\r\n\
         可写入会话：{} 个\r\n\
         可导入快捷命令：{} 个\r\n\
         暂不支持连接：{} 个\r\n\
         已跳过条目：{} 个\r\n\
         需重新填写凭据：{} 个\r\n\r\n",
        preview.source_label,
        parsed_total,
        preview.sessions.len(),
        preview.quick_commands.len(),
        preview.unsupported_items.len(),
        preview.skipped_items.len(),
        preview.credentials_needing_reentry.len(),
    );
    if let Some(prefs) = &preview.preferences {
        if !prefs.is_empty() {
            summary.push_str("【检测到旧版偏好配置（导入后自动应用）】\r\n");
            if let Some(ref term) = prefs.default_term_type {
                summary.push_str(&format!("  • 默认终端类型: {term}\r\n"));
            }
            if let Some(ref f) = prefs.font_family {
                summary.push_str(&format!("  • 终端字体: {f}\r\n"));
            }
            if let Some(w) = prefs.quick_cmd_button_width {
                summary.push_str(&format!("  • 快捷命令按钮宽度: {w}px\r\n"));
            }
            summary.push_str("\r\n");
        }
    }
    for warning in &preview.warnings {
        summary.push_str(&format!("• [警告] {warning}\r\n"));
    }
    if !preview.unsupported_items.is_empty() {
        summary.push_str("【暂不支持连接的项目（已保留解析结果，当前不写入）】\r\n");
        for item in preview.unsupported_items.iter().take(12) {
            summary.push_str(&format!("  • {} ({}) - {}\r\n", item.name, item.host, item.protocol_label));
        }
        if preview.unsupported_items.len() > 12 {
            summary.push_str(&format!("  ... 及另外 {} 项\r\n", preview.unsupported_items.len() - 12));
        }
        summary.push_str("\r\n");
    }
    if !preview.skipped_items.is_empty() {
        summary.push_str("【已跳过条目与原因】\r\n");
        for item in preview.skipped_items.iter().take(12) {
            let host_part = if item.host.is_empty() {
                String::new()
            } else {
                format!(" ({})", item.host)
            };
            summary.push_str(&format!("  • {}{} - {}\r\n", item.name, host_part, item.protocol_label));
        }
        if preview.skipped_items.len() > 12 {
            summary.push_str(&format!("  ... 及另外 {} 项\r\n", preview.skipped_items.len() - 12));
        }
        summary.push_str("\r\n");
    }
    if !preview.credentials_needing_reentry.is_empty() {
        summary.push_str("【说明】旧版加密密码不跨版迁移，上述会话首次连接时将弹出原生密码/交互框重新输入。\r\n");
    }

    let combo_cell = std::rc::Rc::new(std::cell::Cell::new(ptr::null_mut::<std::ffi::c_void>()));
    let combo_build = combo_cell.clone();
    let combo_cmd = combo_cell.clone();
    let out_slot = std::rc::Rc::new(std::cell::Cell::new(DuplicatePolicy::Skip));
    let out_cmd = out_slot.clone();

    let cmd = run_modal_window(
        hinst,
        owner,
        owner,
        title,
        500,
        360,
        |dlg, font, dpi| {
            let s = |v| scale_px(v, dpi);
            mk_ctrl(
                hinst,
                dlg,
                font,
                "EDIT",
                &summary,
                WS_BORDER | ES_MULTILINE as u32 | ES_READONLY as u32 | WS_VSCROLL,
                s(14),
                s(12),
                s(456),
                s(220),
                0,
            );
            mk_ctrl(hinst, dlg, font, "STATIC", "遇到同名会话时:", 0, s(14), s(244), s(112), s(20), 0);
            let h_cb = mk_ctrl(hinst, dlg, font, "COMBOBOX", "", CBS_DROPDOWNLIST as u32 | WS_TABSTOP, s(130), s(240), s(340), s(90), 585);
            add_combo_items(
                h_cb,
                &["跳过同名（重复导入不产生副本，推荐）", "自动重命名保留（如 name (2)）"],
                0,
            );
            combo_build.set(h_cb);
            mk_ctrl(hinst, dlg, font, "BUTTON", "确认导入", BS_DEFPUSHBUTTON as u32 | WS_TABSTOP, s(296), s(282), s(84), s(28), ID_OK);
            mk_ctrl(hinst, dlg, font, "BUTTON", "取消", BS_PUSHBUTTON as u32 | WS_TABSTOP, s(388), s(282), s(82), s(28), ID_CANCEL);
        },
        move |_dlg, cmd| match cmd {
            ID_OK => {
                let idx = unsafe { SendMessageW(combo_cmd.get(), CB_GETCURSEL, 0, 0) };
                out_cmd.set(if idx == 1 {
                    DuplicatePolicy::Rename
                } else {
                    DuplicatePolicy::Skip
                });
                Some(ID_OK)
            }
            ID_CANCEL => Some(ID_CANCEL),
            _ => None,
        },
    );

    if cmd == ID_OK {
        Some(out_slot.get())
    } else {
        None
    }
}

/// Source selection dialog for WindTerm import (single file, profile/install directory, or auto-detect).
pub fn show_windterm_source_dialog(
    hinst: HINSTANCE,
    owner: HWND,
    default_detected: Option<&std::path::Path>,
) -> Option<std::path::PathBuf> {
    const ID_OK: u16 = 591;
    const ID_CANCEL: u16 = 592;
    const ID_BROWSE_FILE: u16 = 593;
    const ID_BROWSE_DIR: u16 = 594;
    const ID_AUTO: u16 = 595;

    let edit_cell = std::rc::Rc::new(std::cell::Cell::new(ptr::null_mut::<std::ffi::c_void>()));
    let edit_build = edit_cell.clone();
    let edit_cmd = edit_cell.clone();
    let out_slot = std::rc::Rc::new(std::cell::RefCell::new(None::<std::path::PathBuf>));
    let out_cmd = out_slot.clone();
    let initial = default_detected
        .map(|p| p.display().to_string())
        .unwrap_or_default();
    let auto_path = default_detected.map(|p| p.to_path_buf());

    let cmd = run_modal_window(
        hinst,
        owner,
        owner,
        "导入 WindTerm 会话（文件或目录）",
        500,
        215,
        |dlg, font, dpi| {
            let s = |v| scale_px(v, dpi);
            mk_ctrl(
                hinst,
                dlg,
                font,
                "STATIC",
                "支持导入 WindTerm 的 user.sessions / *.sessions / *.json 单文件，或配置/安装目录。\r\n将保留分组、编码、备注、串口参数及跨文件 SSH 跳板机；不导入加密密码。",
                0,
                s(14),
                s(12),
                s(456),
                s(38),
                0,
            );
            let h_ed = mk_ctrl(
                hinst,
                dlg,
                font,
                "EDIT",
                &initial,
                WS_BORDER | ES_AUTOHSCROLL as u32 | WS_TABSTOP,
                s(14),
                s(58),
                s(456),
                s(24),
                596,
            );
            edit_build.set(h_ed);
            mk_ctrl(hinst, dlg, font, "BUTTON", "选择会话文件...", BS_PUSHBUTTON as u32 | WS_TABSTOP, s(14), s(92), s(112), s(26), ID_BROWSE_FILE);
            mk_ctrl(hinst, dlg, font, "BUTTON", "选择目录...", BS_PUSHBUTTON as u32 | WS_TABSTOP, s(134), s(92), s(96), s(26), ID_BROWSE_DIR);
            mk_ctrl(hinst, dlg, font, "BUTTON", "自动探测默认路径", BS_PUSHBUTTON as u32 | WS_TABSTOP, s(238), s(92), s(124), s(26), ID_AUTO);
            mk_ctrl(hinst, dlg, font, "BUTTON", "下一步（预览）", BS_DEFPUSHBUTTON as u32 | WS_TABSTOP, s(276), s(138), s(106), s(28), ID_OK);
            mk_ctrl(hinst, dlg, font, "BUTTON", "取消", BS_PUSHBUTTON as u32 | WS_TABSTOP, s(390), s(138), s(80), s(28), ID_CANCEL);
            unsafe { SetFocus(h_ed) };
        },
        move |dlg, cmd| match cmd {
            ID_BROWSE_FILE => {
                if let Some(p) = rfd::FileDialog::new()
                    .add_filter("WindTerm Sessions", &["sessions", "json"])
                    .pick_file()
                {
                    set_window_text(edit_cmd.get(), &p.display().to_string());
                }
                None
            }
            ID_BROWSE_DIR => {
                if let Some(p) = rfd::FileDialog::new().pick_folder() {
                    set_window_text(edit_cmd.get(), &p.display().to_string());
                }
                None
            }
            ID_AUTO => {
                if let Some(ref p) = auto_path {
                    set_window_text(edit_cmd.get(), &p.display().to_string());
                } else {
                    let msg = to_wide("未自动探测到 WindTerm 会话文件，请手动选择 user.sessions 或安装目录。");
                    let ttl = to_wide("自动探测 WindTerm");
                    unsafe {
                        windows_sys::Win32::UI::WindowsAndMessaging::MessageBoxW(
                            dlg,
                            msg.as_ptr(),
                            ttl.as_ptr(),
                            windows_sys::Win32::UI::WindowsAndMessaging::MB_OK
                                | windows_sys::Win32::UI::WindowsAndMessaging::MB_ICONINFORMATION,
                        );
                    }
                }
                None
            }
            ID_OK => {
                let raw = get_window_text(edit_cmd.get()).trim().to_string();
                if raw.is_empty() {
                    return None;
                }
                *out_cmd.borrow_mut() = Some(std::path::PathBuf::from(raw));
                Some(ID_OK)
            }
            ID_CANCEL => Some(ID_CANCEL),
            _ => None,
        },
    );

    if cmd == ID_OK {
        out_slot.borrow_mut().take()
    } else {
        None
    }
}

/// Actions returned from the independent Session Manager dialog (M10.1).
#[derive(Debug, Clone, PartialEq, Eq)]
pub enum SessionManagerAction {
    Connect(String),
    Edit(String),
    Duplicate(String),
    BatchMoveGroup { ids: Vec<String>, group: String },
    BatchDelete(Vec<String>),
    Reorder(Vec<String>),
}

/// Independent Session Manager dialog supporting search, multi-select batch move/delete,
/// priority reorder (Up/Down), connect, edit, and duplicate (M10.1).
pub fn show_session_manager_dialog(
    hinst: HINSTANCE,
    owner: HWND,
    sessions: &[SessionConfig],
) -> Option<SessionManagerAction> {
    const ID_FILTER: u16 = 620;
    const ID_LIST: u16 = 621;
    const ID_CONNECT: u16 = 622;
    const ID_EDIT: u16 = 623;
    const ID_DUP: u16 = 624;
    const ID_MOVE_UP: u16 = 625;
    const ID_MOVE_DOWN: u16 = 626;
    const ID_BATCH_GROUP: u16 = 627;
    const ID_BATCH_DEL: u16 = 628;
    const ID_CLOSE: u16 = 629;

    let all_sessions = std::rc::Rc::new(std::cell::RefCell::new(sessions.to_vec()));
    let visible_ids = std::rc::Rc::new(std::cell::RefCell::new(Vec::<String>::new()));
    let filter_hwnd = std::rc::Rc::new(std::cell::Cell::new(ptr::null_mut::<std::ffi::c_void>()));
    let list_hwnd = std::rc::Rc::new(std::cell::Cell::new(ptr::null_mut::<std::ffi::c_void>()));
    let action_slot = std::rc::Rc::new(std::cell::RefCell::new(None::<SessionManagerAction>));

    let populate = {
        let all = all_sessions.clone();
        let vis = visible_ids.clone();
        let fh = filter_hwnd.clone();
        let lh = list_hwnd.clone();
        std::rc::Rc::new(move || {
            let lb = lh.get();
            if lb.is_null() {
                return;
            }
            let kw = if fh.get().is_null() {
                String::new()
            } else {
                get_window_text(fh.get()).trim().to_ascii_lowercase()
            };
            unsafe { SendMessageW(lb, LB_RESETCONTENT, 0, 0) };
            let mut ids = Vec::new();
            for s in all.borrow().iter() {
                let target = if s.protocol == Protocol::Serial {
                    format!("{}@{}bps", s.serial.port_name, s.serial.baud_rate)
                } else if s.port > 0 {
                    format!("{}:{}", s.host, s.port)
                } else {
                    s.host.clone()
                };
                let row_text = format!(
                    "[{}] {}  |  {}  |  {}  |  TERM:{}",
                    s.protocol.label(),
                    s.name,
                    s.group,
                    target,
                    if s.inherits_global_term_type() {
                        "继承"
                    } else {
                        s.term_type.as_str()
                    }
                );
                if !kw.is_empty() && !row_text.to_ascii_lowercase().contains(&kw) {
                    continue;
                }
                let w = to_wide(&row_text);
                unsafe { SendMessageW(lb, LB_ADDSTRING, 0, w.as_ptr() as isize) };
                ids.push(s.id.clone());
            }
            *vis.borrow_mut() = ids;
        })
    };

    let pop_build = populate.clone();
    let pop_cmd = populate.clone();
    let fh_build = filter_hwnd.clone();
    let lh_build = list_hwnd.clone();
    let lh_cmd = list_hwnd.clone();
    let vis_cmd = visible_ids.clone();
    let all_cmd = all_sessions.clone();
    let act_cmd = action_slot.clone();

    let selected_ids_fn = move |lb: HWND, vis: &[String]| -> Vec<String> {
        let count = unsafe { SendMessageW(lb, LB_GETSELCOUNT, 0, 0) };
        if count <= 0 {
            return Vec::new();
        }
        let mut indices = vec![0i32; count as usize];
        let got = unsafe {
            SendMessageW(
                lb,
                LB_GETSELITEMS,
                count as usize,
                indices.as_mut_ptr() as isize,
            )
        };
        let mut out = Vec::new();
        for &idx in indices.iter().take(got.max(0) as usize) {
            if let Some(id) = vis.get(idx as usize) {
                out.push(id.clone());
            }
        }
        out
    };

    run_modal_window(
        hinst,
        owner,
        owner,
        "会话管理器 / Session Manager",
        640,
        440,
        |dlg, font, dpi| {
            let s = |v| scale_px(v, dpi);
            mk_ctrl(hinst, dlg, font, "STATIC", "搜索会话（名称/分组/主机/协议）:", 0, s(14), s(14), s(220), s(20), 0);
            let h_f = mk_ctrl(
                hinst,
                dlg,
                font,
                "EDIT",
                "",
                WS_BORDER | ES_AUTOHSCROLL as u32 | WS_TABSTOP,
                s(236),
                s(10),
                s(376),
                s(24),
                ID_FILTER,
            );
            fh_build.set(h_f);
            let h_lb = mk_ctrl(
                hinst,
                dlg,
                font,
                "LISTBOX",
                "",
                WS_BORDER | WS_VSCROLL | LBS_EXTENDEDSEL as u32 | LBS_NOTIFY as u32 | WS_TABSTOP,
                s(14),
                s(42),
                s(598),
                s(298),
                ID_LIST,
            );
            lh_build.set(h_lb);
            pop_build();

            let by = 352;
            mk_ctrl(hinst, dlg, font, "BUTTON", "连接", BS_DEFPUSHBUTTON as u32 | WS_TABSTOP, s(14), s(by), s(64), s(28), ID_CONNECT);
            mk_ctrl(hinst, dlg, font, "BUTTON", "编辑", BS_PUSHBUTTON as u32 | WS_TABSTOP, s(84), s(by), s(60), s(28), ID_EDIT);
            mk_ctrl(hinst, dlg, font, "BUTTON", "复制", BS_PUSHBUTTON as u32 | WS_TABSTOP, s(150), s(by), s(60), s(28), ID_DUP);
            mk_ctrl(hinst, dlg, font, "BUTTON", "上移", BS_PUSHBUTTON as u32 | WS_TABSTOP, s(218), s(by), s(56), s(28), ID_MOVE_UP);
            mk_ctrl(hinst, dlg, font, "BUTTON", "下移", BS_PUSHBUTTON as u32 | WS_TABSTOP, s(280), s(by), s(56), s(28), ID_MOVE_DOWN);
            mk_ctrl(hinst, dlg, font, "BUTTON", "批量改组...", BS_PUSHBUTTON as u32 | WS_TABSTOP, s(344), s(by), s(94), s(28), ID_BATCH_GROUP);
            mk_ctrl(hinst, dlg, font, "BUTTON", "批量删除", BS_PUSHBUTTON as u32 | WS_TABSTOP, s(444), s(by), s(80), s(28), ID_BATCH_DEL);
            mk_ctrl(hinst, dlg, font, "BUTTON", "关闭", BS_PUSHBUTTON as u32 | WS_TABSTOP, s(532), s(by), s(80), s(28), ID_CLOSE);
            unsafe { SetFocus(h_f) };
        },
        move |dlg, cmd| {
            if cmd == ID_FILTER {
                pop_cmd();
                return None;
            }
            let lb = lh_cmd.get();
            let vis = vis_cmd.borrow().clone();
            let sel = selected_ids_fn(lb, &vis);
            match cmd {
                ID_CONNECT => {
                    let first = sel.into_iter().next()?;
                    *act_cmd.borrow_mut() = Some(SessionManagerAction::Connect(first));
                    Some(ID_CONNECT)
                }
                ID_EDIT => {
                    let first = sel.into_iter().next()?;
                    *act_cmd.borrow_mut() = Some(SessionManagerAction::Edit(first));
                    Some(ID_EDIT)
                }
                ID_DUP => {
                    let first = sel.into_iter().next()?;
                    *act_cmd.borrow_mut() = Some(SessionManagerAction::Duplicate(first));
                    Some(ID_DUP)
                }
                ID_MOVE_UP | ID_MOVE_DOWN => {
                    let first = sel.into_iter().next()?;
                    let mut list = all_cmd.borrow_mut();
                    let pos = list.iter().position(|s| s.id == first)?;
                    let target = if cmd == ID_MOVE_UP {
                        pos.checked_sub(1)?
                    } else if pos + 1 < list.len() {
                        pos + 1
                    } else {
                        return None;
                    };
                    list.swap(pos, target);
                    let ordered: Vec<String> = list.iter().map(|s| s.id.clone()).collect();
                    *act_cmd.borrow_mut() = Some(SessionManagerAction::Reorder(ordered));
                    Some(cmd)
                }
                ID_BATCH_GROUP => {
                    if sel.is_empty() {
                        return None;
                    }
                    let grp = show_text_input_dialog(
                        hinst,
                        dlg,
                        dlg,
                        "批量移动到分组",
                        "请输入目标分组路径（支持多级如 Prod/Core）:",
                        "Default",
                    )?;
                    *act_cmd.borrow_mut() = Some(SessionManagerAction::BatchMoveGroup {
                        ids: sel,
                        group: grp,
                    });
                    Some(ID_BATCH_GROUP)
                }
                ID_BATCH_DEL => {
                    if sel.is_empty() {
                        return None;
                    }
                    *act_cmd.borrow_mut() = Some(SessionManagerAction::BatchDelete(sel));
                    Some(ID_BATCH_DEL)
                }
                ID_CLOSE => Some(ID_CLOSE),
                _ => None,
            }
        },
    );

    let out = action_slot.borrow_mut().take();
    out
}
pub fn show_securecrt_source_dialog(
    hinst: HINSTANCE,
    owner: HWND,
    default_detected: Option<&std::path::Path>,
) -> Option<std::path::PathBuf> {
    const ID_OK: u16 = 601;
    const ID_CANCEL: u16 = 602;
    const ID_BROWSE_DIR: u16 = 603;
    const ID_BROWSE_XML: u16 = 604;
    const ID_AUTO: u16 = 605;

    let edit_cell = std::rc::Rc::new(std::cell::Cell::new(ptr::null_mut::<std::ffi::c_void>()));
    let edit_build = edit_cell.clone();
    let edit_cmd = edit_cell.clone();
    let out_slot = std::rc::Rc::new(std::cell::RefCell::new(None::<std::path::PathBuf>));
    let out_cmd = out_slot.clone();
    let initial = default_detected
        .map(|p| p.display().to_string())
        .unwrap_or_default();
    let auto_path = default_detected.map(|p| p.to_path_buf());

    let cmd = run_modal_window(
        hinst,
        owner,
        owner,
        "导入 SecureCRT 会话（目录或 XML）",
        500,
        215,
        |dlg, font, dpi| {
            let s = |v| scale_px(v, dpi);
            mk_ctrl(
                hinst,
                dlg,
                font,
                "STATIC",
                "支持导入 SecureCRT 的 Sessions 目录（*.ini）或导出的 XML 备份文件。\r\n将保留 SSH/Telnet/RLogin/RDP/Serial、多级分组、编码、终端类型与备注；不导入加密密码。",
                0,
                s(14),
                s(12),
                s(456),
                s(38),
                0,
            );
            let h_ed = mk_ctrl(
                hinst,
                dlg,
                font,
                "EDIT",
                &initial,
                WS_BORDER | ES_AUTOHSCROLL as u32 | WS_TABSTOP,
                s(14),
                s(58),
                s(456),
                s(24),
                606,
            );
            edit_build.set(h_ed);
            mk_ctrl(hinst, dlg, font, "BUTTON", "选择会话目录...", BS_PUSHBUTTON as u32 | WS_TABSTOP, s(14), s(92), s(112), s(26), ID_BROWSE_DIR);
            mk_ctrl(hinst, dlg, font, "BUTTON", "选择 XML 文件...", BS_PUSHBUTTON as u32 | WS_TABSTOP, s(134), s(92), s(114), s(26), ID_BROWSE_XML);
            mk_ctrl(hinst, dlg, font, "BUTTON", "自动探测默认路径", BS_PUSHBUTTON as u32 | WS_TABSTOP, s(256), s(92), s(124), s(26), ID_AUTO);
            mk_ctrl(hinst, dlg, font, "BUTTON", "下一步（预览）", BS_DEFPUSHBUTTON as u32 | WS_TABSTOP, s(276), s(138), s(106), s(28), ID_OK);
            mk_ctrl(hinst, dlg, font, "BUTTON", "取消", BS_PUSHBUTTON as u32 | WS_TABSTOP, s(390), s(138), s(80), s(28), ID_CANCEL);
            unsafe { SetFocus(h_ed) };
        },
        move |dlg, cmd| match cmd {
            ID_BROWSE_DIR => {
                if let Some(p) = rfd::FileDialog::new().pick_folder() {
                    set_window_text(edit_cmd.get(), &p.display().to_string());
                }
                None
            }
            ID_BROWSE_XML => {
                if let Some(p) = rfd::FileDialog::new()
                    .add_filter("SecureCRT XML", &["xml"])
                    .pick_file()
                {
                    set_window_text(edit_cmd.get(), &p.display().to_string());
                }
                None
            }
            ID_AUTO => {
                if let Some(ref p) = auto_path {
                    set_window_text(edit_cmd.get(), &p.display().to_string());
                } else {
                    let msg = to_wide("未自动探测到 SecureCRT 默认 Sessions 目录，请手动选择目录或 XML 文件。");
                    let ttl = to_wide("自动探测 SecureCRT");
                    unsafe {
                        windows_sys::Win32::UI::WindowsAndMessaging::MessageBoxW(
                            dlg,
                            msg.as_ptr(),
                            ttl.as_ptr(),
                            windows_sys::Win32::UI::WindowsAndMessaging::MB_OK
                                | windows_sys::Win32::UI::WindowsAndMessaging::MB_ICONINFORMATION,
                        );
                    }
                }
                None
            }
            ID_OK => {
                let raw = get_window_text(edit_cmd.get()).trim().to_string();
                if raw.is_empty() {
                    return None;
                }
                *out_cmd.borrow_mut() = Some(std::path::PathBuf::from(raw));
                Some(ID_OK)
            }
            ID_CANCEL => Some(ID_CANCEL),
            _ => None,
        },
    );

    if cmd == ID_OK {
        out_slot.borrow_mut().take()
    } else {
        None
    }
}

/// Source selection dialog for XShell Sessions directory import (with auto-detect).
pub fn show_xshell_source_dialog(
    hinst: HINSTANCE,
    owner: HWND,
    default_detected: Option<&std::path::Path>,
) -> Option<std::path::PathBuf> {
    const ID_OK: u16 = 611;
    const ID_CANCEL: u16 = 612;
    const ID_BROWSE_DIR: u16 = 613;
    const ID_AUTO: u16 = 614;

    let edit_cell = std::rc::Rc::new(std::cell::Cell::new(ptr::null_mut::<std::ffi::c_void>()));
    let edit_build = edit_cell.clone();
    let edit_cmd = edit_cell.clone();
    let out_slot = std::rc::Rc::new(std::cell::RefCell::new(None::<std::path::PathBuf>));
    let out_cmd = out_slot.clone();
    let initial = default_detected
        .map(|p| p.display().to_string())
        .unwrap_or_default();
    let auto_path = default_detected.map(|p| p.to_path_buf());

    let cmd = run_modal_window(
        hinst,
        owner,
        owner,
        "导入 XShell 会话目录",
        500,
        215,
        |dlg, font, dpi| {
            let s = |v| scale_px(v, dpi);
            mk_ctrl(
                hinst,
                dlg,
                font,
                "STATIC",
                "支持递归导入 XShell 的 Sessions 目录（*.xsh），保留 SSH/SFTP/Telnet/RLogin 及嵌套分组；不导入加密密码。",
                0,
                s(14),
                s(12),
                s(456),
                s(38),
                0,
            );
            let h_ed = mk_ctrl(
                hinst,
                dlg,
                font,
                "EDIT",
                &initial,
                WS_BORDER | ES_AUTOHSCROLL as u32 | WS_TABSTOP,
                s(14),
                s(58),
                s(456),
                s(24),
                615,
            );
            edit_build.set(h_ed);
            mk_ctrl(hinst, dlg, font, "BUTTON", "选择 Sessions 目录...", BS_PUSHBUTTON as u32 | WS_TABSTOP, s(14), s(92), s(134), s(26), ID_BROWSE_DIR);
            mk_ctrl(hinst, dlg, font, "BUTTON", "自动探测默认路径", BS_PUSHBUTTON as u32 | WS_TABSTOP, s(156), s(92), s(124), s(26), ID_AUTO);
            mk_ctrl(hinst, dlg, font, "BUTTON", "下一步（预览）", BS_DEFPUSHBUTTON as u32 | WS_TABSTOP, s(276), s(138), s(106), s(28), ID_OK);
            mk_ctrl(hinst, dlg, font, "BUTTON", "取消", BS_PUSHBUTTON as u32 | WS_TABSTOP, s(390), s(138), s(80), s(28), ID_CANCEL);
            unsafe { SetFocus(h_ed) };
        },
        move |dlg, cmd| match cmd {
            ID_BROWSE_DIR => {
                if let Some(p) = rfd::FileDialog::new().pick_folder() {
                    set_window_text(edit_cmd.get(), &p.display().to_string());
                }
                None
            }
            ID_AUTO => {
                if let Some(ref p) = auto_path {
                    set_window_text(edit_cmd.get(), &p.display().to_string());
                } else {
                    let msg = to_wide("未自动探测到 XShell 默认 Sessions 目录，请手动选择目录。");
                    let ttl = to_wide("自动探测 XShell");
                    unsafe {
                        windows_sys::Win32::UI::WindowsAndMessaging::MessageBoxW(
                            dlg,
                            msg.as_ptr(),
                            ttl.as_ptr(),
                            windows_sys::Win32::UI::WindowsAndMessaging::MB_OK
                                | windows_sys::Win32::UI::WindowsAndMessaging::MB_ICONINFORMATION,
                        );
                    }
                }
                None
            }
            ID_OK => {
                let raw = get_window_text(edit_cmd.get()).trim().to_string();
                if raw.is_empty() {
                    return None;
                }
                *out_cmd.borrow_mut() = Some(std::path::PathBuf::from(raw));
                Some(ID_OK)
            }
            ID_CANCEL => Some(ID_CANCEL),
            _ => None,
        },
    );

    if cmd == ID_OK {
        out_slot.borrow_mut().take()
    } else {
        None
    }
}
pub fn show_settings_dialog(
    hinst: HINSTANCE,
    owner: HWND,
    current: &AppSettings,
) -> Option<AppSettings> {
    const ID_OK: u16 = 401;
    const ID_CANCEL: u16 = 402;
    const ID_HERDR_PRESET: u16 = 403;

    let mut draft = current.clone();
    let ctrls = std::rc::Rc::new(std::cell::RefCell::new([ptr::null_mut::<std::ffi::c_void>(); 13]));
    let ctrls_build = ctrls.clone();
    let ctrls_cmd = ctrls.clone();
    let out_slot = std::rc::Rc::new(std::cell::RefCell::new(None::<AppSettings>));
    let out_cmd = out_slot.clone();

    let cmd = run_modal_window(
        hinst,
        owner,
        owner,
        "系统选项 / Options",
        435,
        488,
        |dlg, font, dpi| {
            let s = |v| scale_px(v, dpi);
            let mut y = 14;
            let row = |y: &mut i32, lbl: &str| {
                mk_ctrl(hinst, dlg, font, "STATIC", lbl, 0, s(14), s(*y + 3), s(155), s(20), 0);
                let cur = *y;
                *y += 30;
                cur
            };

            let y0 = row(&mut y, "界面主题 / Theme:");
            let h_theme = mk_ctrl(hinst, dlg, font, "COMBOBOX", "", CBS_DROPDOWNLIST as u32 | WS_TABSTOP, s(172), s(y0), s(232), s(120), 410);
            add_combo_items(
                h_theme,
                &["深色 Dark", "曜石 Obsidian", "浅色 Light (经典 SecureCRT)"],
                match current.theme {
                    AppTheme::Dark => 0,
                    AppTheme::Obsidian => 1,
                    AppTheme::Light => 2,
                },
            );

            let y_lang = row(&mut y, "界面语言 / Language:");
            let h_lang = mk_ctrl(hinst, dlg, font, "COMBOBOX", "", CBS_DROPDOWNLIST as u32 | WS_TABSTOP, s(172), s(y_lang), s(232), s(100), 422);
            add_combo_items(
                h_lang,
                &["简体中文 (Chinese)", "English (US)"],
                match current.language {
                    AppLanguage::ZhCn => 0,
                    AppLanguage::EnUs => 1,
                },
            );

            let y1 = row(&mut y, "终端字号 (pt):");
            let h_font = mk_ctrl(hinst, dlg, font, "EDIT", &(current.font_size as i32).to_string(), WS_BORDER | WS_TABSTOP, s(172), s(y1), s(80), s(22), 411);

            let y2 = row(&mut y, "默认终端类型 ($TERM):");
            let h_term = mk_ctrl(hinst, dlg, font, "COMBOBOX", "", CBS_DROPDOWNLIST as u32 | WS_TABSTOP, s(172), s(y2), s(232), s(200), 412);
            let mut global_term_labels = vec!["协议默认 (SSH:xterm-256color / Telnet:xterm)"];
            global_term_labels.extend_from_slice(SUPPORTED_TERM_TYPES);
            let t_idx = if current.default_term_type.trim().is_empty() {
                0
            } else {
                SUPPORTED_TERM_TYPES
                    .iter()
                    .position(|&t| t.eq_ignore_ascii_case(current.default_term_type.trim()))
                    .map(|i| i + 1)
                    .unwrap_or(0)
            };
            add_combo_items(h_term, &global_term_labels, t_idx);

            let y3 = row(&mut y, "快捷按钮宽度 (0=自适应):");
            let h_qbw = mk_ctrl(hinst, dlg, font, "EDIT", &current.quick_cmd_button_width.to_string(), WS_BORDER | WS_TABSTOP, s(172), s(y3), s(80), s(22), 413);

            let y4 = row(&mut y, "标签最小/最大宽度 (px):");
            let h_tmin = mk_ctrl(hinst, dlg, font, "EDIT", &current.tab_min_width.to_string(), WS_BORDER | WS_TABSTOP, s(172), s(y4), s(80), s(22), 414);
            let h_tmax = mk_ctrl(hinst, dlg, font, "EDIT", &current.tab_max_width.to_string(), WS_BORDER | WS_TABSTOP, s(262), s(y4), s(80), s(22), 415);

            let y5 = row(&mut y, "SSH 保活间隔 (秒):");
            let h_ka = mk_ctrl(hinst, dlg, font, "EDIT", &current.ssh_keepalive_secs.to_string(), WS_BORDER | WS_TABSTOP, s(172), s(y5), s(80), s(22), 416);

            let y6 = row(&mut y, "TUI 鼠标右键策略:");
            let h_rc = mk_ctrl(hinst, dlg, font, "COMBOBOX", "", CBS_DROPDOWNLIST as u32 | WS_TABSTOP, s(172), s(y6), s(232), s(120), 419);
            add_combo_items(
                h_rc,
                &[
                    "右键粘贴 / 中键或Alt+右键菜单 (默认)",
                    "右键直接透传应用 / 中键粘贴 (Herdr 推荐)",
                    "单击粘贴 / 双击透传应用右键",
                ],
                current.input.tui_right_click_mode.to_index(),
            );

            let h_sftp = mk_ctrl(hinst, dlg, font, "BUTTON", "SSH 连上后自动连接 SFTP", BS_AUTOCHECKBOX as u32 | WS_TABSTOP, s(14), s(y + 4), s(380), s(22), 417);
            let h_hl = mk_ctrl(hinst, dlg, font, "BUTTON", "终端输出语义高亮 (IP / MAC / 告警)", BS_AUTOCHECKBOX as u32 | WS_TABSTOP, s(14), s(y + 28), s(380), s(22), 418);
            let h_ctrlv = mk_ctrl(hinst, dlg, font, "BUTTON", "TUI 中允许 Ctrl+V 本地粘贴 (取消勾选留给 Herdr/Vim)", BS_AUTOCHECKBOX as u32 | WS_TABSTOP, s(14), s(y + 52), s(390), s(22), 420);
            let h_osc52 = mk_ctrl(hinst, dlg, font, "BUTTON", "允许远端 OSC 52 写入剪贴板 (读取请求始终禁止)", BS_AUTOCHECKBOX as u32 | WS_TABSTOP, s(14), s(y + 76), s(390), s(22), 421);
            unsafe {
                SendMessageW(h_sftp, BM_SETCHECK, if current.auto_connect_sftp { BST_CHECKED } else { BST_UNCHECKED } as usize, 0);
                SendMessageW(h_hl, BM_SETCHECK, if current.output_highlight_enabled { BST_CHECKED } else { BST_UNCHECKED } as usize, 0);
                SendMessageW(h_ctrlv, BM_SETCHECK, if current.input.ctrl_v_paste_in_tui { BST_CHECKED } else { BST_UNCHECKED } as usize, 0);
                SendMessageW(h_osc52, BM_SETCHECK, if current.input.allow_osc52_write { BST_CHECKED } else { BST_UNCHECKED } as usize, 0);
            }

            mk_ctrl(hinst, dlg, font, "BUTTON", "套用 Herdr 优先预设", BS_PUSHBUTTON as u32 | WS_TABSTOP, s(14), s(y + 114), s(142), s(28), ID_HERDR_PRESET);
            mk_ctrl(hinst, dlg, font, "BUTTON", "保存并生效", BS_DEFPUSHBUTTON as u32 | WS_TABSTOP, s(228), s(y + 114), s(86), s(28), ID_OK);
            mk_ctrl(hinst, dlg, font, "BUTTON", "取消", BS_PUSHBUTTON as u32 | WS_TABSTOP, s(322), s(y + 114), s(82), s(28), ID_CANCEL);

            *ctrls_build.borrow_mut() = [
                h_theme, h_font, h_term, h_qbw, h_tmin, h_tmax, h_ka, h_sftp, h_hl, h_rc, h_ctrlv,
                h_osc52, h_lang,
            ];
        },
        move |_dlg, cmd| {
            let cs = *ctrls_cmd.borrow();
            match cmd {
                ID_HERDR_PRESET => {
                    let preset = InputSettings::herdr_priority();
                    unsafe {
                        SendMessageW(cs[9], CB_SETCURSEL, preset.tui_right_click_mode.to_index(), 0);
                        SendMessageW(cs[10], BM_SETCHECK, BST_UNCHECKED as usize, 0);
                        SendMessageW(cs[11], BM_SETCHECK, BST_CHECKED as usize, 0);
                    }
                    None
                }
                ID_OK => {
                    let th = unsafe { SendMessageW(cs[0], CB_GETCURSEL, 0, 0) };
                    draft.theme = match th {
                        1 => AppTheme::Obsidian,
                        2 => AppTheme::Light,
                        _ => AppTheme::Dark,
                    };
                    if let Ok(fs) = get_window_text(cs[1]).trim().parse::<f32>() {
                        draft.font_size = fs.clamp(8.0, 28.0);
                    }
                    let t_idx = unsafe { SendMessageW(cs[2], CB_GETCURSEL, 0, 0) }.max(0) as usize;
                    draft.default_term_type = if t_idx == 0 {
                        String::new()
                    } else {
                        normalize_term_type(
                            SUPPORTED_TERM_TYPES
                                .get(t_idx - 1)
                                .copied()
                                .unwrap_or("xterm-256color"),
                        )
                    };
                    if let Ok(w) = get_window_text(cs[3]).trim().parse::<u32>() {
                        draft.quick_cmd_button_width = w.min(300);
                    }
                    if let Ok(v) = get_window_text(cs[4]).trim().parse::<u32>() {
                        draft.tab_min_width = v.clamp(60, 300);
                    }
                    if let Ok(v) = get_window_text(cs[5]).trim().parse::<u32>() {
                        draft.tab_max_width = v.clamp(draft.tab_min_width.max(90), 420);
                    }
                    if let Ok(ka) = get_window_text(cs[6]).trim().parse::<u64>() {
                        draft.ssh_keepalive_secs = ka.min(300);
                    }
                    draft.auto_connect_sftp = unsafe { SendMessageW(cs[7], BM_GETCHECK, 0, 0) == BST_CHECKED as isize };
                    draft.output_highlight_enabled = unsafe { SendMessageW(cs[8], BM_GETCHECK, 0, 0) == BST_CHECKED as isize };
                    let rc_idx = unsafe { SendMessageW(cs[9], CB_GETCURSEL, 0, 0) }.max(0) as usize;
                    draft.input.tui_right_click_mode = TuiRightClickMode::from_index(rc_idx);
                    draft.input.ctrl_v_paste_in_tui = unsafe { SendMessageW(cs[10], BM_GETCHECK, 0, 0) == BST_CHECKED as isize };
                    draft.input.allow_osc52_write = unsafe { SendMessageW(cs[11], BM_GETCHECK, 0, 0) == BST_CHECKED as isize };
                    let lang_i = unsafe { SendMessageW(cs[12], CB_GETCURSEL, 0, 0) };
                    draft.language = if lang_i == 1 {
                        AppLanguage::EnUs
                    } else {
                        AppLanguage::ZhCn
                    };
                    *out_cmd.borrow_mut() = Some(draft.clone());
                    Some(ID_OK)
                }
                ID_CANCEL => Some(ID_CANCEL),
                _ => None,
            }
        },
    );

    if cmd == ID_OK {
        out_slot.borrow_mut().take()
    } else {
        None
    }
}

/// Result returned from the Multi-Line Paste Preview & Paced-Delay Dialog (Task 2.3).
#[derive(Debug, Clone)]
pub struct MultiLinePasteChoice {
    pub text: String,
    /// Delay in ms between lines (`0` = send all at once).
    pub line_delay_ms: u64,
}

/// Multi-line paste confirmation & preview dialog (for non-bracketed-paste plain shells).
pub fn show_multiline_paste_dialog(
    hinst: HINSTANCE,
    owner: HWND,
    initial_text: &str,
) -> Option<MultiLinePasteChoice> {
    const ID_OK: u16 = 591;
    const ID_CANCEL: u16 = 592;

    let normalized_crlf = initial_text
        .replace("\r\n", "\n")
        .replace('\r', "\n")
        .replace('\n', "\r\n");
    let line_count = normalized_crlf.lines().count().max(1);
    let headline = format!(
        "即将粘贴 {line_count} 行内容到当前终端（可在下方编辑或设置逐行延迟防止设备丢字符）："
    );

    let ctrls = std::rc::Rc::new(std::cell::RefCell::new([ptr::null_mut::<std::ffi::c_void>(); 2]));
    let ctrls_build = ctrls.clone();
    let ctrls_cmd = ctrls.clone();
    let out_slot = std::rc::Rc::new(std::cell::RefCell::new(None::<MultiLinePasteChoice>));
    let out_cmd = out_slot.clone();

    let cmd = run_modal_window(
        hinst,
        owner,
        owner,
        "多行粘贴确认",
        470,
        320,
        |dlg, font, dpi| {
            let s = |v| scale_px(v, dpi);
            mk_ctrl(hinst, dlg, font, "STATIC", &headline, 0, s(14), s(12), s(426), s(20), 0);
            let h_ed = mk_ctrl(
                hinst,
                dlg,
                font,
                "EDIT",
                &normalized_crlf,
                WS_BORDER | ES_MULTILINE as u32 | ES_WANTRETURN as u32 | WS_VSCROLL | WS_TABSTOP,
                s(14),
                s(36),
                s(426),
                s(170),
                593,
            );
            mk_ctrl(hinst, dlg, font, "STATIC", "逐行延迟 (毫秒, 0=一次性发送):", 0, s(14), s(216), s(188), s(20), 0);
            let h_delay = mk_ctrl(
                hinst,
                dlg,
                font,
                "EDIT",
                "0",
                WS_BORDER | ES_AUTOHSCROLL as u32 | WS_TABSTOP,
                s(206),
                s(213),
                s(70),
                s(22),
                594,
            );
            mk_ctrl(hinst, dlg, font, "BUTTON", "确认粘贴", BS_DEFPUSHBUTTON as u32 | WS_TABSTOP, s(266), s(248), s(84), s(28), ID_OK);
            mk_ctrl(hinst, dlg, font, "BUTTON", "取消", BS_PUSHBUTTON as u32 | WS_TABSTOP, s(358), s(248), s(82), s(28), ID_CANCEL);
            *ctrls_build.borrow_mut() = [h_ed, h_delay];
        },
        move |_dlg, cmd| {
            let cs = *ctrls_cmd.borrow();
            match cmd {
                ID_OK => {
                    let text = get_window_text(cs[0]);
                    let delay = get_window_text(cs[1]).trim().parse::<u64>().unwrap_or(0).min(10_000);
                    *out_cmd.borrow_mut() = Some(MultiLinePasteChoice {
                        text,
                        line_delay_ms: delay,
                    });
                    Some(ID_OK)
                }
                ID_CANCEL => Some(ID_CANCEL),
                _ => None,
            }
        },
    );

    if cmd == ID_OK {
        out_slot.borrow_mut().take()
    } else {
        None
    }
}

/// Action returned by the SFTP batch transfer queue details dialog (Task 4.2).
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum TransferQueueAction {
    None,
    TogglePause,
    RetryFailed,
    CancelAll,
    ClearFinished,
}

/// Modal dialog showing detailed status of every queued, active, failed, and completed SFTP task.
pub fn show_transfer_queue_dialog(
    hinst: HINSTANCE,
    owner: HWND,
    anchor: HWND,
    items: &[QueueItem],
    paused: bool,
) -> TransferQueueAction {
    const ID_PAUSE: u16 = 611;
    const ID_RETRY: u16 = 612;
    const ID_CANCEL_ALL: u16 = 613;
    const ID_CLEAR: u16 = 614;
    const ID_CLOSE: u16 = 615;

    let lines: Vec<String> = if items.is_empty() {
        vec!["当前标签没有传输队列记录。".to_string()]
    } else {
        items
            .iter()
            .map(|it| {
                let dir = match it.direction {
                    TransferDirection::Upload => "↑上传",
                    TransferDirection::Download => "↓下载",
                };
                format!(
                    "[{dir}] {} ({}%) — {}",
                    it.file_name,
                    it.percent,
                    it.status.label()
                )
            })
            .collect()
    };

    let cmd = run_modal_window(
        hinst,
        owner,
        anchor,
        "SFTP 批量传输队列详情",
        540,
        340,
        |dlg, font, dpi| {
            let s = |v| scale_px(v, dpi);
            let lb = mk_ctrl(
                hinst,
                dlg,
                font,
                "LISTBOX",
                "",
                WS_BORDER | WS_VSCROLL | LBS_NOINTEGRALHEIGHT as u32 | WS_TABSTOP,
                s(14),
                s(14),
                s(498),
                s(236),
                610,
            );
            for line in &lines {
                let w = to_wide(line);
                unsafe { SendMessageW(lb, LB_ADDSTRING, 0, w.as_ptr() as isize) };
            }
            mk_ctrl(
                hinst,
                dlg,
                font,
                "BUTTON",
                if paused { "继续队列" } else { "暂停队列" },
                BS_PUSHBUTTON as u32 | WS_TABSTOP,
                s(14),
                s(262),
                s(88),
                s(28),
                ID_PAUSE,
            );
            mk_ctrl(hinst, dlg, font, "BUTTON", "重试失败项", BS_PUSHBUTTON as u32 | WS_TABSTOP, s(110), s(262), s(92), s(28), ID_RETRY);
            mk_ctrl(hinst, dlg, font, "BUTTON", "全部取消", BS_PUSHBUTTON as u32 | WS_TABSTOP, s(210), s(262), s(84), s(28), ID_CANCEL_ALL);
            mk_ctrl(hinst, dlg, font, "BUTTON", "清理已完成", BS_PUSHBUTTON as u32 | WS_TABSTOP, s(302), s(262), s(92), s(28), ID_CLEAR);
            mk_ctrl(hinst, dlg, font, "BUTTON", "关闭", BS_DEFPUSHBUTTON as u32 | WS_TABSTOP, s(432), s(262), s(80), s(28), ID_CLOSE);
        },
        move |_dlg, cmd| match cmd {
            ID_PAUSE | ID_RETRY | ID_CANCEL_ALL | ID_CLEAR | ID_CLOSE => Some(cmd),
            _ => None,
        },
    );

    match cmd {
        ID_PAUSE => TransferQueueAction::TogglePause,
        ID_RETRY => TransferQueueAction::RetryFailed,
        ID_CANCEL_ALL => TransferQueueAction::CancelAll,
        ID_CLEAR => TransferQueueAction::ClearFinished,
        _ => TransferQueueAction::None,
    }
}

/// M14: Action returned from the Standalone SSH Tunnel Manager modal.
pub enum TunnelManagerAction {
    None,
    Save(Vec<fosterm_core::StandaloneTunnel>),
    Start(String, Vec<fosterm_core::StandaloneTunnel>),
    Stop(String, Vec<fosterm_core::StandaloneTunnel>),
    StopAll(Vec<fosterm_core::StandaloneTunnel>),
}

/// M14: Modal manager for standalone SSH local port-forwarding tunnels.
pub fn show_tunnel_manager_dialog(
    hinst: HINSTANCE,
    owner: HWND,
    initial: &[fosterm_core::StandaloneTunnel],
    ssh_sessions: &[(String, String)],
    status_rows: &[(String, String)],
) -> TunnelManagerAction {
    const ID_LIST: u16 = 950;
    const ID_ADD: u16 = 951;
    const ID_DEL: u16 = 952;
    const ID_START: u16 = 953;
    const ID_STOP: u16 = 954;
    const ID_STOP_ALL: u16 = 955;
    const ID_SAVE: u16 = 956;
    const ID_CLOSE: u16 = 957;

    let items = std::rc::Rc::new(std::cell::RefCell::new(initial.to_vec()));
    let sessions_rc = std::rc::Rc::new(ssh_sessions.to_vec());
    let status_rc = std::rc::Rc::new(status_rows.to_vec());
    let lb_cell = std::rc::Rc::new(std::cell::Cell::new(ptr::null_mut::<std::ffi::c_void>()));
    let ed_name = std::rc::Rc::new(std::cell::Cell::new(ptr::null_mut::<std::ffi::c_void>()));
    let cb_sess = std::rc::Rc::new(std::cell::Cell::new(ptr::null_mut::<std::ffi::c_void>()));
    let ed_lhost = std::rc::Rc::new(std::cell::Cell::new(ptr::null_mut::<std::ffi::c_void>()));
    let ed_lport = std::rc::Rc::new(std::cell::Cell::new(ptr::null_mut::<std::ffi::c_void>()));
    let ed_rhost = std::rc::Rc::new(std::cell::Cell::new(ptr::null_mut::<std::ffi::c_void>()));
    let ed_rport = std::rc::Rc::new(std::cell::Cell::new(ptr::null_mut::<std::ffi::c_void>()));
    let chk_lan = std::rc::Rc::new(std::cell::Cell::new(ptr::null_mut::<std::ffi::c_void>()));
    let out_action = std::rc::Rc::new(std::cell::RefCell::new(TunnelManagerAction::None));

    let refresh_lb = {
        let lb_cell = lb_cell.clone();
        let items = items.clone();
        let status_rc = status_rc.clone();
        move || {
            let lb = lb_cell.get();
            unsafe { SendMessageW(lb, LB_RESETCONTENT, 0, 0) };
            for t in items.borrow().iter() {
                let st = status_rc
                    .iter()
                    .find(|(id, _)| id == &t.id)
                    .map(|(_, s)| s.as_str())
                    .unwrap_or("已停止");
                let line = format!(
                    "[{}] {}  ({}:{} -> {}:{})",
                    st, t.name, t.local_host, t.local_port, t.remote_host, t.remote_port
                );
                let w = to_wide(&line);
                unsafe { SendMessageW(lb, LB_ADDSTRING, 0, w.as_ptr() as isize) };
            }
        }
    };

    let lb_build = lb_cell.clone();
    let ed_name_b = ed_name.clone();
    let cb_sess_b = cb_sess.clone();
    let ed_lhost_b = ed_lhost.clone();
    let ed_lport_b = ed_lport.clone();
    let ed_rhost_b = ed_rhost.clone();
    let ed_rport_b = ed_rport.clone();
    let chk_lan_b = chk_lan.clone();
    let sessions_b = sessions_rc.clone();
    let refresh_b = refresh_lb.clone();

    let lb_cmd = lb_cell.clone();
    let items_cmd = items.clone();
    let sessions_cmd = sessions_rc.clone();
    let out_cmd = out_action.clone();

    let _ = run_modal_window(
        hinst,
        owner,
        owner,
        "独立 SSH 隧道管理 (M14)",
        560,
        395,
        |dlg, font, dpi| {
            let s = |v| scale_px(v, dpi);
            let lb = mk_ctrl(
                hinst,
                dlg,
                font,
                "LISTBOX",
                "",
                WS_BORDER | WS_VSCROLL | LBS_NOTIFY as u32 | WS_TABSTOP,
                s(14),
                s(12),
                s(516),
                s(135),
                ID_LIST,
            );
            lb_build.set(lb);
            refresh_b();

            mk_ctrl(hinst, dlg, font, "STATIC", "名称:", 0, s(14), s(160), s(50), s(20), 0);
            ed_name_b.set(mk_ctrl(hinst, dlg, font, "EDIT", "DB-Tunnel", WS_BORDER | ES_AUTOHSCROLL as u32 | WS_TABSTOP, s(66), s(156), s(170), s(24), 0));

            mk_ctrl(hinst, dlg, font, "STATIC", "SSH 网关:", 0, s(250), s(160), s(65), s(20), 0);
            let cb = mk_ctrl(hinst, dlg, font, "COMBOBOX", "", CBS_DROPDOWNLIST as u32 | WS_VSCROLL | WS_TABSTOP, s(318), s(156), s(212), s(180), 0);
            for (_, label) in sessions_b.iter() {
                let w = to_wide(label);
                unsafe { SendMessageW(cb, CB_ADDSTRING, 0, w.as_ptr() as isize) };
            }
            if !sessions_b.is_empty() {
                unsafe { SendMessageW(cb, CB_SETCURSEL, 0, 0) };
            }
            cb_sess_b.set(cb);

            mk_ctrl(hinst, dlg, font, "STATIC", "本地监听:", 0, s(14), s(194), s(60), s(20), 0);
            ed_lhost_b.set(mk_ctrl(hinst, dlg, font, "EDIT", "127.0.0.1", WS_BORDER | ES_AUTOHSCROLL as u32 | WS_TABSTOP, s(76), s(190), s(110), s(24), 0));
            ed_lport_b.set(mk_ctrl(hinst, dlg, font, "EDIT", "15432", WS_BORDER | ES_AUTOHSCROLL as u32 | WS_TABSTOP, s(192), s(190), s(60), s(24), 0));

            mk_ctrl(hinst, dlg, font, "STATIC", "远端目标:", 0, s(262), s(194), s(60), s(20), 0);
            ed_rhost_b.set(mk_ctrl(hinst, dlg, font, "EDIT", "127.0.0.1", WS_BORDER | ES_AUTOHSCROLL as u32 | WS_TABSTOP, s(324), s(190), s(136), s(24), 0));
            ed_rport_b.set(mk_ctrl(hinst, dlg, font, "EDIT", "5432", WS_BORDER | ES_AUTOHSCROLL as u32 | WS_TABSTOP, s(466), s(190), s(64), s(24), 0));

            chk_lan_b.set(mk_ctrl(
                hinst,
                dlg,
                font,
                "BUTTON",
                "允许非本机环回地址 (0.0.0.0 / 局域网) 接入",
                BS_AUTOCHECKBOX as u32 | WS_TABSTOP,
                s(14),
                s(224),
                s(340),
                s(22),
                0,
            ));

            mk_ctrl(hinst, dlg, font, "BUTTON", "添加隧道", BS_PUSHBUTTON as u32 | WS_TABSTOP, s(14), s(258), s(82), s(28), ID_ADD);
            mk_ctrl(hinst, dlg, font, "BUTTON", "删除选中", BS_PUSHBUTTON as u32 | WS_TABSTOP, s(102), s(258), s(82), s(28), ID_DEL);
            mk_ctrl(hinst, dlg, font, "BUTTON", "启动选中", BS_PUSHBUTTON as u32 | WS_TABSTOP, s(194), s(258), s(82), s(28), ID_START);
            mk_ctrl(hinst, dlg, font, "BUTTON", "停止选中", BS_PUSHBUTTON as u32 | WS_TABSTOP, s(282), s(258), s(82), s(28), ID_STOP);
            mk_ctrl(hinst, dlg, font, "BUTTON", "全部停止", BS_PUSHBUTTON as u32 | WS_TABSTOP, s(370), s(258), s(82), s(28), ID_STOP_ALL);

            mk_ctrl(hinst, dlg, font, "BUTTON", "保存并关闭", BS_DEFPUSHBUTTON as u32 | WS_TABSTOP, s(340), s(310), s(96), s(28), ID_SAVE);
            mk_ctrl(hinst, dlg, font, "BUTTON", "取消", BS_PUSHBUTTON as u32 | WS_TABSTOP, s(444), s(310), s(86), s(28), ID_CLOSE);
        },
        move |dlg, cmd| match cmd {
            ID_ADD => {
                let name = get_window_text(ed_name.get()).trim().to_string();
                let lhost = get_window_text(ed_lhost.get()).trim().to_string();
                let lport = get_window_text(ed_lport.get()).trim().parse::<u16>().unwrap_or(0);
                let rhost = get_window_text(ed_rhost.get()).trim().to_string();
                let rport = get_window_text(ed_rport.get()).trim().parse::<u16>().unwrap_or(0);
                let allow_lan = unsafe { SendMessageW(chk_lan.get(), BM_GETCHECK, 0, 0) } == BST_CHECKED as isize;
                let s_idx = unsafe { SendMessageW(cb_sess.get(), CB_GETCURSEL, 0, 0) };
                let sid = if s_idx >= 0 {
                    sessions_cmd.get(s_idx as usize).map(|(id, _)| id.clone()).unwrap_or_default()
                } else {
                    String::new()
                };
                let mut tun = fosterm_core::StandaloneTunnel::new(name, sid, lport, rhost, rport);
                tun.local_host = if lhost.is_empty() { "127.0.0.1".into() } else { lhost };
                tun.allow_lan = allow_lan;
                if let Err(e) = tun.validate() {
                    let m = to_wide(&e);
                    let t = to_wide("隧道配置校验失败");
                    unsafe {
                        windows_sys::Win32::UI::WindowsAndMessaging::MessageBoxW(
                            dlg,
                            m.as_ptr(),
                            t.as_ptr(),
                            windows_sys::Win32::UI::WindowsAndMessaging::MB_OK
                                | windows_sys::Win32::UI::WindowsAndMessaging::MB_ICONWARNING,
                        );
                    }
                    return None;
                }
                items_cmd.borrow_mut().push(tun);
                refresh_lb();
                None
            }
            ID_DEL => {
                let sel = unsafe { SendMessageW(lb_cmd.get(), LB_GETCURSEL, 0, 0) };
                if sel >= 0 && (sel as usize) < items_cmd.borrow().len() {
                    items_cmd.borrow_mut().remove(sel as usize);
                    refresh_lb();
                }
                None
            }
            ID_START => {
                let sel = unsafe { SendMessageW(lb_cmd.get(), LB_GETCURSEL, 0, 0) };
                if sel >= 0 {
                    if let Some(t) = items_cmd.borrow().get(sel as usize) {
                        *out_cmd.borrow_mut() =
                            TunnelManagerAction::Start(t.id.clone(), items_cmd.borrow().clone());
                        return Some(ID_START);
                    }
                }
                None
            }
            ID_STOP => {
                let sel = unsafe { SendMessageW(lb_cmd.get(), LB_GETCURSEL, 0, 0) };
                if sel >= 0 {
                    if let Some(t) = items_cmd.borrow().get(sel as usize) {
                        *out_cmd.borrow_mut() =
                            TunnelManagerAction::Stop(t.id.clone(), items_cmd.borrow().clone());
                        return Some(ID_STOP);
                    }
                }
                None
            }
            ID_STOP_ALL => {
                *out_cmd.borrow_mut() = TunnelManagerAction::StopAll(items_cmd.borrow().clone());
                Some(ID_STOP_ALL)
            }
            ID_SAVE => {
                *out_cmd.borrow_mut() = TunnelManagerAction::Save(items_cmd.borrow().clone());
                Some(ID_SAVE)
            }
            ID_CLOSE => Some(ID_CLOSE),
            _ => None,
        },
    );

    let res = std::mem::replace(&mut *out_action.borrow_mut(), TunnelManagerAction::None);
    res
}

/// M14: Action returned from the Playbook Automation Manager modal.
pub enum PlaybookManagerAction {
    None,
    Save(Vec<fosterm_core::PlaybookProfile>),
    Run(String, Vec<fosterm_core::PlaybookProfile>),
    CancelRunning(Vec<fosterm_core::PlaybookProfile>),
}

/// M14: Modal manager for reusable multi-step cancellable Playbooks.
pub fn show_playbook_manager_dialog(
    hinst: HINSTANCE,
    owner: HWND,
    initial: &[fosterm_core::PlaybookProfile],
    is_running: bool,
) -> PlaybookManagerAction {
    const ID_LIST: u16 = 960;
    const ID_ADD: u16 = 961;
    const ID_DEL: u16 = 962;
    const ID_RUN: u16 = 963;
    const ID_CANCEL_RUN: u16 = 964;
    const ID_SAVE: u16 = 965;
    const ID_CLOSE: u16 = 966;

    let items = std::rc::Rc::new(std::cell::RefCell::new(initial.to_vec()));
    let lb_cell = std::rc::Rc::new(std::cell::Cell::new(ptr::null_mut::<std::ffi::c_void>()));
    let ed_name = std::rc::Rc::new(std::cell::Cell::new(ptr::null_mut::<std::ffi::c_void>()));
    let ed_script = std::rc::Rc::new(std::cell::Cell::new(ptr::null_mut::<std::ffi::c_void>()));
    let out_action = std::rc::Rc::new(std::cell::RefCell::new(PlaybookManagerAction::None));

    let refresh_lb = {
        let lb_cell = lb_cell.clone();
        let items = items.clone();
        move || {
            let lb = lb_cell.get();
            unsafe { SendMessageW(lb, LB_RESETCONTENT, 0, 0) };
            for p in items.borrow().iter() {
                let first_line = p.script.lines().next().unwrap_or("");
                let line = format!("{}  —  {}", p.name, first_line);
                let w = to_wide(&line);
                unsafe { SendMessageW(lb, LB_ADDSTRING, 0, w.as_ptr() as isize) };
            }
        }
    };

    let lb_b = lb_cell.clone();
    let ed_name_b = ed_name.clone();
    let ed_script_b = ed_script.clone();
    let refresh_b = refresh_lb.clone();
    let items_cmd = items.clone();
    let lb_cmd = lb_cell.clone();
    let out_cmd = out_action.clone();

    let _ = run_modal_window(
        hinst,
        owner,
        owner,
        "Playbook 自动化剧本 (M14)",
        540,
        420,
        |dlg, font, dpi| {
            let s = |v| scale_px(v, dpi);
            let lb = mk_ctrl(
                hinst,
                dlg,
                font,
                "LISTBOX",
                "",
                WS_BORDER | WS_VSCROLL | LBS_NOTIFY as u32 | WS_TABSTOP,
                s(14),
                s(12),
                s(496),
                s(125),
                ID_LIST,
            );
            lb_b.set(lb);
            refresh_b();

            mk_ctrl(hinst, dlg, font, "STATIC", "剧本名称:", 0, s(14), s(148), s(65), s(20), 0);
            ed_name_b.set(mk_ctrl(hinst, dlg, font, "EDIT", "服务器巡检", WS_BORDER | ES_AUTOHSCROLL as u32 | WS_TABSTOP, s(82), s(144), s(428), s(24), 0));

            mk_ctrl(hinst, dlg, font, "STATIC", "步骤脚本（支持 @delay 500ms / @sleep 1s）:", 0, s(14), s(174), s(350), s(20), 0);
            ed_script_b.set(mk_ctrl(
                hinst,
                dlg,
                font,
                "EDIT",
                "uname -a\r\n@delay 300ms\r\ndf -h",
                WS_BORDER | WS_VSCROLL | ES_MULTILINE as u32 | ES_WANTRETURN as u32 | WS_TABSTOP,
                s(14),
                s(196),
                s(496),
                s(96),
                0,
            ));

            mk_ctrl(hinst, dlg, font, "BUTTON", "添加剧本", BS_PUSHBUTTON as u32 | WS_TABSTOP, s(14), s(304), s(82), s(28), ID_ADD);
            mk_ctrl(hinst, dlg, font, "BUTTON", "删除选中", BS_PUSHBUTTON as u32 | WS_TABSTOP, s(102), s(304), s(82), s(28), ID_DEL);
            mk_ctrl(hinst, dlg, font, "BUTTON", "在当前窗格执行", BS_PUSHBUTTON as u32 | WS_TABSTOP, s(194), s(304), s(112), s(28), ID_RUN);
            if is_running {
                mk_ctrl(hinst, dlg, font, "BUTTON", "取消运行中", BS_PUSHBUTTON as u32 | WS_TABSTOP, s(314), s(304), s(96), s(28), ID_CANCEL_RUN);
            }

            mk_ctrl(hinst, dlg, font, "BUTTON", "保存并关闭", BS_DEFPUSHBUTTON as u32 | WS_TABSTOP, s(324), s(344), s(96), s(28), ID_SAVE);
            mk_ctrl(hinst, dlg, font, "BUTTON", "关闭", BS_PUSHBUTTON as u32 | WS_TABSTOP, s(428), s(344), s(82), s(28), ID_CLOSE);
        },
        move |_dlg, cmd| match cmd {
            ID_ADD => {
                let name = get_window_text(ed_name.get()).trim().to_string();
                let script = get_window_text(ed_script.get());
                if !name.is_empty() && !script.trim().is_empty() {
                    items_cmd
                        .borrow_mut()
                        .push(fosterm_core::PlaybookProfile::new(name, "", script));
                    refresh_lb();
                }
                None
            }
            ID_DEL => {
                let sel = unsafe { SendMessageW(lb_cmd.get(), LB_GETCURSEL, 0, 0) };
                if sel >= 0 && (sel as usize) < items_cmd.borrow().len() {
                    items_cmd.borrow_mut().remove(sel as usize);
                    refresh_lb();
                }
                None
            }
            ID_RUN => {
                let sel = unsafe { SendMessageW(lb_cmd.get(), LB_GETCURSEL, 0, 0) };
                if sel >= 0 {
                    if let Some(p) = items_cmd.borrow().get(sel as usize) {
                        *out_cmd.borrow_mut() =
                            PlaybookManagerAction::Run(p.id.clone(), items_cmd.borrow().clone());
                        return Some(ID_RUN);
                    }
                }
                None
            }
            ID_CANCEL_RUN => {
                *out_cmd.borrow_mut() =
                    PlaybookManagerAction::CancelRunning(items_cmd.borrow().clone());
                Some(ID_CANCEL_RUN)
            }
            ID_SAVE => {
                *out_cmd.borrow_mut() = PlaybookManagerAction::Save(items_cmd.borrow().clone());
                Some(ID_SAVE)
            }
            ID_CLOSE => Some(ID_CLOSE),
            _ => None,
        },
    );

    let res = std::mem::replace(&mut *out_action.borrow_mut(), PlaybookManagerAction::None);
    res
}

/// M16: Action returned by the in-app intranet update dialog.
pub enum UpdateDialogAction {
    RemindLater(String),
    SkipVersion { feed_url: String, version: String },
    OpenDownload { feed_url: String, package_url: String },
}

/// M16: In-app intranet update check / remind / skip-version dialog.
pub fn show_update_dialog(
    hinst: HINSTANCE,
    owner: HWND,
    current_version: &str,
    initial_feed_url: &str,
    skipped_version: &str,
    initial_status: &str,
    manifest: Option<&fosterm_core::update_policy::UpdateManifest>,
) -> UpdateDialogAction {
    const ID_OPEN_PKG: u16 = 971;
    const ID_SKIP: u16 = 972;
    const ID_LATER: u16 = 973;

    let ed_feed = std::rc::Rc::new(std::cell::Cell::new(ptr::null_mut::<std::ffi::c_void>()));
    let ed_feed_b = ed_feed.clone();
    let ed_feed_c = ed_feed.clone();
    let out = std::rc::Rc::new(std::cell::RefCell::new(UpdateDialogAction::RemindLater(
        initial_feed_url.to_string(),
    )));
    let out_c = out.clone();

    let pkg_url_opt = manifest.map(|m| m.package_url.clone());
    let ver_opt = manifest.map(|m| m.version.clone());
    let detail_text = if let Some(m) = manifest {
        format!(
            "通道: {}\r\n当前版本: v{}   远端版本: v{} ({})\r\n包地址: {}\r\nSHA-256: {}\r\n\r\n更新说明:\r\n{}",
            fosterm_core::update_policy::UpdateChannel::RustPortableWin64.id(),
            current_version,
            m.version,
            if m.release_date.is_empty() { "-" } else { &m.release_date },
            m.package_url,
            if m.sha256.is_empty() { "(未提供，安装前需手动核验)" } else { &m.sha256 },
            m.changelog_text.replace('\n', "\r\n"),
        )
    } else {
        format!(
            "通道: {}\r\n当前版本: v{}\r\n已跳过版本: {}\r\n\r\n状态:\r\n{}",
            fosterm_core::update_policy::UpdateChannel::RustPortableWin64.id(),
            current_version,
            if skipped_version.is_empty() { "无" } else { skipped_version },
            initial_status.replace('\n', "\r\n"),
        )
    };

    let feed_init = initial_feed_url.to_string();
    let has_update = manifest.is_some();

    let _ = run_modal_window(
        hinst,
        owner,
        owner,
        "检查内网更新 (M16)",
        540,
        365,
        |dlg, font, dpi| {
            let s = |v| scale_px(v, dpi);
            mk_ctrl(hinst, dlg, font, "STATIC", "内网更新源 URL:", 0, s(14), s(16), s(105), s(20), 0);
            ed_feed_b.set(mk_ctrl(
                hinst,
                dlg,
                font,
                "EDIT",
                &feed_init,
                WS_BORDER | ES_AUTOHSCROLL as u32 | WS_TABSTOP,
                s(122),
                s(12),
                s(388),
                s(24),
                0,
            ));

            mk_ctrl(
                hinst,
                dlg,
                font,
                "EDIT",
                &detail_text,
                WS_BORDER | WS_VSCROLL | ES_MULTILINE as u32 | ES_READONLY as u32 | WS_TABSTOP,
                s(14),
                s(46),
                s(496),
                s(220),
                0,
            );

            if has_update {
                mk_ctrl(hinst, dlg, font, "BUTTON", "打开下载包", BS_DEFPUSHBUTTON as u32 | WS_TABSTOP, s(14), s(280), s(106), s(28), ID_OPEN_PKG);
                mk_ctrl(hinst, dlg, font, "BUTTON", "跳过此版本", BS_PUSHBUTTON as u32 | WS_TABSTOP, s(128), s(280), s(102), s(28), ID_SKIP);
            }
            mk_ctrl(
                hinst,
                dlg,
                font,
                "BUTTON",
                if has_update { "稍后提醒" } else { "关闭" },
                BS_PUSHBUTTON as u32 | WS_TABSTOP,
                s(414),
                s(280),
                s(96),
                s(28),
                ID_LATER,
            );
        },
        move |_dlg, cmd| {
            let feed = get_window_text(ed_feed_c.get()).trim().to_string();
            match cmd {
                ID_OPEN_PKG => {
                    if let Some(ref url) = pkg_url_opt {
                        *out_c.borrow_mut() = UpdateDialogAction::OpenDownload {
                            feed_url: feed,
                            package_url: url.clone(),
                        };
                    }
                    Some(ID_OPEN_PKG)
                }
                ID_SKIP => {
                    if let Some(ref ver) = ver_opt {
                        *out_c.borrow_mut() = UpdateDialogAction::SkipVersion {
                            feed_url: feed,
                            version: ver.clone(),
                        };
                    }
                    Some(ID_SKIP)
                }
                ID_LATER => {
                    *out_c.borrow_mut() = UpdateDialogAction::RemindLater(feed);
                    Some(ID_LATER)
                }
                _ => None,
            }
        },
    );

    let res = std::mem::replace(
        &mut *out.borrow_mut(),
        UpdateDialogAction::RemindLater(initial_feed_url.to_string()),
    );
    res
}
