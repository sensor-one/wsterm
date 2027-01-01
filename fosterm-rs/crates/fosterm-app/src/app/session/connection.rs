use crate::app::*;

impl MainApp {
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
            term_type: session.effective_term_type(&self.settings.default_term_type),
            keepalive_secs: self.settings.ssh_keepalive_secs,
            cols,
            rows,
            auto_open_sftp: force_auto_sftp || self.settings.auto_connect_sftp,
            jump_host,
            local_forwards: session.local_forwards.clone(),
        }
    }

    pub(in crate::app) fn ssh_connection_plan(
        &self,
        session: &SessionConfig,
        override_password: Option<String>,
        cols: u16,
        rows: u16,
        force_auto_sftp: bool,
    ) -> Result<SshConnectParams, String> {
        let route = session.ssh_route(&self.sessions)?;
        let mut jump_host = None;
        for gateway in route.into_iter().skip(1).rev() {
            jump_host = Some(Box::new(self.build_ssh_connect_params(
                gateway, None, cols, rows, false, jump_host,
            )));
        }
        let auto_sftp = force_auto_sftp || session.protocol == Protocol::Sftp;
        let params = self.build_ssh_connect_params(
            session, override_password, cols, rows, auto_sftp, jump_host,
        );
        Ok(params)
    }

    pub(in crate::app) fn spawn_transport_for_session(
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
        let term_type = session.effective_term_type(&self.settings.default_term_type);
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
            Protocol::Ssh | Protocol::Sftp => {
                let params = match self.ssh_connection_plan(
                    session, override_password, cols, rows, force_auto_sftp,
                ) {
                    Ok(params) => params,
                    Err(e) => return (None, None, TabStatus::Disconnected, e),
                };
                let via = if params.jump_host.is_some() { " (经跳板机)" } else { "" };
                let proto_tag = if session.protocol == Protocol::Sftp { "SFTP " } else { "" };
                let status_line = format!(
                    "正在连接 {proto_tag}{}@{}:{}{via}...",
                    params.username, params.host, params.port
                );
                let (h, rx) = spawn_ssh(self.rt.handle(), params, wake);
                (Some(h), Some(rx), TabStatus::Connecting, status_line)
            }
            Protocol::Vnc => (
                None,
                None,
                TabStatus::Disconnected,
                "外部 VNC 远程桌面会话".to_string(),
            ),
            Protocol::Rdp | Protocol::Web => (
                None,
                None,
                TabStatus::Disconnected,
                "外部远程桌面/Web 会话".to_string(),
            ),
        }
    }

    pub(in crate::app) fn handle_quick_connect(&mut self) {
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
            Protocol::Serial => SessionConfig::new_serial(
                &parsed.host,
                &parsed.host,
                parsed.serial_baud.unwrap_or(115200),
            ),
            Protocol::Telnet => {
                let label = format!("telnet://{}", parsed.host);
                SessionConfig::new_telnet(label, parsed.host, parsed.port)
            }
            Protocol::RLogin => {
                let label = format!("rlogin://{}@{}", parsed.username, parsed.host);
                SessionConfig::new_rlogin(label, parsed.host, parsed.port, parsed.username)
            }
            Protocol::Rdp => {
                let label = format!("rdp://{}", parsed.host);
                SessionConfig::new_rdp(label, parsed.host, parsed.port, parsed.username)
            }
            Protocol::Vnc => {
                let label = format!("vnc://{}", parsed.host);
                SessionConfig::new_vnc(label, parsed.host, parsed.port)
            }
            Protocol::Web => SessionConfig::new_web(&parsed.host, &parsed.host),
            Protocol::Sftp => {
                let label = format!("sftp://{}@{}", parsed.username, parsed.host);
                SessionConfig::new_sftp(label, parsed.host, parsed.port, parsed.username)
            }
            Protocol::Ssh => {
                let label = format!("{}@{}", parsed.username, parsed.host);
                SessionConfig::new_ssh(label, parsed.host, parsed.port, parsed.username)
            }
        };
        self.open_session(&sess, if pwd.is_empty() { None } else { Some(pwd) });
    }

    pub(in crate::app) fn save_pane_as_session(&mut self, pane_id: PaneId) {
        let Some(draft) = self.pane_by_id(pane_id).map(build_save_as_draft) else {
            return;
        };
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
                    p.quick_cmd_group = saved.quick_cmd_group.clone();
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

    pub(in crate::app) fn open_session_manager(&mut self) {
        use crate::dialogs::{show_session_manager_dialog, SessionManagerAction};
        loop {
            let Some(action) = show_session_manager_dialog(self.hinst, self.hwnd, &self.sessions)
            else {
                break;
            };
            match action {
                SessionManagerAction::Connect(sid) => {
                    if let Some(s) = self.sessions.iter().find(|x| x.id == sid).cloned() {
                        self.open_session(&s, None);
                    }
                    break;
                }
                SessionManagerAction::Edit(sid) => {
                    if let Some(orig) = self.sessions.iter().find(|x| x.id == sid).cloned() {
                        if let Some(saved) = show_session_editor_dialog(
                            self.hinst,
                            self.hwnd,
                            &orig,
                            false,
                            &self.sessions,
                        ) {
                            if let Err(e) = self.storage.upsert_session(&saved) {
                                self.toast_msg = format!("更新会话失败: {e}");
                            } else {
                                self.sessions = self.storage.list_sessions().unwrap_or_default();
                                self.refresh_session_tree();
                                self.toast_msg = format!("已更新会话「{}」", saved.name);
                            }
                            self.update_status_bar();
                        }
                    }
                }
                SessionManagerAction::Duplicate(sid) => {
                    if let Some(orig) = self.sessions.iter().find(|x| x.id == sid).cloned() {
                        let mut copy = orig.clone();
                        copy.id = Uuid::new_v4().to_string();
                        copy.name = format!("{} (副本)", orig.name);
                        let mut idx = 2usize;
                        while self.sessions.iter().any(|s| s.name == copy.name) {
                            copy.name = format!("{} (副本 {idx})", orig.name);
                            idx += 1;
                        }
                        if self.storage.upsert_session(&copy).is_ok() {
                            self.sessions = self.storage.list_sessions().unwrap_or_default();
                            self.refresh_session_tree();
                            self.toast_msg = format!("已复制会话「{}」", copy.name);
                            self.update_status_bar();
                        }
                    }
                }
                SessionManagerAction::BatchMoveGroup { ids, group } => {
                    match self.storage.batch_move_sessions_group(&ids, &group) {
                        Ok(n) => {
                            self.sessions = self.storage.list_sessions().unwrap_or_default();
                            self.refresh_session_tree();
                            self.toast_msg = format!("已将 {n} 个会话移动到分组「{group}」");
                        }
                        Err(e) => self.toast_msg = format!("批量移动分组失败: {e}"),
                    }
                    self.update_status_bar();
                }
                SessionManagerAction::BatchDelete(ids) => {
                    match self.storage.batch_delete_sessions(&ids) {
                        Ok((deleted, blocked)) => {
                            self.sessions = self.storage.list_sessions().unwrap_or_default();
                            let deleted_set: HashSet<String> = ids
                                .into_iter()
                                .filter(|id| !self.sessions.iter().any(|s| s.id == *id))
                                .collect();
                            for p in &mut self.panes {
                                if p.session_id
                                    .as_ref()
                                    .map(|sid| deleted_set.contains(sid))
                                    .unwrap_or(false)
                                {
                                    p.session_id = None;
                                }
                            }
                            self.refresh_session_tree();
                            self.toast_msg = if blocked.is_empty() {
                                format!("已批量删除 {deleted} 个会话")
                            } else {
                                format!(
                                    "已删除 {deleted} 个会话；{} 正作为跳板机使用已跳过",
                                    blocked.join("、")
                                )
                            };
                        }
                        Err(e) => self.toast_msg = format!("批量删除失败: {e}"),
                    }
                    self.update_status_bar();
                }
                SessionManagerAction::Reorder(ordered_ids) => {
                    if self.storage.reorder_sessions(&ordered_ids).is_ok() {
                        self.sessions = self.storage.list_sessions().unwrap_or_default();
                        self.refresh_session_tree();
                    }
                }
            }
        }
    }
}

