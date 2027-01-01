use crate::app::*;

impl MainApp {
    pub(in crate::app) fn layout_quick_cmd_bar(&mut self, w: i32, top: i32, bar_h: i32, dpi: u32) {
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

    pub(in crate::app) fn refresh_quick_cmd_groups(&mut self) {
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

    pub(in crate::app) fn sync_active_tab_quick_group(&mut self) {
        if let Some(grp) = self.active_pane_ref().and_then(|t| t.quick_cmd_group.clone()) {
            self.active_qcmd_group = grp;
        } else {
            self.active_qcmd_group = "Default".to_string();
        }
        self.refresh_quick_cmd_groups();
        self.relayout();
    }

    pub(in crate::app) fn execute_quick_command(&mut self, cmd_id: &str) {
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
}
