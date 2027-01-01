use crate::app::*;
use crate::split_layout::SplitNode;

impl MainApp {
    pub(in crate::app) fn open_session(&mut self, session: &SessionConfig, override_password: Option<String>) {
        self.open_session_at(session, override_password, self.workspaces.len());
    }

    fn open_session_at(
        &mut self,
        session: &SessionConfig,
        override_password: Option<String>,
        insert_idx: usize,
    ) {
        match session.protocol {
            Protocol::Sftp => {
                self.open_standalone_sftp_tab(session);
                return;
            }
            Protocol::Vnc => {
                match launch_vnc_session(session) {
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

    /// Open a dedicated standalone SFTP tab for an SSH/SFTP session (Task 4.1).
    pub(in crate::app) fn open_standalone_sftp_tab(&mut self, session: &SessionConfig) {
        if !session.protocol.is_ssh_family() {
            self.toast_msg = "独立 SFTP 标签仅支持 SSH / SFTP 会话".to_string();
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

    pub(in crate::app) fn show_tab_context_menu(&mut self, idx: usize) {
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
            append_menu_item(pop, IDM_TAB_FLOAT, "浮动当前窗格（关闭浮窗可停靠）");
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
                IDM_TAB_FLOAT => self.float_pane_to_new_window(focused_pid),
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

    pub(in crate::app) fn activate_tab(&mut self, idx: usize) {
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
    pub(in crate::app) fn close_tab(&mut self, idx: usize) -> bool {
        let Some(ws) = self.workspaces.get(idx).cloned() else {
            return false;
        };
        let pane_ids = ws.pane_ids();
        for &pid in &pane_ids {
            if self.pane_by_id(pid).map(|p| p.sftp.is_scanning() || p.sftp.queue.has_active_work() || p.sftp.queue.failed_count() > 0).unwrap_or(false) {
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

    pub(in crate::app) fn reorder_tab(&mut self, from: usize, to: usize) {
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

    pub(in crate::app) fn sync_tab_strip(&self) {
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

    pub(in crate::app) fn capture_workspace_snapshot(&self) -> fosterm_core::WorkspaceSnapshot {
        let mut tabs = Vec::with_capacity(self.workspaces.len());
        for ws in &self.workspaces {
            let leaf_ids = ws.pane_ids();
            let focused_leaf_index = leaf_ids
                .iter()
                .position(|&id| id == ws.focused_pane)
                .unwrap_or(0);
            if let Some(root) = self.serialize_split_node(&ws.root) {
                tabs.push(fosterm_core::RestorableTab {
                    root,
                    focused_leaf_index,
                });
            }
        }
        fosterm_core::WorkspaceSnapshot {
            tabs,
            active_tab: self.active_tab,
        }
    }

    fn serialize_split_node(&self, node: &SplitNode) -> Option<fosterm_core::RestorableSplitNode> {
        match node {
            SplitNode::Leaf(pid) => {
                let p = self.pane_by_id(*pid)?;
                Some(fosterm_core::RestorableSplitNode::Leaf(
                    fosterm_core::RestorablePane {
                        serial: (p.protocol == Protocol::Serial).then(|| p.launch_config.serial.clone()),
                        shell: (p.protocol == Protocol::LocalShell).then(|| shell_kind(&p.launch_config.local_shell)),
                        working_dir: (p.protocol == Protocol::LocalShell)
                            .then(|| p.launch_config.local_shell.working_dir.clone()).flatten(),
                        jump_session_id: p.launch_config.jump_session_id.clone(),
                        session_id: p.session_id.clone(),
                        protocol: p.protocol,
                        title: p.title.clone(),
                        host: p.launch_config.host.clone(),
                        port: p.launch_config.port,
                        username: p.launch_config.username.clone(),
                        term_type: p.launch_config.term_type.clone(),
                        encoding: p.launch_config.encoding.clone(),
                        sftp_only_tab: p.sftp_only_tab,
                        quick_cmd_group: p
                            .quick_cmd_group
                            .clone()
                            .or_else(|| p.launch_config.quick_cmd_group.clone()),
                    },
                ))
            }
            SplitNode::Split {
                orientation,
                ratio,
                first,
                second,
            } => {
                let f = self.serialize_split_node(first)?;
                let s = self.serialize_split_node(second)?;
                Some(fosterm_core::RestorableSplitNode::Split {
                    vertical: *orientation == SplitOrientation::Vertical,
                    ratio: *ratio,
                    first: Box::new(f),
                    second: Box::new(s),
                })
            }
        }
    }

    pub(in crate::app) fn save_workspace_snapshot(&self) {
        if self.storage.is_temporary() {
            return;
        }
        let snap = self.capture_workspace_snapshot();
        let _ = self.storage.save_workspace_snapshot(&snap);
    }

    /// Restore CLI-targeted session or persisted workspace tabs & split layout on startup.
    /// Never replays commands or sensitive inputs; failed connections stay open for one-click retry.
    pub(in crate::app) fn restore_startup_workspace(&mut self) -> bool {
        let args: Vec<String> = std::env::args().collect();
        if let Some(pos) = args.iter().position(|a| a == "--open-session") {
            if let Some(sid) = args.get(pos + 1) {
                if let Some(sess) = self.sessions.iter().find(|s| &s.id == sid).cloned() {
                    self.open_session(&sess, None);
                    return true;
                }
            }
        }
        if let Some(pos) = args.iter().position(|a| a == "--quick-connect") {
            if let Some(target) = args.get(pos + 1) {
                if let Ok(parsed) = parse_quick_connect_checked(target) {
                    if parsed.protocol == Protocol::Ssh {
                        let s = SessionConfig::new_ssh(
                            format!("{}@{}", parsed.username, parsed.host),
                            parsed.host,
                            parsed.port,
                            parsed.username,
                        );
                        self.open_session(&s, None);
                        return true;
                    }
                }
            }
        }
        if args.iter().any(|a| a == "--open-local") {
            let s = SessionConfig::new_local("Local PowerShell");
            self.open_session(&s, None);
            return true;
        }

        if self.storage.is_temporary() {
            return false;
        }
        let Ok(snap) = self.storage.load_workspace_snapshot() else {
            return false;
        };
        if snap.tabs.is_empty() {
            return false;
        }

        let rc = self.center_canvas_rc;
        for tab in &snap.tabs {
            let mut created_leaves = Vec::new();
            let root = self.materialize_restorable_node(&tab.root, rc, &mut created_leaves);
            if let Some(root_node) = root {
                let focused = created_leaves
                    .get(tab.focused_leaf_index)
                    .copied()
                    .unwrap_or_else(|| root_node.first_pane());
                let mut ws = TabWorkspace::new(focused);
                ws.root = root_node;
                ws.focused_pane = focused;
                self.workspaces.push(ws);
            }
        }
        if self.workspaces.is_empty() {
            return false;
        }
        let target_tab = snap.active_tab.min(self.workspaces.len() - 1);
        self.activate_tab(target_tab);
        true
    }

    fn materialize_restorable_node(
        &mut self,
        node: &fosterm_core::RestorableSplitNode,
        rc: RECT,
        leaves_out: &mut Vec<PaneId>,
    ) -> Option<SplitNode> {
        match node {
            fosterm_core::RestorableSplitNode::Leaf(rp) => {
                let cfg = resolve_restorable_pane_config(rp, &self.sessions);
                let pid = self.create_pane(&cfg, None, rc, rp.sftp_only_tab);
                leaves_out.push(pid);
                Some(SplitNode::Leaf(pid))
            }
            fosterm_core::RestorableSplitNode::Split {
                vertical,
                ratio,
                first,
                second,
            } => {
                let f = self.materialize_restorable_node(first, rc, leaves_out);
                let s = self.materialize_restorable_node(second, rc, leaves_out);
                match (f, s) {
                    (Some(fn1), Some(sn1)) => Some(SplitNode::Split {
                        orientation: if *vertical {
                            SplitOrientation::Vertical
                        } else {
                            SplitOrientation::Horizontal
                        },
                        ratio: ratio.clamp(0.15, 0.85),
                        first: Box::new(fn1),
                        second: Box::new(sn1),
                    }),
                    (Some(only), None) | (None, Some(only)) => Some(only),
                    (None, None) => None,
                }
            }
        }
    }
}

// Persist a shell selector only. Never serialize or replay arbitrary arguments
// such as PowerShell -Command, cmd /c, or a command following the WSL distro.
fn shell_kind(shell: &fosterm_core::LocalShellConfig) -> LocalShellKind {
    let name = std::path::Path::new(&shell.program).file_stem()
        .and_then(|s| s.to_str()).unwrap_or_default().to_ascii_lowercase();
    match name.as_str() {
        "cmd" => LocalShellKind::Cmd,
        "pwsh" => LocalShellKind::Pwsh,
        "bash" => LocalShellKind::GitBash,
        "wsl" => {
            let distro = shell.args.windows(2)
                .find(|args| matches!(args[0].as_str(), "-d" | "--distribution"))
                .map(|args| args[1].clone());
            LocalShellKind::Wsl(distro)
        }
        _ => LocalShellKind::PowerShell,
    }
}

fn restore_shell(kind: LocalShellKind, working_dir: Option<String>) -> fosterm_core::LocalShellConfig {
    use fosterm_core::LocalShellConfig;
    let (program, args) = match kind {
        LocalShellKind::Wsl(distro) => ("wsl.exe", distro.map(|d| vec!["-d".into(), d]).unwrap_or_default()),
        LocalShellKind::PowerShell => ("powershell.exe", vec![]),
        LocalShellKind::Cmd => ("cmd.exe", vec![]),
        LocalShellKind::Pwsh => ("pwsh.exe", vec![]),
        LocalShellKind::GitBash => {
            if let Ok(mut shell) = crate::shells::resolve_local_shell(&kind) {
                shell.working_dir = working_dir;
                return shell;
            }
            ("bash.exe", vec!["--login".into(), "-i".into()])
        }
    };
    LocalShellConfig { program: program.into(), args, working_dir }
}

/// Resolve a `RestorablePane` into a clean `SessionConfig` (preferring the live saved session by
/// stable `session_id`, falling back to sanitized metadata if deleted; never replaying commands).
pub(crate) fn resolve_restorable_pane_config(
    rp: &fosterm_core::RestorablePane,
    saved_sessions: &[SessionConfig],
) -> SessionConfig {
    if let Some(sid) = rp.session_id.as_deref() {
        if let Some(found) = saved_sessions.iter().find(|s| s.id == sid) {
            let mut cfg = found.clone();
            if cfg.protocol == Protocol::LocalShell {
                cfg.local_shell = restore_shell(shell_kind(&cfg.local_shell), cfg.local_shell.working_dir);
            }
            return cfg;
        }
    }
    let mut cfg = match rp.protocol {
        Protocol::Ssh => SessionConfig::new_ssh(&rp.title, &rp.host, rp.port, &rp.username),
        Protocol::Sftp => SessionConfig::new_sftp(&rp.title, &rp.host, rp.port, &rp.username),
        Protocol::Telnet => SessionConfig::new_telnet(&rp.title, &rp.host, rp.port),
        Protocol::RLogin => SessionConfig::new_rlogin(&rp.title, &rp.host, rp.port, &rp.username),
        Protocol::Serial => SessionConfig::new_serial(&rp.title, &rp.host, 115200),
        Protocol::Rdp => SessionConfig::new_rdp(&rp.title, &rp.host, rp.port, &rp.username),
        Protocol::Vnc => SessionConfig::new_vnc(&rp.title, &rp.host, rp.port),
        Protocol::Web => SessionConfig::new_web(&rp.title, &rp.host),
        Protocol::LocalShell => SessionConfig::new_local(&rp.title),
    };
    if let Some(serial) = &rp.serial {
        cfg.serial = serial.clone();
    }
    if let Some(kind) = &rp.shell {
        cfg.local_shell = restore_shell(kind.clone(), rp.working_dir.clone());
    }
    cfg.jump_session_id = rp.jump_session_id.clone();
    cfg.term_type = rp.term_type.clone();
    cfg.encoding = if rp.encoding.trim().is_empty() {
        "UTF-8".to_string()
    } else {
        rp.encoding.clone()
    };
    cfg.quick_cmd_group = rp.quick_cmd_group.clone();
    cfg
}

#[cfg(test)]
mod tests {
    use super::*;
    use fosterm_core::{RestorablePane, RestorableSplitNode, RestorableTab, WorkspaceSnapshot};

    #[test]
    fn m13_workspace_snapshot_roundtrips_order_split_tree_active_tab_and_never_stores_secrets() {
        let tmp_db =
            std::env::temp_dir().join(format!("fosterm_m13_{}.db", Uuid::new_v4().simple()));
        let mut s1 = SessionConfig::new_ssh("Prod-Web", "10.0.0.10", 2222, "ops");
        s1.encrypted_password = Some("ENC_SECRET_SHOULD_NEVER_BE_IN_WORKSPACE_SNAPSHOT".into());
        let s2 = SessionConfig::new_local("Local-Shell");

        let snap = WorkspaceSnapshot {
            tabs: vec![
                RestorableTab {
                    root: RestorableSplitNode::Split {
                        vertical: true,
                        ratio: 0.35,
                        first: Box::new(RestorableSplitNode::Leaf(RestorablePane {
                            serial: None,
                            shell: None,
                            working_dir: None,
                            jump_session_id: None,
                            session_id: Some(s1.id.clone()),
                            protocol: Protocol::Ssh,
                            title: s1.name.clone(),
                            host: s1.host.clone(),
                            port: s1.port,
                            username: s1.username.clone(),
                            term_type: String::new(),
                            encoding: "UTF-8".to_string(),
                            sftp_only_tab: false,
                            quick_cmd_group: Some("Prod".to_string()),
                        })),
                        second: Box::new(RestorableSplitNode::Leaf(RestorablePane {
                            serial: None,
                            shell: None,
                            working_dir: None,
                            jump_session_id: None,
                            session_id: None,
                            protocol: Protocol::LocalShell,
                            title: s2.name.clone(),
                            host: "localhost".to_string(),
                            port: 0,
                            username: String::new(),
                            term_type: String::new(),
                            encoding: "UTF-8".to_string(),
                            sftp_only_tab: false,
                            quick_cmd_group: None,
                        })),
                    },
                    focused_leaf_index: 1,
                },
                RestorableTab {
                    root: RestorableSplitNode::Leaf(RestorablePane {
                        serial: None,
                        shell: None,
                        working_dir: None,
                        jump_session_id: None,
                        session_id: Some("deleted-session-id".to_string()),
                        protocol: Protocol::Telnet,
                        title: "Old-Switch".to_string(),
                        host: "192.168.1.254".to_string(),
                        port: 23,
                        username: String::new(),
                        term_type: "vt100".to_string(),
                        encoding: "GBK".to_string(),
                        sftp_only_tab: false,
                        quick_cmd_group: None,
                    }),
                    focused_leaf_index: 0,
                },
            ],
            active_tab: 1,
        };

        let debug_repr = format!("{snap:?}");
        assert!(!debug_repr.contains("ENC_SECRET"));

        {
            let storage = Storage::open(&tmp_db).unwrap();
            storage.save_workspace_snapshot(&snap).unwrap();
        }
        // Verify raw SQLite bytes for workspace snapshot never contain secrets
        let raw_db_bytes = std::fs::read(&tmp_db).unwrap();
        assert!(!String::from_utf8_lossy(&raw_db_bytes).contains("ENC_SECRET"));

        {
            let storage = Storage::open(&tmp_db).unwrap();
            storage.upsert_session(&s1).unwrap();
        }
        {
            let reopened = Storage::open(&tmp_db).unwrap();
            let sessions = reopened.list_sessions().unwrap();
            let loaded = reopened.load_workspace_snapshot().unwrap();
            assert_eq!(loaded.tabs.len(), 2);
            assert_eq!(loaded.active_tab, 1);
            assert_eq!(loaded.tabs[0].focused_leaf_index, 1);

            // Deleted session falls back safely to sanitized metadata without crashing
            if let RestorableSplitNode::Leaf(ref rp) = loaded.tabs[1].root {
                let resolved = resolve_restorable_pane_config(rp, &sessions);
                assert_eq!(resolved.protocol, Protocol::Telnet);
                assert_eq!(resolved.host, "192.168.1.254");
                assert_eq!(resolved.term_type, "vt100");
                assert_eq!(resolved.encoding, "GBK");
            } else {
                panic!("expected Leaf");
            }
        }
        let _ = std::fs::remove_file(&tmp_db);
    }
}

#[test]
fn temporary_serial_and_wsl_restore_without_command_replay() {
    let mut rp = fosterm_core::RestorablePane {
        serial: Some(SessionConfig::new_serial("lab", "COM5", 9600).serial),
        shell: None, working_dir: None, jump_session_id: None, session_id: None,
        protocol: Protocol::Serial, title: "lab".into(), host: String::new(),
        port: 0, username: String::new(), term_type: String::new(), encoding: String::new(),
        sftp_only_tab: false, quick_cmd_group: None,
    };
    let cfg = resolve_restorable_pane_config(&rp, &[]);
    assert_eq!(cfg.serial.port_name, "COM5");
    assert_eq!(cfg.serial.baud_rate, 9600);
    let source = fosterm_core::LocalShellConfig {
        program: "wsl.exe".into(),
        args: vec!["-d".into(), "Ubuntu".into(), "--exec".into(), "private".into()],
        working_dir: Some("C:/work".into()),
    };
    rp.protocol = Protocol::LocalShell;
    rp.serial = None;
    rp.shell = Some(shell_kind(&source));
    rp.working_dir = source.working_dir;
    let shell = resolve_restorable_pane_config(&rp, &[]).local_shell;
    assert_eq!(shell.program, "wsl.exe");
    assert_eq!(shell.args, ["-d", "Ubuntu"]);
    assert_eq!(shell.working_dir.as_deref(), Some("C:/work"));
}