/// Build a Save-As `SessionConfig` draft from a pane, preserving the pane's active quick-command
/// group even for temporary (quick-connect) sessions (M10.3 regression fix).
pub(crate) fn build_save_as_draft(pane: &TerminalPane) -> SessionConfig {
    let mut draft = pane.launch_config.clone();
    draft.id = Uuid::new_v4().to_string();
    draft.quick_cmd_group = pane
        .quick_cmd_group
        .clone()
        .or_else(|| pane.launch_config.quick_cmd_group.clone());
    draft
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn m10_1_batch_move_delete_reorder_and_stable_identity() {
        let db = Storage::open_in_memory().unwrap();
        let gw = SessionConfig::new_ssh("gw", "10.0.0.1", 22, "ops");
        let mut s1 = SessionConfig::new_ssh("app-a", "10.0.0.2", 22, "ops");
        s1.jump_session_id = Some(gw.id.clone());
        let s2 = SessionConfig::new_ssh("app-b", "10.0.0.3", 22, "ops");
        db.import_sessions(&[gw.clone(), s1.clone(), s2.clone()]).unwrap();

        // Batch move group
        assert_eq!(
            db.batch_move_sessions_group(&[s1.id.clone(), s2.id.clone()], "Prod/Apps")
                .unwrap(),
            2
        );
        // Reorder app-b ahead of app-a
        db.reorder_sessions(&[s2.id.clone(), s1.id.clone()]).unwrap();
        let listed = db.list_sessions().unwrap();
        let prod_apps: Vec<&str> = listed
            .iter()
            .filter(|s| s.group == "Prod/Apps")
            .map(|s| s.name.as_str())
            .collect();
        assert_eq!(prod_apps, vec!["app-b", "app-a"]);

        // Batch delete protects gw while app-a still references it, but deletes app-b cleanly
        let (deleted, blocked) = db
            .batch_delete_sessions(&[gw.id.clone(), s2.id.clone()])
            .unwrap();
        assert_eq!(deleted, 1);
        assert_eq!(blocked, vec!["gw".to_string()]);
    }

    #[test]
    fn m10_3_temp_session_selected_quick_group_survives_save_as_and_reopen() {
        let tmp_db =
            std::env::temp_dir().join(format!("fosterm_m10_3_{}.db", Uuid::new_v4().simple()));
        let cfg = SessionConfig::new_ssh("temp-host", "10.1.2.3", 22, "ops");
        let mut temp_pane = TerminalPane {
            pane_id: PaneId(1),
            epoch: ConnectionEpoch(1),
            canvas_hwnd: ptr::null_mut(),
            alive_token: Arc::new(AtomicBool::new(true)),
            write_token: Arc::new(AtomicBool::new(true)),
            session_id: None, // temporary session!
            launch_config: cfg,
            title: "temp-host".to_string(),
            protocol: Protocol::Ssh,
            term_type: "xterm-256color".to_string(),
            status: TabStatus::Connected,
            status_text: String::new(),
            engine: TerminalEngine::new(80, 24, 1000),
            decoder: StreamDecoder::new(TextEncoding::Utf8),
            input: PaneInputState::new(),
            input_overrides: fosterm_core::SessionInputOverrides::default(),
            selection: PaneSelection::default(),
            read_only: false,
            logger: None,
            paced_paste_cancel: None,
            search_matches: Vec::new(),
            active_match: None,
            transport: None,
            event_rx: None,
            sftp: TabSftpState::new(),
            sftp_only_tab: false,
            quick_cmd_group: None,
            last_pty_size: (80, 24),
        };

        // User switches quick-command group to "Cisco" on temporary tab before Save-As
        temp_pane.quick_cmd_group = Some("Cisco".to_string());
        temp_pane.launch_config.quick_cmd_group = Some("Cisco".to_string());

        let mut draft = build_save_as_draft(&temp_pane);
        draft.name = "Promoted-Switch".to_string();
        assert_eq!(draft.quick_cmd_group.as_deref(), Some("Cisco"));
        assert!(draft.inherits_global_term_type(), "save-as must not freeze TERM");

        {
            let storage = Storage::open(&tmp_db).unwrap();
            storage.upsert_session(&draft).unwrap();
        }
        {
            let reopened = Storage::open(&tmp_db).unwrap();
            let sessions = reopened.list_sessions().unwrap();
            let saved = sessions
                .iter()
                .find(|s| s.name == "Promoted-Switch")
                .unwrap();
            assert_eq!(saved.quick_cmd_group.as_deref(), Some("Cisco"));
            assert_eq!(saved.effective_term_type("vt100"), "vt100");
        }
        let _ = std::fs::remove_file(&tmp_db);
    }
}
