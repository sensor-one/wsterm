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
            term_type: normalize_term_type(&session.term_type),
            keepalive_secs: self.settings.ssh_keepalive_secs,
            cols,
            rows,
            auto_open_sftp: force_auto_sftp || self.settings.auto_connect_sftp,
            jump_host,
            local_forwards: session.local_forwards.clone(),
        }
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
            Protocol::Ssh | Protocol::Sftp => {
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
                let auto_sftp = force_auto_sftp || session.protocol == Protocol::Sftp;
                let params = self.build_ssh_connect_params(
                    session, override_password, cols, rows, auto_sftp, jump_host,
                );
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
                "VNC 客户端暂未内置（计划于 M15 接入）".to_string(),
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
            Protocol::Vnc => {
                let label = format!("vnc://{}", parsed.host);
                SessionConfig::new_vnc(label, parsed.host, parsed.port)
            }
            Protocol::Web => SessionConfig::new_web(&parsed.host, &parsed.host),
            Protocol::Sftp => {
                let label = format!("sftp://{}@{}", parsed.username, parsed.host);
                let mut s = SessionConfig::new_sftp(label, parsed.host, parsed.port, parsed.username);
                s.term_type = self.settings.default_term_type.clone();
                s
            }
            Protocol::Ssh => {
                let label = format!("{}@{}", parsed.username, parsed.host);
                let mut s = SessionConfig::new_ssh(label, parsed.host, parsed.port, parsed.username);
                s.term_type = self.settings.default_term_type.clone();
                s
            }
        };
        self.open_session(&sess, if pwd.is_empty() { None } else { Some(pwd) });
    }

    pub(in crate::app) fn save_pane_as_session(&mut self, pane_id: PaneId) {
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
}
