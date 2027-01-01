//! Main FOSTerm desktop application (`eframe` / `egui` + `egui_dock`).

use crate::sftp_panel::SftpPanelState;
use crate::terminal_view::show_terminal_canvas;
use crate::theme::{apply_theme, dock_style};
use egui::{Color32, RichText, ScrollArea, Vec2};
use egui_dock::{DockArea, DockState, TabViewer};
use fosterm_core::{
    normalize_term_type, parse_quick_command_steps, parse_quick_connect, AppSettings, AppTheme,
    AuthMethod, EscapeMode, Protocol, QuickCommand, SerialFlowControl, SerialParity, SessionConfig,
    SUPPORTED_TERM_TYPES,
};
use fosterm_import::{
    import_securecrt_sessions_dir, parse_securecrt_buttonbar_ini, parse_windterm_sessions_json,
};
use fosterm_net::local_pty::spawn_local_shell;
use fosterm_net::serial::{list_serial_ports, spawn_serial, DetectedSerialPort};
use fosterm_net::ssh::{spawn_ssh, SshConnectParams};
use fosterm_net::{TransportEvent, TransportHandle};
use fosterm_storage::Storage;
use fosterm_term::TerminalEngine;
use fosterm_vault::{protect_secret, unprotect_secret};
use std::collections::{BTreeMap, HashMap};
use std::sync::Arc;
use tokio::sync::mpsc;
use uuid::Uuid;

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum ConnectionState {
    Connecting,
    Connected,
    Disconnected,
}

pub struct TerminalTab {
    pub session_id: Option<String>,
    pub title: String,
    pub protocol: Protocol,
    pub term_type: String,
    pub state: ConnectionState,
    pub status_text: String,
    pub engine: TerminalEngine,
    pub transport: Option<TransportHandle>,
    pub event_rx: Option<mpsc::UnboundedReceiver<TransportEvent>>,
    pub sftp: SftpPanelState,
    pub input_line_buf: String,
    pub quick_cmd_group: Option<String>,
}

struct SessionEditorModal {
    session: SessionConfig,
    plain_password: String,
    plain_passphrase: String,
    is_new: bool,
    available_ports: Vec<DetectedSerialPort>,
    error: Option<String>,
}

struct QuickCmdEditorModal {
    cmd: QuickCommand,
    is_new: bool,
}

pub struct FostermApp {
    rt: tokio::runtime::Runtime,
    storage: Storage,
    settings: AppSettings,
    sessions: Vec<SessionConfig>,
    quick_commands: Vec<QuickCommand>,
    dock_state: DockState<String>,
    tabs: HashMap<String, TerminalTab>,
    active_tab_id: Option<String>,
    active_quick_group: String,

    // Quick connect bar state
    quick_target: String,
    quick_target_prev: String,
    quick_password: String,

    // Sidebar filter & status toast
    session_filter: String,
    toast_msg: Option<String>,

    // Broadcast input bar
    show_broadcast_bar: bool,
    broadcast_input: String,
    broadcast_all_tabs: bool,

    // Modals
    session_editor: Option<SessionEditorModal>,
    quick_cmd_editor: Option<QuickCmdEditorModal>,
    show_settings: bool,
    settings_draft: AppSettings,
}

impl FostermApp {
    pub fn new(cc: &eframe::CreationContext<'_>) -> Self {
        crate::fonts::configure_fonts(&cc.egui_ctx);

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

        apply_theme(&cc.egui_ctx, settings.theme);

        let mut app = Self {
            rt,
            storage,
            settings_draft: settings.clone(),
            settings,
            sessions,
            quick_commands,
            dock_state: DockState::new(Vec::new()),
            tabs: HashMap::new(),
            active_tab_id: None,
            active_quick_group: "Default".to_string(),
            quick_target: String::new(),
            quick_target_prev: String::new(),
            quick_password: String::new(),
            session_filter: String::new(),
            toast_msg: None,
            show_broadcast_bar: false,
            broadcast_input: String::new(),
            broadcast_all_tabs: false,
            session_editor: None,
            quick_cmd_editor: None,
            show_settings: false,
        };

        // Open a Local Shell tab immediately on startup so the user gets a ready terminal in <0.3s.
        let welcome = SessionConfig::new_local("Local PowerShell");
        app.open_session(&welcome, None, &cc.egui_ctx);

        app
    }

    fn wake_callback(ctx: &egui::Context) -> Arc<dyn Fn() + Send + Sync> {
        let ctx = ctx.clone();
        Arc::new(move || ctx.request_repaint())
    }

    fn open_session(
        &mut self,
        session: &SessionConfig,
        override_password: Option<String>,
        ctx: &egui::Context,
    ) {
        let tab_id = Uuid::new_v4().to_string();
        let cols = 100usize;
        let rows = 30usize;
        let engine = TerminalEngine::new(cols, rows, self.settings.scrollback_lines);
        let wake = Self::wake_callback(ctx);

        let term_type = normalize_term_type(&session.term_type);
        let (transport, event_rx, init_state, init_status) = match session.protocol {
            Protocol::LocalShell => {
                match spawn_local_shell(
                    session.local_shell.clone(),
                    term_type.clone(),
                    cols as u16,
                    rows as u16,
                    wake,
                ) {
                    Ok((h, rx)) => (
                        Some(h),
                        Some(rx),
                        ConnectionState::Connected,
                        "Local shell ready".to_string(),
                    ),
                    Err(e) => (
                        None,
                        None,
                        ConnectionState::Disconnected,
                        format!("Failed to start local shell: {e}"),
                    ),
                }
            }
            Protocol::Serial => match spawn_serial(session.serial.clone(), wake) {
                Ok((h, rx)) => (
                    Some(h),
                    Some(rx),
                    ConnectionState::Connected,
                    format!(
                        "{} @ {} baud",
                        session.serial.port_name, session.serial.baud_rate
                    ),
                ),
                Err(e) => (
                    None,
                    None,
                    ConnectionState::Disconnected,
                    format!("Failed to open {}: {e}", session.serial.port_name),
                ),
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
                    ConnectionState::Connecting,
                    format!("Connecting to {}@{}:{}...", session.username, session.host, session.port),
                )
            }
        };

