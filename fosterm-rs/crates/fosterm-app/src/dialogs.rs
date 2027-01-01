//! Pure Win32 native modal dialogs:
//! - Panel-scoped SFTP duplicate-file conflict dialog (strictly centered in SFTP panel HWND)
//! - Session Editor (SSH / Serial / Local Shell, `$TERM` dropdown, DPAPI password encryption)
//! - Quick Command Editor (Group, Label, Command, Auto-Enter, Escape/SecureCRT mode)
//! - System Options Dialog (Theme, Font Size, Default `$TERM`, Quick Button Width, Tab Widths, Keepalive)

#![allow(unsafe_code)]

use crate::win_util::{
    center_pos_in_hwnd, create_ui_font, get_window_text, scale_px, set_window_text, to_wide,
    window_dpi,
};
use fosterm_core::sftp_policy::{
    format_byte_size, ConflictAction, ConflictChoice, TransferDirection,
};
use fosterm_core::{
    normalize_term_type, AppSettings, AppTheme, AuthMethod, InputSettings, Protocol, QuickCommand,
    SessionConfig, TuiRightClickMode, SUPPORTED_TERM_TYPES,
};
use fosterm_net::serial::list_serial_ports;
use fosterm_vault::{protect_secret, unprotect_secret};
use std::ptr;
use windows_sys::Win32::Foundation::{HINSTANCE, HWND, LPARAM, LRESULT, WPARAM};
use windows_sys::Win32::Graphics::Gdi::{DeleteObject, GetSysColorBrush, HFONT, COLOR_BTNFACE};
use windows_sys::Win32::UI::Controls::{BST_CHECKED, BST_UNCHECKED};
use windows_sys::Win32::UI::Input::KeyboardAndMouse::{EnableWindow, SetFocus};
use windows_sys::Win32::UI::WindowsAndMessaging::{
    CreateWindowExW, DefWindowProcW, DestroyWindow, DispatchMessageW, GetMessageW,
    GetWindowLongPtrW, LoadCursorW, RegisterClassW, SendMessageW, SetWindowLongPtrW, ShowWindow,
    TranslateMessage, BM_GETCHECK, BM_SETCHECK, BS_AUTOCHECKBOX, BS_DEFPUSHBUTTON, BS_PUSHBUTTON,
    CBS_DROPDOWNLIST, CB_ADDSTRING, CB_GETCURSEL, CB_SETCURSEL, ES_AUTOHSCROLL, ES_MULTILINE,
    ES_PASSWORD, ES_WANTRETURN, GWLP_USERDATA, IDC_ARROW, MSG, SW_SHOW, WM_CLOSE, WM_COMMAND,
    WM_SETFONT, WNDCLASSW, WS_BORDER, WS_CAPTION, WS_CHILD, WS_EX_DLGMODALFRAME, WS_POPUP,
    WS_SYSMENU, WS_TABSTOP, WS_VISIBLE, WS_VSCROLL,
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
    let dpi = window_dpi(if !anchor.is_null() { anchor } else { owner });
    let w = scale_px(w_96, dpi);
    let h = scale_px(h_96, dpi);
    let (x, y) = center_pos_in_hwnd(if !anchor.is_null() { anchor } else { owner }, w, h);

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
        SetFocus(dlg);

        let mut msg: MSG = std::mem::zeroed();
        while !(*st_ptr).done && GetMessageW(&mut msg, ptr::null_mut(), 0, 0) > 0 {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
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

/// Native Win32 Session Editor Dialog (SSH / Serial / Local Shell).
pub fn show_session_editor_dialog(
    hinst: HINSTANCE,
    owner: HWND,
    initial: &SessionConfig,
    is_new: bool,
) -> Option<SessionConfig> {
    const ID_OK: u16 = 201;
    const ID_CANCEL: u16 = 202;
    const ID_BROWSE_KEY: u16 = 203;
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

    let ports = list_serial_ports();
    let mut com_labels: Vec<String> = ports.iter().map(|p| p.port_name.clone()).collect();
    if !initial.serial.port_name.is_empty() && !com_labels.contains(&initial.serial.port_name) {
        com_labels.insert(0, initial.serial.port_name.clone());
    }
    if com_labels.is_empty() {
        com_labels.push("COM1".to_string());
    }
    let bauds = ["9600", "19200", "38400", "57600", "115200", "230400", "460800", "921600"];

    let ctrls = std::rc::Rc::new(std::cell::RefCell::new([ptr::null_mut::<std::ffi::c_void>(); 11]));
    let ctrls_build = ctrls.clone();
    let ctrls_cmd = ctrls.clone();

    let result_slot = std::rc::Rc::new(std::cell::RefCell::new(None::<SessionConfig>));
    let result_cmd = result_slot.clone();
    let com_labels_cmd = com_labels.clone();

    let title = if is_new { "新建会话" } else { "编辑会话" };
    let cmd = run_modal_window(
        hinst,
        owner,
        owner,
        title,
        430,
        410,
        |dlg, font, dpi| {
            let s = |v| scale_px(v, dpi);
            let mut y = 12;
            let row = |y: &mut i32, lbl: &str| {
                mk_ctrl(hinst, dlg, font, "STATIC", lbl, 0, s(14), s(*y + 3), s(96), s(20), 0);
                let cur = *y;
                *y += 30;
                cur
            };

            let y0 = row(&mut y, "协议:");
            let h_proto = mk_ctrl(hinst, dlg, font, "COMBOBOX", "", CBS_DROPDOWNLIST as u32 | WS_TABSTOP, s(114), s(y0), s(286), s(120), ID_PROTO);
            add_combo_items(
                h_proto,
                &["SSH", "Serial (串口)", "Local Shell (本地终端)"],
                match initial.protocol {
                    Protocol::Ssh => 0,
                    Protocol::Serial => 1,
                    Protocol::LocalShell => 2,
                },
            );

            let y1 = row(&mut y, "会话名称:");
            let h_name = mk_ctrl(hinst, dlg, font, "EDIT", &initial.name, WS_BORDER | ES_AUTOHSCROLL as u32 | WS_TABSTOP, s(114), s(y1), s(286), s(22), ID_NAME);

            let y2 = row(&mut y, "分组:");
            let h_group = mk_ctrl(hinst, dlg, font, "EDIT", &initial.group, WS_BORDER | ES_AUTOHSCROLL as u32 | WS_TABSTOP, s(114), s(y2), s(286), s(22), ID_GROUP);

            let y3 = row(&mut y, "主机 / IP:");
            let h_host = mk_ctrl(hinst, dlg, font, "EDIT", &initial.host, WS_BORDER | ES_AUTOHSCROLL as u32 | WS_TABSTOP, s(114), s(y3), s(206), s(22), ID_HOST);
            let port_str = if initial.port == 0 { "22".to_string() } else { initial.port.to_string() };
            let h_port = mk_ctrl(hinst, dlg, font, "EDIT", &port_str, WS_BORDER | ES_AUTOHSCROLL as u32 | WS_TABSTOP, s(328), s(y3), s(72), s(22), ID_PORT);

            let y4 = row(&mut y, "用户名:");
            let h_user = mk_ctrl(hinst, dlg, font, "EDIT", &initial.username, WS_BORDER | ES_AUTOHSCROLL as u32 | WS_TABSTOP, s(114), s(y4), s(286), s(22), ID_USER);

            let y5 = row(&mut y, "密码:");
            let h_pwd = mk_ctrl(hinst, dlg, font, "EDIT", &plain_pwd, WS_BORDER | ES_PASSWORD as u32 | ES_AUTOHSCROLL as u32 | WS_TABSTOP, s(114), s(y5), s(286), s(22), ID_PWD);

            let y6 = row(&mut y, "私钥文件(可选):");
            let key_init = initial.private_key_path.as_deref().unwrap_or("");
            let h_key = mk_ctrl(hinst, dlg, font, "EDIT", key_init, WS_BORDER | ES_AUTOHSCROLL as u32 | WS_TABSTOP, s(114), s(y6), s(218), s(22), ID_KEY);
            mk_ctrl(hinst, dlg, font, "BUTTON", "浏览...", BS_PUSHBUTTON as u32 | WS_TABSTOP, s(338), s(y6), s(62), s(22), ID_BROWSE_KEY);

            let y7 = row(&mut y, "终端类型 ($TERM):");
            let h_term = mk_ctrl(hinst, dlg, font, "COMBOBOX", "", CBS_DROPDOWNLIST as u32 | WS_TABSTOP, s(114), s(y7), s(286), s(200), ID_TERM);
            let term_idx = SUPPORTED_TERM_TYPES
                .iter()
                .position(|&t| t.eq_ignore_ascii_case(&initial.term_type))
                .unwrap_or(0);
            add_combo_items(h_term, SUPPORTED_TERM_TYPES, term_idx);

            let y8 = row(&mut y, "串口 / 波特率:");
            let h_com = mk_ctrl(hinst, dlg, font, "COMBOBOX", "", CBS_DROPDOWNLIST as u32 | WS_TABSTOP, s(114), s(y8), s(140), s(160), ID_COM);
            let com_refs: Vec<&str> = com_labels.iter().map(|s| s.as_str()).collect();
            let com_idx = com_labels.iter().position(|p| p == &initial.serial.port_name).unwrap_or(0);
            add_combo_items(h_com, &com_refs, com_idx);

            let h_baud = mk_ctrl(hinst, dlg, font, "COMBOBOX", "", CBS_DROPDOWNLIST as u32 | WS_TABSTOP, s(262), s(y8), s(138), s(160), ID_BAUD);
            let baud_str = initial.serial.baud_rate.to_string();
            let baud_idx = bauds.iter().position(|&b| b == baud_str).unwrap_or(4);
            add_combo_items(h_baud, &bauds, baud_idx);

            mk_ctrl(hinst, dlg, font, "BUTTON", "保存", BS_DEFPUSHBUTTON as u32 | WS_TABSTOP, s(236), s(y + 18), s(78), s(28), ID_OK);
            mk_ctrl(hinst, dlg, font, "BUTTON", "取消", BS_PUSHBUTTON as u32 | WS_TABSTOP, s(322), s(y + 18), s(78), s(28), ID_CANCEL);

            *ctrls_build.borrow_mut() = [h_proto, h_name, h_group, h_host, h_port, h_user, h_pwd, h_key, h_term, h_com, h_baud];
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
                ID_OK => {
                    let proto_sel = unsafe { SendMessageW(cs[0], CB_GETCURSEL, 0, 0) };
                    out_session.protocol = match proto_sel {
                        1 => Protocol::Serial,
                        2 => Protocol::LocalShell,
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
                    out_session.port = get_window_text(cs[4]).trim().parse().unwrap_or(22);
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
                    out_session.term_type = normalize_term_type(
                        SUPPORTED_TERM_TYPES.get(term_idx).copied().unwrap_or("xterm-256color"),
                    );
                    let com_idx = unsafe { SendMessageW(cs[9], CB_GETCURSEL, 0, 0) }.max(0) as usize;
                    if let Some(p) = com_labels_cmd.get(com_idx) {
                        out_session.serial.port_name = p.clone();
                    }
                    let baud_idx = unsafe { SendMessageW(cs[10], CB_GETCURSEL, 0, 0) }.max(0) as usize;
                    if let Some(&b) = bauds.get(baud_idx) {
                        out_session.serial.baud_rate = b.parse().unwrap_or(115200);
                    }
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

/// Native Win32 Quick Command Editor Dialog.
pub fn show_quick_cmd_dialog(
    hinst: HINSTANCE,
    owner: HWND,
    default_group: &str,
) -> Option<QuickCommand> {
    const ID_OK: u16 = 301;
    const ID_CANCEL: u16 = 302;

    let ctrls = std::rc::Rc::new(std::cell::RefCell::new([ptr::null_mut::<std::ffi::c_void>(); 6]));
    let ctrls_build = ctrls.clone();
    let ctrls_cmd = ctrls.clone();
    let out_slot = std::rc::Rc::new(std::cell::RefCell::new(None::<QuickCommand>));
    let out_cmd = out_slot.clone();

    let cmd = run_modal_window(
        hinst,
        owner,
        owner,
        "添加快捷命令",
        400,
        300,
        |dlg, font, dpi| {
            let s = |v| scale_px(v, dpi);
            mk_ctrl(hinst, dlg, font, "STATIC", "分组:", 0, s(14), s(16), s(60), s(20), 0);
            let h_grp = mk_ctrl(hinst, dlg, font, "EDIT", default_group, WS_BORDER | ES_AUTOHSCROLL as u32 | WS_TABSTOP, s(78), s(12), s(294), s(22), 310);

            mk_ctrl(hinst, dlg, font, "STATIC", "名称:", 0, s(14), s(46), s(60), s(20), 0);
            let h_lbl = mk_ctrl(hinst, dlg, font, "EDIT", "", WS_BORDER | ES_AUTOHSCROLL as u32 | WS_TABSTOP, s(78), s(42), s(294), s(22), 311);

            mk_ctrl(hinst, dlg, font, "STATIC", "命令内容 (支持 @delay 秒数 或 SecureCRT \\r / \\p):", 0, s(14), s(74), s(358), s(20), 0);
            let h_cmd = mk_ctrl(
                hinst,
                dlg,
                font,
                "EDIT",
                "",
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
                SendMessageW(h_enter, BM_SETCHECK, BST_CHECKED as usize, 0);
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

/// Native Win32 System Options Dialog (includes TUI right-click policy & Herdr priority preset).
pub fn show_settings_dialog(
    hinst: HINSTANCE,
    owner: HWND,
    current: &AppSettings,
) -> Option<AppSettings> {
    const ID_OK: u16 = 401;
    const ID_CANCEL: u16 = 402;
    const ID_HERDR_PRESET: u16 = 403;

    let mut draft = current.clone();
    let ctrls = std::rc::Rc::new(std::cell::RefCell::new([ptr::null_mut::<std::ffi::c_void>(); 12]));
    let ctrls_build = ctrls.clone();
    let ctrls_cmd = ctrls.clone();
    let out_slot = std::rc::Rc::new(std::cell::RefCell::new(None::<AppSettings>));
    let out_cmd = out_slot.clone();

    let cmd = run_modal_window(
        hinst,
        owner,
        owner,
        "系统选项",
        435,
        455,
        |dlg, font, dpi| {
            let s = |v| scale_px(v, dpi);
            let mut y = 14;
            let row = |y: &mut i32, lbl: &str| {
                mk_ctrl(hinst, dlg, font, "STATIC", lbl, 0, s(14), s(*y + 3), s(155), s(20), 0);
                let cur = *y;
                *y += 30;
                cur
            };

            let y0 = row(&mut y, "界面主题:");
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

            let y1 = row(&mut y, "终端字号 (pt):");
            let h_font = mk_ctrl(hinst, dlg, font, "EDIT", &(current.font_size as i32).to_string(), WS_BORDER | WS_TABSTOP, s(172), s(y1), s(80), s(22), 411);

            let y2 = row(&mut y, "默认终端类型 ($TERM):");
            let h_term = mk_ctrl(hinst, dlg, font, "COMBOBOX", "", CBS_DROPDOWNLIST as u32 | WS_TABSTOP, s(172), s(y2), s(232), s(200), 412);
            let t_idx = SUPPORTED_TERM_TYPES
                .iter()
                .position(|&t| t.eq_ignore_ascii_case(&current.default_term_type))
                .unwrap_or(0);
            add_combo_items(h_term, SUPPORTED_TERM_TYPES, t_idx);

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
                h_osc52,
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
                    draft.default_term_type = normalize_term_type(
                        SUPPORTED_TERM_TYPES.get(t_idx).copied().unwrap_or("xterm-256color"),
                    );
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
