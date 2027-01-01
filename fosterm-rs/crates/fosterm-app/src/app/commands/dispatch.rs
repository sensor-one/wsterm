use crate::app::*;

impl MainApp {
    pub(in crate::app) fn handle_command(&mut self, id: u16, notify: u16) {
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
            IDM_IMPORT_LEGACY_DB => self.import_legacy_db(),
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

    pub(in crate::app) fn handle_notify(&mut self, lparam: LPARAM) {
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

    pub(in crate::app) fn handle_drop_files(&mut self, hdrop: HDROP) {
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
}