        let saved_group = session.quick_cmd_group.clone();
        let tab = TerminalTab {
            session_id: if self.sessions.iter().any(|s| s.id == session.id) {
                Some(session.id.clone())
            } else {
                None
            },
            title: session.name.clone(),
            protocol: session.protocol,
            term_type,
            state: init_state,
            status_text: init_status,
            engine,
            transport,
            event_rx,
            sftp: SftpPanelState::default(),
            input_line_buf: String::new(),
            quick_cmd_group: saved_group.clone(),
        };

        self.tabs.insert(tab_id.clone(), tab);
        self.dock_state.push_to_focused_leaf(tab_id.clone());
        self.active_tab_id = Some(tab_id);
        if let Some(g) = saved_group {
            self.active_quick_group = g;
        }
    }

    fn poll_all_transports(&mut self, ctx: &egui::Context) {
        let wake = Self::wake_callback(ctx);
        for tab in self.tabs.values_mut() {
            let mut replies = Vec::new();
            let mut newly_ready_sftp = None;

            if let Some(rx) = tab.event_rx.as_mut() {
                while let Ok(ev) = rx.try_recv() {
                    match ev {
                        TransportEvent::Connected => {
                            tab.state = ConnectionState::Connected;
                            tab.status_text = "Connected".into();
                        }
                        TransportEvent::Output(bytes) => {
                            let r = tab.engine.feed(&bytes);
                            replies.extend(r);
                        }
                        TransportEvent::Status(msg) => {
                            tab.status_text = msg;
                        }
                        TransportEvent::Disconnected(reason) => {
                            tab.state = ConnectionState::Disconnected;
                            tab.status_text = reason.clone();
                            let notice = format!("\r\n\x1b[31m[Disconnected: {reason}]\x1b[0m\r\n");
                            tab.engine.feed(notice.as_bytes());
                        }
                        TransportEvent::SftpReady(handle) => {
                            newly_ready_sftp = Some(handle);
                        }
                    }
                }
            }

            if let Some(handle) = newly_ready_sftp {
                tab.sftp.handle = Some(handle);
                tab.sftp.request_list_dir(self.rt.handle(), "~", wake.clone());
            }

            if let Some(transport) = &tab.transport {
                for r in replies {
                    transport.send_bytes(r);
                }
            }

            tab.sftp.poll_events(self.rt.handle(), wake.clone());
        }
    }

    fn execute_quick_command(&self, cmd: &QuickCommand) {
        let Some(active_id) = &self.active_tab_id else {
            return;
        };
        let Some(tab) = self.tabs.get(active_id) else {
            return;
        };
        if tab.state != ConnectionState::Connected {
            return;
        }
        let Some(transport) = tab.transport.clone() else {
            return;
        };

        let mode = if cmd.securecrt_mode {
            EscapeMode::SecureCrt
        } else if cmd.parse_escapes {
            EscapeMode::Standard
        } else {
            EscapeMode::None
        };
        let steps = parse_quick_command_steps(&cmd.command, cmd.auto_enter, mode);
        if steps.is_empty() {
            return;
        }

        self.rt.spawn(async move {
            for step in steps {
                if step.delay_ms > 0 {
                    tokio::time::sleep(std::time::Duration::from_millis(step.delay_ms)).await;
                }
                if !step.payload.is_empty() {
                    transport.send_bytes(step.payload);
                }
            }
        });
    }

    fn quick_command_groups(&self) -> Vec<String> {
        let mut groups: Vec<String> = vec!["Default".to_string()];
        for c in &self.quick_commands {
            if !groups.contains(&c.group) {
                groups.push(c.group.clone());
            }
        }
        groups
    }

    fn set_active_quick_group_for_current_tab(&mut self, new_group: String) {
        self.active_quick_group = new_group.clone();
        if let Some(active_id) = &self.active_tab_id {
            if let Some(tab) = self.tabs.get_mut(active_id) {
                tab.quick_cmd_group = Some(new_group.clone());
                if let Some(sid) = tab.session_id.clone() {
                    let _ = self
                        .storage
                        .set_session_quick_cmd_group(&sid, Some(&new_group));
                    if let Some(s) = self.sessions.iter_mut().find(|s| s.id == sid) {
                        s.quick_cmd_group = Some(new_group);
                    }
                }
            }
        }
    }

    fn show_top_bar(&mut self, ui: &mut egui::Ui, ctx: &egui::Context) {
        egui::Panel::top("fosterm_top_bar").show(ui, |ui| {
            // Menu row.
            egui::MenuBar::new().ui(ui, |ui| {
                ui.menu_button("文件", |ui| {
                    if ui.button("新建 SSH 会话...").clicked() {
                        self.open_session_editor(SessionConfig::new_ssh("New SSH", "", 22, "root"), true);
                        ui.close();
                    }
                    if ui.button("新建串口会话...").clicked() {
                        self.open_session_editor(SessionConfig::new_serial("New Serial", "COM1", 115200), true);
                        ui.close();
                    }
                    if ui.button("新建本地终端").clicked() {
                        let local = SessionConfig::new_local("Local PowerShell");
                        self.open_session(&local, None, ctx);
                        ui.close();
                    }
                    ui.separator();
                    if ui.button("导入 SecureCRT 会话目录...").clicked() {
                        if let Some(dir) = rfd::FileDialog::new().pick_folder() {
                            match import_securecrt_sessions_dir(&dir) {
                                Ok(imported) => {
                                    let mut added = 0usize;
                                    for s in imported {
                                        if self.storage.upsert_session(&s).is_ok() {
                                            added += 1;
                                        }
                                    }
                                    self.sessions = self.storage.list_sessions().unwrap_or_default();
                                    self.toast_msg = Some(format!("已从 SecureCRT 导入 {added} 个会话"));
                                }
                                Err(e) => {
                                    self.toast_msg = Some(format!("导入失败：{e}"));
                                }
                            }
                        }
                        ui.close();
                    }
                    if ui.button("导入 SecureCRT 快捷按钮 (.ini)...").clicked() {
                        if let Some(file) = rfd::FileDialog::new()
                            .add_filter("INI files", &["ini"])
                            .pick_file()
                        {
                            if let Ok(content) = std::fs::read_to_string(&file) {
                                let cmds = parse_securecrt_buttonbar_ini(&content);
                                let count = cmds.len();
                                for c in cmds {
                                    let _ = self.storage.upsert_quick_command(&c);
                                }
                                self.quick_commands =
                                    self.storage.list_quick_commands().unwrap_or_default();
                                self.toast_msg = Some(format!("已导入 {count} 个 SecureCRT 快捷按钮"));
                            }
                        }
                        ui.close();
                    }
                    if ui.button("导入 WindTerm 会话 (.sessions)...").clicked() {
                        if let Some(file) = rfd::FileDialog::new()
                            .add_filter("WindTerm sessions", &["sessions", "json"])
                            .pick_file()
                        {
                            if let Ok(content) = std::fs::read_to_string(&file) {
                                match parse_windterm_sessions_json(&content) {
                                    Ok(imported) => {
                                        let mut added = 0usize;
                                        for s in imported {
                                            if self.storage.upsert_session(&s).is_ok() {
                                                added += 1;
                                            }
                                        }
                                        self.sessions =
                                            self.storage.list_sessions().unwrap_or_default();
                                        self.toast_msg =
                                            Some(format!("已从 WindTerm 导入 {added} 个会话"));
                                    }
                                    Err(e) => {
                                        self.toast_msg = Some(format!("导入失败：{e}"));
                                    }
                                }
                            }
                        }
                        ui.close();
                    }
                });

                ui.menu_button("视图", |ui| {
                    if ui
                        .checkbox(&mut self.settings.show_session_sidebar, "左侧会话管理栏")
                        .changed()
                    {
                        let _ = self.storage.save_settings(&self.settings);
                    }
                    if ui
                        .checkbox(&mut self.settings.show_sftp_sidebar, "右侧 SFTP 文件栏")
                        .changed()
                    {
                        let _ = self.storage.save_settings(&self.settings);
                    }
                    if ui
                        .checkbox(&mut self.settings.show_quick_cmd_bar, "底部快捷命令栏")
                        .changed()
                    {
                        let _ = self.storage.save_settings(&self.settings);
                    }
                    ui.checkbox(&mut self.show_broadcast_bar, "命令输入与多端广播栏");
                });

                ui.menu_button("工具", |ui| {
                    if ui.button("系统选项...").clicked() {
                        self.settings_draft = self.settings.clone();
                        self.show_settings = true;
                        ui.close();
                    }
                });

                ui.with_layout(egui::Layout::right_to_left(egui::Align::Center), |ui| {
                    if let Some(msg) = &self.toast_msg {
                        ui.colored_label(Color32::from_rgb(78, 201, 176), msg);
                    }
                });
            });

            ui.separator();

            // Quick Connect strip (clears password whenever target host changes!).
            ui.horizontal(|ui| {
                ui.label(RichText::new("快速连接:").strong());
                let target_resp = ui.add(
                    egui::TextEdit::singleline(&mut self.quick_target)
                        .hint_text("user@10.0.0.1:22 / COM5 / local")
                        .desired_width(240.0),
                );
                if self.quick_target != self.quick_target_prev {
                    // Security invariant: never reuse the previous host's password on a new target.
                    self.quick_password.clear();
                    self.quick_target_prev = self.quick_target.clone();
                }
                let pwd_resp = ui.add(
                    egui::TextEdit::singleline(&mut self.quick_password)
                        .password(true)
                        .hint_text("密码 (可选)")
                        .desired_width(130.0),
                );
                let enter_pressed = (target_resp.lost_focus() || pwd_resp.lost_focus())
                    && ui.input(|i| i.key_pressed(egui::Key::Enter));
                if ui.button("连接").clicked() || enter_pressed {
                    if let Some(parsed) = parse_quick_connect(&self.quick_target) {
                        let pwd = if self.quick_password.is_empty() {
                            None
                        } else {
                            Some(self.quick_password.clone())
                        };
                        let sess = match parsed.protocol {
                            Protocol::Ssh => {
                                let label = format!("{}@{}", parsed.username, parsed.host);
                                let mut s = SessionConfig::new_ssh(
                                    label,
                                    parsed.host,
                                    parsed.port,
                                    parsed.username,
                                );
                                s.term_type = self.settings.default_term_type.clone();
                                s
                            }
                            Protocol::Serial => {
                                SessionConfig::new_serial(parsed.host.clone(), parsed.host, 115200)
                            }
                            Protocol::LocalShell => SessionConfig::new_local("Local PowerShell"),
                        };
                        self.open_session(&sess, pwd, ctx);
                        self.quick_password.clear();
                    }
                }
                if ui.button("+ 本地终端").clicked() {
                    let local = SessionConfig::new_local("Local PowerShell");
                    self.open_session(&local, None, ctx);
                }
            });
        });
    }

    fn show_session_sidebar(&mut self, ui: &mut egui::Ui, ctx: &egui::Context) {
        if !self.settings.show_session_sidebar {
            return;
        }
        egui::Panel::left("fosterm_session_sidebar")
            .resizable(true)
            .default_size(230.0)
            .min_size(170.0)
            .show(ui, |ui| {
                ui.horizontal(|ui| {
                    ui.label(RichText::new("会话管理").strong());
                    ui.with_layout(egui::Layout::right_to_left(egui::Align::Center), |ui| {
                        if ui.small_button("+ 新建").clicked() {
                            let mut s = SessionConfig::new_ssh("New SSH", "", 22, "root");
                            s.term_type = self.settings.default_term_type.clone();
                            self.open_session_editor(s, true);
                        }
                    });
                });
                ui.add(
                    egui::TextEdit::singleline(&mut self.session_filter)
                        .hint_text("搜索会话名称/主机...")
                        .desired_width(f32::INFINITY),
                );
                ui.separator();

                let filter = self.session_filter.trim().to_ascii_lowercase();
                let mut grouped: BTreeMap<String, Vec<SessionConfig>> = BTreeMap::new();
                for s in &self.sessions {
                    if !filter.is_empty()
                        && !s.name.to_ascii_lowercase().contains(&filter)
                        && !s.host.to_ascii_lowercase().contains(&filter)
                        && !s.group.to_ascii_lowercase().contains(&filter)
                    {
                        continue;
                    }
                    grouped.entry(s.group.clone()).or_default().push(s.clone());
                }

                let mut to_open: Option<SessionConfig> = None;
                let mut to_edit: Option<SessionConfig> = None;
                let mut to_delete: Option<String> = None;

                ScrollArea::vertical().auto_shrink([false; 2]).show(ui, |ui| {
                    if grouped.is_empty() {
                        ui.label(RichText::new("暂无保存的会话，点击右上角「+ 新建」或从菜单导入。").weak());
                    }
                    for (group_name, items) in grouped {
                        egui::CollapsingHeader::new(format!("📂 {group_name} ({})", items.len()))
                            .default_open(true)
                            .show(ui, |ui| {
                                for s in items {
                                    let badge = match s.protocol {
                                        Protocol::Ssh => "🖥",
                                        Protocol::Serial => "🔌",
                                        Protocol::LocalShell => "💻",
                                    };
                                    let resp = ui
                                        .selectable_label(false, format!("{badge} {}", s.name))
                                        .on_hover_text(format!(
                                            "{} — {}:{} ($TERM={})",
                                            s.protocol.label(),
                                            s.host,
                                            s.port,
                                            s.term_type
                                        ));
                                    if resp.double_clicked() {
                                        to_open = Some(s.clone());
                                    }
                                    resp.context_menu(|ui| {
                                        if ui.button("连接").clicked() {
                                            to_open = Some(s.clone());
                                            ui.close();
                                        }
                                        if ui.button("编辑...").clicked() {
                                            to_edit = Some(s.clone());
                                            ui.close();
                                        }
                                        if ui.button("删除").clicked() {
                                            to_delete = Some(s.id.clone());
                                            ui.close();
                                        }
                                    });
                                }
                            });
                    }
                });

                if let Some(s) = to_open {
                    self.open_session(&s, None, ctx);
                }
                if let Some(s) = to_edit {
                    self.open_session_editor(s, false);
                }
                if let Some(id) = to_delete {
                    let _ = self.storage.delete_session(&id);
                    self.sessions = self.storage.list_sessions().unwrap_or_default();
                }
            });
    }

    fn show_sftp_sidebar(&mut self, ui: &mut egui::Ui, ctx: &egui::Context) {
        if !self.settings.show_sftp_sidebar {
            return;
        }
        let wake = Self::wake_callback(ctx);
        let active_id = self.active_tab_id.clone();

        egui::Panel::right("fosterm_sftp_sidebar")
            .resizable(true)
            .default_size(300.0)
            .min_size(220.0)
            .show(ui, |ui| {
                ui.label(RichText::new("SFTP 文件浏览").strong());
                ui.separator();

                let Some(tab_id) = active_id else {
                    ui.label("暂无活动会话。");
                    return;
                };
                let Some(tab) = self.tabs.get_mut(&tab_id) else {
                    return;
                };
                if tab.protocol != Protocol::Ssh {
                    ui.label("当前会话为非 SSH 协议，无需 SFTP。");
                    return;
                }

                let ssh_connected = tab.state == ConnectionState::Connected;
                let cwd = tab.engine.current_cwd().map(|s| s.to_string());
                let mut trigger_connect = false;

                tab.sftp.show(
                    ui,
                    self.rt.handle(),
                    ssh_connected,
                    cwd.as_deref(),
                    &mut trigger_connect,
                    wake,
                );

                if trigger_connect {
                    if let Some(transport) = &tab.transport {
                        transport.request_sftp();
                    }
                }
            });
    }

    fn show_bottom_bars(&mut self, ui: &mut egui::Ui) {
        // Optional command input & broadcast bar.
        if self.show_broadcast_bar {
            egui::Panel::bottom("fosterm_broadcast_bar").show(ui, |ui| {
                ui.horizontal(|ui| {
                    ui.label(RichText::new("命令输入:").strong());
                    ui.checkbox(&mut self.broadcast_all_tabs, "广播到全部已连接终端");
                    let resp = ui.add(
                        egui::TextEdit::singleline(&mut self.broadcast_input)
                            .hint_text("输入命令后按 Enter 发送...")
                            .desired_width(ui.available_width() - 60.0),
                    );
                    let send_now = ui.button("发送").clicked()
                        || (resp.lost_focus() && ui.input(|i| i.key_pressed(egui::Key::Enter)));
                    if send_now && !self.broadcast_input.is_empty() {
                        let raw = format!("{}\r", self.broadcast_input);
                        let mut sent = 0usize;
                        if self.broadcast_all_tabs {
                            for tab in self.tabs.values() {
                                if tab.state == ConnectionState::Connected {
                                    if let Some(tr) = &tab.transport {
                                        tr.send_bytes(raw.as_bytes().to_vec());
                                        sent += 1;
                                    }
                                }
                            }
                        } else if let Some(aid) = &self.active_tab_id {
                            if let Some(tab) = self.tabs.get(aid) {
                                if tab.state == ConnectionState::Connected {
                                    if let Some(tr) = &tab.transport {
                                        tr.send_bytes(raw.as_bytes().to_vec());
                                        sent = 1;
                                    }
                                }
                            }
                        }
                        if sent > 0 {
                            if self.settings.autocomplete_enabled {
                                let _ = self.storage.record_command_history(&self.broadcast_input);
                            }
                            self.broadcast_input.clear();
                            self.toast_msg = Some(format!("已发送到 {sent} 个终端"));
                        } else {
                            self.toast_msg = Some("没有可用的已连接终端，输入已保留".into());
                        }
                    }
                });
            });
        }

        // Quick Command Bar (with per-session remembered group & overflow dropdown).
        if self.settings.show_quick_cmd_bar {
            egui::Panel::bottom("fosterm_quick_cmd_bar").show(ui, |ui| {
                let groups = self.quick_command_groups();
                if !groups.contains(&self.active_quick_group) {
                    self.active_quick_group = groups
                        .first()
                        .cloned()
                        .unwrap_or_else(|| "Default".to_string());
                }

                let mut newly_selected_group: Option<String> = None;
                let mut cmd_to_run: Option<QuickCommand> = None;
                let mut cmd_to_delete: Option<String> = None;

                ui.horizontal(|ui| {
                    egui::ComboBox::from_id_salt("quick_cmd_group_combo")
                        .selected_text(&self.active_quick_group)
                        .width(110.0)
                        .show_ui(ui, |ui| {
                            for g in &groups {
                                if ui
                                    .selectable_label(self.active_quick_group == *g, g)
                                    .clicked()
                                {
                                    newly_selected_group = Some(g.clone());
                                }
                            }
                        });

                    if ui.small_button("+").on_hover_text("添加快捷命令").clicked() {
                        self.quick_cmd_editor = Some(QuickCmdEditorModal {
                            cmd: QuickCommand::new(&self.active_quick_group, "", ""),
                            is_new: true,
                        });
                    }

                    ui.separator();

                    let group_cmds: Vec<QuickCommand> = self
                        .quick_commands
                        .iter()
                        .filter(|c| c.group == self.active_quick_group)
                        .cloned()
                        .collect();

                    let btn_w = self.settings.quick_cmd_button_width;
                    let mut overflow: Vec<QuickCommand> = Vec::new();
                    let reserved_for_overflow = 36.0;

                    for c in &group_cmds {
                        let needed = if btn_w > 0 {
                            btn_w as f32 + 6.0
                        } else {
                            (c.label.chars().count() as f32 * 9.0 + 20.0).clamp(48.0, 160.0)
                        };
                        if ui.available_width() - reserved_for_overflow < needed {
                            overflow.push(c.clone());
                            continue;
                        }
                        let btn = if btn_w > 0 {
                            egui::Button::new(&c.label).min_size(Vec2::new(btn_w as f32, 22.0))
                        } else {
                            egui::Button::new(&c.label)
                        };
                        let resp = ui.add(btn).on_hover_text(&c.command);
                        if resp.clicked() {
                            cmd_to_run = Some(c.clone());
                        }
                        resp.context_menu(|ui| {
                            if ui.button("删除").clicked() {
                                cmd_to_delete = Some(c.id.clone());
                                ui.close();
                            }
                        });
                    }

                    if !overflow.is_empty() {
                        ui.menu_button(format!("» ({})", overflow.len()), |ui| {
                            for c in overflow {
                                if ui.button(&c.label).on_hover_text(&c.command).clicked() {
                                    cmd_to_run = Some(c);
                                    ui.close();
                                }
                            }
                        });
                    }
                });

                if let Some(g) = newly_selected_group {
                    self.set_active_quick_group_for_current_tab(g);
                }
                if let Some(c) = cmd_to_run {
                    self.execute_quick_command(&c);
                }
                if let Some(id) = cmd_to_delete {
                    let _ = self.storage.delete_quick_command(&id);
                    self.quick_commands = self.storage.list_quick_commands().unwrap_or_default();
                }
            });
        }

        // Status bar.
        egui::Panel::bottom("fosterm_status_bar").show(ui, |ui| {
            ui.horizontal(|ui| {
                ui.label(RichText::new("FOSTerm Rust v0.2.0").strong().small());
                ui.separator();
                if let Some(aid) = &self.active_tab_id {
                    if let Some(tab) = self.tabs.get(aid) {
                        ui.label(
                            RichText::new(format!(
                                "[{}] {}  |  $TERM={}  |  {}×{}  |  {}",
                                tab.protocol.label(),
                                tab.title,
                                tab.term_type,
                                tab.engine.cols(),
                                tab.engine.rows(),
                                tab.status_text
                            ))
                            .small(),
                        );
                        if let Some(cwd) = tab.engine.current_cwd() {
                            ui.separator();
                            ui.label(RichText::new(format!("CWD: {cwd}")).small());
                        }
                    }
                }
            });
        });
    }

    fn open_session_editor(&mut self, session: SessionConfig, is_new: bool) {
        let plain_password = session
            .encrypted_password
            .as_deref()
            .and_then(|ct| unprotect_secret(ct).ok())
            .unwrap_or_default();
        let plain_passphrase = session
            .encrypted_passphrase
            .as_deref()
            .and_then(|ct| unprotect_secret(ct).ok())
            .unwrap_or_default();
        self.session_editor = Some(SessionEditorModal {
            session,
            plain_password,
            plain_passphrase,
            is_new,
            available_ports: list_serial_ports(),
            error: None,
        });
    }

    fn show_modals(&mut self, ctx: &egui::Context) {
        // Session Editor Modal.
        if let Some(mut editor) = self.session_editor.take() {
            let mut open = true;
            let mut saved = false;
            egui::Window::new(if editor.is_new { "新建会话" } else { "编辑会话" })
                .collapsible(false)
                .resizable(false)
                .default_width(420.0)
                .show(ctx, |ui| {
                    egui::Grid::new("session_editor_grid")
                        .num_columns(2)
                        .spacing([10.0, 6.0])
                        .show(ui, |ui| {
                            ui.label("协议:");
                            ui.horizontal(|ui| {
                                ui.selectable_value(&mut editor.session.protocol, Protocol::Ssh, "SSH");
                                ui.selectable_value(&mut editor.session.protocol, Protocol::Serial, "串口");
                                ui.selectable_value(&mut editor.session.protocol, Protocol::LocalShell, "本地终端");
                            });
                            ui.end_row();

                            ui.label("名称:");
                            ui.text_edit_singleline(&mut editor.session.name);
                            ui.end_row();

                            ui.label("分组:");
                            ui.text_edit_singleline(&mut editor.session.group);
                            ui.end_row();

                            match editor.session.protocol {
                                Protocol::Ssh => {
                                    ui.label("主机:");
                                    ui.text_edit_singleline(&mut editor.session.host);
                                    ui.end_row();

                                    ui.label("端口:");
                                    ui.add(egui::DragValue::new(&mut editor.session.port).range(1..=65535));
                                    ui.end_row();

                                    ui.label("用户名:");
                                    ui.text_edit_singleline(&mut editor.session.username);
                                    ui.end_row();

                                    ui.label("认证方式:");
                                    ui.horizontal(|ui| {
                                        ui.selectable_value(&mut editor.session.auth_method, AuthMethod::Password, "密码");
                                        ui.selectable_value(&mut editor.session.auth_method, AuthMethod::PrivateKey, "私钥");
                                    });
                                    ui.end_row();

                                    if editor.session.auth_method == AuthMethod::Password {
                                        ui.label("密码:");
                                        ui.add(egui::TextEdit::singleline(&mut editor.plain_password).password(true));
                                        ui.end_row();
                                    } else {
                                        ui.label("私钥文件:");
                                        ui.horizontal(|ui| {
                                            let path_ref = editor
                                                .session
                                                .private_key_path
                                                .get_or_insert_with(String::new);
                                            ui.text_edit_singleline(path_ref);
                                            if ui.small_button("浏览...").clicked() {
                                                if let Some(p) = rfd::FileDialog::new().pick_file() {
                                                    *path_ref = p.display().to_string();
                                                }
                                            }
                                        });
                                        ui.end_row();

                                        ui.label("私钥口令:");
                                        ui.add(egui::TextEdit::singleline(&mut editor.plain_passphrase).password(true));
                                        ui.end_row();
                                    }
                                }
                                Protocol::Serial => {
                                    ui.label("串口:");
                                    ui.horizontal(|ui| {
                                        egui::ComboBox::from_id_salt("serial_port_combo")
                                            .selected_text(if editor.session.serial.port_name.is_empty() {
                                                "选择 COM 口"
                                            } else {
                                                &editor.session.serial.port_name
                                            })
                                            .show_ui(ui, |ui| {
                                                for p in &editor.available_ports {
                                                    let label = format!("{} ({})", p.port_name, p.description);
                                                    ui.selectable_value(
                                                        &mut editor.session.serial.port_name,
                                                        p.port_name.clone(),
                                                        label,
                                                    );
                                                }
                                            });
                                        if ui.small_button("刷新").clicked() {
                                            editor.available_ports = list_serial_ports();
                                        }
                                    });
                                    ui.end_row();

                                    ui.label("波特率:");
                                    egui::ComboBox::from_id_salt("serial_baud_combo")
                                        .selected_text(editor.session.serial.baud_rate.to_string())
                                        .show_ui(ui, |ui| {
                                            for b in [9600u32, 19200, 38400, 57600, 115200, 230400, 460800, 921600] {
                                                ui.selectable_value(&mut editor.session.serial.baud_rate, b, b.to_string());
                                            }
                                        });
                                    ui.end_row();

                                    ui.label("校验/流控:");
                                    ui.horizontal(|ui| {
                                        egui::ComboBox::from_id_salt("serial_parity_combo")
                                            .selected_text(format!("{:?}", editor.session.serial.parity))
                                            .width(70.0)
                                            .show_ui(ui, |ui| {
                                                ui.selectable_value(&mut editor.session.serial.parity, SerialParity::None, "None");
                                                ui.selectable_value(&mut editor.session.serial.parity, SerialParity::Odd, "Odd");
                                                ui.selectable_value(&mut editor.session.serial.parity, SerialParity::Even, "Even");
                                            });
                                        egui::ComboBox::from_id_salt("serial_flow_combo")
                                            .selected_text(format!("{:?}", editor.session.serial.flow_control))
                                            .width(90.0)
                                            .show_ui(ui, |ui| {
                                                ui.selectable_value(&mut editor.session.serial.flow_control, SerialFlowControl::None, "None");
                                                ui.selectable_value(&mut editor.session.serial.flow_control, SerialFlowControl::Hardware, "RTS/CTS");
                                                ui.selectable_value(&mut editor.session.serial.flow_control, SerialFlowControl::Software, "XON/XOFF");
                                            });
                                    });
                                    ui.end_row();
                                }
                                Protocol::LocalShell => {
                                    ui.label("Shell 程序:");
                                    ui.text_edit_singleline(&mut editor.session.local_shell.program);
                                    ui.end_row();
                                }
                            }

                            ui.label("终端类型 ($TERM):");
                            egui::ComboBox::from_id_salt("session_term_type_combo")
                                .selected_text(&editor.session.term_type)
                                .show_ui(ui, |ui| {
                                    for &t in SUPPORTED_TERM_TYPES {
                                        ui.selectable_value(
                                            &mut editor.session.term_type,
                                            t.to_string(),
                                            t,
                                        );
                                    }
                                });
                            ui.end_row();
                        });

                    if let Some(err) = &editor.error {
                        ui.colored_label(Color32::from_rgb(244, 71, 71), err);
                    }
                    ui.separator();
                    ui.horizontal(|ui| {
                        if ui.button("保存").clicked() {
                            if editor.session.name.trim().is_empty() {
                                editor.error = Some("会话名称不能为空".into());
                            } else {
                                editor.session.encrypted_password = if editor.plain_password.is_empty() {
                                    None
                                } else {
                                    protect_secret(&editor.plain_password).ok()
                                };
                                editor.session.encrypted_passphrase = if editor.plain_passphrase.is_empty() {
                                    None
                                } else {
                                    protect_secret(&editor.plain_passphrase).ok()
                                };
                                match self.storage.upsert_session(&editor.session) {
                                    Ok(()) => {
                                        self.sessions = self.storage.list_sessions().unwrap_or_default();
                                        saved = true;
                                        open = false;
                                    }
                                    Err(e) => {
                                        editor.error = Some(e.to_string());
                                    }
                                }
                            }
                        }
                        if ui.button("取消").clicked() {
                            open = false;
                        }
                    });
                });
            if open && !saved {
                self.session_editor = Some(editor);
            }
        }

        // Quick Command Editor Modal.
        if let Some(mut modal) = self.quick_cmd_editor.take() {
            let mut open = true;
            egui::Window::new(if modal.is_new { "添加快捷命令" } else { "编辑快捷命令" })
                .collapsible(false)
                .default_width(380.0)
                .show(ctx, |ui| {
                    ui.horizontal(|ui| {
                        ui.label("分组:");
                        ui.text_edit_singleline(&mut modal.cmd.group);
                    });
                    ui.horizontal(|ui| {
                        ui.label("名称:");
                        ui.text_edit_singleline(&mut modal.cmd.label);
                    });
                    ui.label("命令内容（支持 @delay 秒数 或 SecureCRT \\r / \\p）：");
                    ui.add(
                        egui::TextEdit::multiline(&mut modal.cmd.command)
                            .desired_rows(4)
                            .desired_width(f32::INFINITY),
                    );
                    ui.horizontal(|ui| {
                        ui.checkbox(&mut modal.cmd.auto_enter, "自动回车");
                        ui.checkbox(&mut modal.cmd.parse_escapes, "解析转义");
                        ui.checkbox(&mut modal.cmd.securecrt_mode, "SecureCRT 模式");
                    });
                    ui.separator();
                    ui.horizontal(|ui| {
                        if ui.button("保存").clicked()
                            && !modal.cmd.label.trim().is_empty()
                            && !modal.cmd.command.is_empty()
                        {
                            let _ = self.storage.upsert_quick_command(&modal.cmd);
                            self.quick_commands = self.storage.list_quick_commands().unwrap_or_default();
                            open = false;
                        }
                        if ui.button("取消").clicked() {
                            open = false;
                        }
                    });
                });
            if open {
                self.quick_cmd_editor = Some(modal);
            }
        }

        // System Options Modal.
        if self.show_settings {
            let mut open = true;
            egui::Window::new("系统选项")
                .collapsible(false)
                .default_width(420.0)
                .show(ctx, |ui| {
                    egui::Grid::new("settings_grid")
                        .num_columns(2)
                        .spacing([12.0, 6.0])
                        .show(ui, |ui| {
                            ui.label("界面主题:");
                            ui.horizontal(|ui| {
                                ui.selectable_value(&mut self.settings_draft.theme, AppTheme::Dark, "深色 Dark");
                                ui.selectable_value(&mut self.settings_draft.theme, AppTheme::Obsidian, "曜石 Obsidian");
                                ui.selectable_value(&mut self.settings_draft.theme, AppTheme::Light, "浅色 Light");
                            });
                            ui.end_row();

                            ui.label("终端字号:");
                            ui.add(egui::Slider::new(&mut self.settings_draft.font_size, 10.0..=26.0));
                            ui.end_row();

                            ui.label("默认终端类型 ($TERM):");
                            egui::ComboBox::from_id_salt("default_term_type_combo")
                                .selected_text(&self.settings_draft.default_term_type)
                                .show_ui(ui, |ui| {
                                    for &t in SUPPORTED_TERM_TYPES {
                                        ui.selectable_value(
                                            &mut self.settings_draft.default_term_type,
                                            t.to_string(),
                                            t,
                                        );
                                    }
                                });
                            ui.end_row();

                            ui.label("快捷按钮宽度 (0=自适应):");
                            ui.add(egui::Slider::new(&mut self.settings_draft.quick_cmd_button_width, 0..=220).suffix(" px"));
                            ui.end_row();

                            ui.label("SSH 保活间隔 (秒):");
                            ui.add(egui::Slider::new(&mut self.settings_draft.ssh_keepalive_secs, 0..=120).suffix(" s"));
                            ui.end_row();

                            ui.label("功能开关:");
                            ui.vertical(|ui| {
                                ui.checkbox(&mut self.settings_draft.auto_connect_sftp, "SSH 连上后自动连接 SFTP");
                                ui.checkbox(&mut self.settings_draft.output_highlight_enabled, "终端输出语义高亮（IP/MAC/告警）");
                                ui.checkbox(&mut self.settings_draft.autocomplete_enabled, "记录命令历史与自动补全");
                            });
                            ui.end_row();
                        });

                    ui.separator();
                    ui.horizontal(|ui| {
                        if ui.button("应用并保存").clicked() {
                            self.settings = self.settings_draft.clone();
                            let _ = self.storage.save_settings(&self.settings);
                            apply_theme(ctx, self.settings.theme);
                            self.toast_msg = Some("系统选项已保存".into());
                            open = false;
                        }
                        if ui.button("取消").clicked() {
                            open = false;
                        }
                    });
                });
            self.show_settings = open;
        }
    }
}

