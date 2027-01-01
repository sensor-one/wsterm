use crate::app::*;

impl MainApp {
    pub(in crate::app) fn layout_visible_canvases(&self) {
        let visible_ids: Vec<PaneId> = self
            .workspaces
            .get(self.active_tab)
            .map(|w| w.pane_ids())
            .unwrap_or_default();

        for pane in &self.panes {
            if !visible_ids.contains(&pane.pane_id) && !self.floating.contains_key(&pane.pane_id) {
                unsafe { ShowWindow(pane.canvas_hwnd, SW_HIDE) };
            }
        }

        let Some(ws) = self.workspaces.get(self.active_tab) else {
            return;
        };
        let dpi = window_dpi(self.hwnd);
        let gap = scale_px(3, dpi);
        // Only the render layout excludes floating leaves. The canonical tree keeps
        // the original split, focus and persistence identity for docking/restart.
        let mut docked = ws.clone();
        for id in ws.pane_ids() {
            if self.floating.contains_key(&id) && !docked.remove_pane(id) {
                return;
            }
        }
        let rects = docked.compute_layout(self.center_canvas_rc, gap);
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

    pub(in crate::app) fn focus_split_pane(&mut self, pane_id: PaneId) {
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

    /// Split the currently focused pane right or down (clones session launch config, Task 3.1).
    pub(in crate::app) fn split_focused_pane(&mut self, orientation: SplitOrientation) {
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
    pub(in crate::app) fn merge_next_tab_into_current(&mut self) {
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
    pub(in crate::app) fn detach_focused_pane_to_new_tab(&mut self) {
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
    pub(in crate::app) fn close_focused_pane(&mut self) -> bool {
        let Some(ws) = self.workspaces.get(self.active_tab) else {
            return false;
        };
        if !ws.is_split() {
            let idx = self.active_tab;
            return self.close_tab(idx);
        }
        let pid = ws.focused_pane;
        if self.pane_by_id(pid).map(|p| p.sftp.is_scanning() || p.sftp.queue.has_active_work() || p.sftp.queue.failed_count() > 0).unwrap_or(false) {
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
}