struct FostermTabViewer<'a> {
    tabs: &'a mut HashMap<String, TerminalTab>,
    active_tab_id: &'a mut Option<String>,
    settings: &'a AppSettings,
    storage: &'a Storage,
    closed_tabs: Vec<String>,
    switched_quick_group: Option<String>,
}

impl TabViewer for FostermTabViewer<'_> {
    type Tab = String;

    fn id(&mut self, tab_id: &mut Self::Tab) -> egui::Id {
        egui::Id::unique(tab_id.as_str())
    }

    fn title(&mut self, tab_id: &mut Self::Tab) -> egui::WidgetText {
        if let Some(tab) = self.tabs.get(tab_id) {
            let dot = match tab.state {
                ConnectionState::Connected => "● ",
                ConnectionState::Connecting => "◐ ",
                ConnectionState::Disconnected => "○ ",
            };
            let color = match tab.state {
                ConnectionState::Connected => Color32::from_rgb(78, 201, 176),
                ConnectionState::Connecting => Color32::from_rgb(229, 192, 123),
                ConnectionState::Disconnected => Color32::from_rgb(244, 71, 71),
            };
            let mut job = egui::text::LayoutJob::default();
            job.append(
                dot,
                0.0,
                egui::TextFormat::simple(egui::FontId::proportional(11.0), color),
            );
            job.append(
                &tab.title,
                0.0,
                egui::TextFormat::simple(egui::FontId::proportional(12.5), Color32::from_rgb(220, 220, 220)),
            );
            job.into()
        } else {
            "Tab".into()
        }
    }

    fn ui(&mut self, ui: &mut egui::Ui, tab_id: &mut Self::Tab) {
        let is_active = self.active_tab_id.as_deref() == Some(tab_id.as_str());
        if ui.rect_contains_pointer(ui.max_rect()) && ui.input(|i| i.pointer.any_pressed()) {
            if !is_active {
                *self.active_tab_id = Some(tab_id.clone());
                if let Some(tab) = self.tabs.get(tab_id) {
                    if let Some(g) = &tab.quick_cmd_group {
                        self.switched_quick_group = Some(g.clone());
                    }
                }
            }
        }

        let Some(tab) = self.tabs.get_mut(tab_id) else {
            return;
        };

        let action = show_terminal_canvas(
            ui,
            &mut tab.engine,
            self.settings.font_size,
            self.settings.output_highlight_enabled,
            is_active,
            &mut tab.input_line_buf,
        );

        if let Some((cols, rows)) = action.resized {
            if let Some(tr) = &tab.transport {
                tr.resize(cols, rows);
            }
        }
        if !action.bytes_to_send.is_empty() {
            if let Some(tr) = &tab.transport {
                tr.send_bytes(action.bytes_to_send);
            }
        }
        if let Some(cmd) = action.submitted_command {
            if self.settings.autocomplete_enabled {
                let _ = self.storage.record_command_history(&cmd);
            }
        }
    }

    fn on_close(&mut self, tab_id: &mut Self::Tab) -> egui_dock::tab_viewer::OnCloseResponse {
        self.closed_tabs.push(tab_id.clone());
        egui_dock::tab_viewer::OnCloseResponse::Close
    }
}

impl eframe::App for FostermApp {
    fn ui(&mut self, ui: &mut egui::Ui, _frame: &mut eframe::Frame) {
        let ctx = ui.ctx().clone();
        self.poll_all_transports(&ctx);

        self.show_top_bar(ui, &ctx);
        self.show_bottom_bars(ui);
        self.show_session_sidebar(ui, &ctx);
        self.show_sftp_sidebar(ui, &ctx);

        // Track focused tab from DockState.
        if let Some((_, focused_id)) = self.dock_state.find_active_focused() {
            if self.active_tab_id.as_deref() != Some(focused_id.as_str()) {
                let new_id = focused_id.clone();
                self.active_tab_id = Some(new_id.clone());
                if let Some(tab) = self.tabs.get(&new_id) {
                    if let Some(g) = &tab.quick_cmd_group {
                        self.active_quick_group = g.clone();
                    }
                }
            }
        }

        let d_style = dock_style(ui, self.settings.theme);
        let mut viewer = FostermTabViewer {
            tabs: &mut self.tabs,
            active_tab_id: &mut self.active_tab_id,
            settings: &self.settings,
            storage: &self.storage,
            closed_tabs: Vec::new(),
            switched_quick_group: None,
        };

        egui::CentralPanel::default()
            .frame(egui::Frame::NONE)
            .show(ui, |ui| {
                DockArea::new(&mut self.dock_state)
                    .style(d_style)
                    .show_inside(ui, &mut viewer);
            });

        let FostermTabViewer {
            closed_tabs: closed,
            switched_quick_group: switched_g,
            ..
        } = viewer;

        if let Some(g) = switched_g {
            self.active_quick_group = g;
        }
        for cid in closed {
            if let Some(tab) = self.tabs.remove(&cid) {
                if let Some(tr) = tab.transport {
                    tr.close();
                }
            }
            if self.active_tab_id.as_deref() == Some(cid.as_str()) {
                self.active_tab_id = self.tabs.keys().next().cloned();
            }
        }

        self.show_modals(&ctx);
    }
}
