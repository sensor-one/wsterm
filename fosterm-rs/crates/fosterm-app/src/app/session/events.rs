use crate::app::*;

impl MainApp {
    pub(in crate::app) fn apply_feed_side_effects(&mut self, pane_idx: usize, res: fosterm_term::TerminalFeedResult) {
        let Some((pane_id, eff_osc52, osc52_max)) = self.panes.get(pane_idx).map(|pane| {
            for reply in res.pty_writes {
                pane.send_bytes(reply);
            }
            let eff = pane.effective_input_settings(&self.settings.input);
            (pane.pane_id, eff.allow_osc52_write, eff.osc52_max_bytes)
        }) else {
            return;
        };
        if !res.clipboard_writes.is_empty() && eff_osc52 && self.active_pane_id() == Some(pane_id) {
            for text in res.clipboard_writes {
                if text.len() <= osc52_max {
                    clipboard_set_text(self.hwnd, &text);
                }
            }
        }
        if !res.notifications.is_empty() {
            if let Some(last) = res.notifications.last() {
                let preview_text = match (last.title.is_empty(), last.body.is_empty()) {
                    (false, false) => format!("[通知] {}: {}", last.title, last.body),
                    (false, true) => format!("[通知] {}", last.title),
                    (true, false) => format!("[通知] {}", last.body),
                    (true, true) => String::new(),
                };
                if !preview_text.is_empty() {
                    self.toast_msg = preview_text.chars().take(180).collect();
                }
            }
            if !self.is_pane_visible(pane_id) {
                if let Some(ws_idx) = self.workspace_index_of_pane(pane_id) {
                    self.workspaces[ws_idx].has_unread = true;
                }
            }
        }
    }

    fn answer_ssh_challenge(&self, event: TransportEvent) {
        match event {
            TransportEvent::HostKeyVerify(ch) => {
                let decision = show_host_key_dialog(
                    self.hinst,
                    self.hwnd,
                    &ch.host,
                    ch.port,
                    &ch.key_type,
                    &ch.fingerprint,
                    ch.previous_fingerprint.as_deref(),
                );
                if decision == HostKeyDecision::TrustAndSave && !self.storage.is_temporary() {
                    let _ = self.storage.upsert_known_host(
                        &ch.host,
                        ch.port,
                        &ch.key_type,
                        &ch.fingerprint,
                        &ch.public_key_openssh,
                    );
                }
                let _ = ch.respond.send(decision);
            }
            TransportEvent::AuthPrompt(ch) => {
                let answers = show_auth_prompt_dialog(
                    self.hinst,
                    self.hwnd,
                    &ch.title,
                    &ch.instruction,
                    &ch.questions,
                );
                let _ = ch.respond.send(answers);
            }
            _ => {}
        }
    }

    pub(in crate::app) fn poll_all_events(&mut self) {
        // Clear coalescing flag BEFORE draining so concurrent producer wakeups are never missed!
        self.wake_pending.store(false, Ordering::Release);
        self.poll_update_check();
        for event in self.tunnel_runtime.poll_events() {
            match event {
                TransportEvent::Disconnected(reason) | TransportEvent::Status(reason) => {
                    self.toast_msg = reason;
                    self.update_status_bar();
                }
                other => self.answer_ssh_challenge(other),
            }
        }

        let mut dirty_visible_panes: Vec<PaneId> = Vec::new();
        let mut panes_to_kick_queue: Vec<PaneId> = Vec::new();
        let mut deferred_upload_stats: Vec<(
            PaneId,
            crate::pane::Preflight,
            String,
            Vec<TransferCandidate>,
            HashMap<String, ExistingEntry>,
        )> = Vec::new();
        let mut active_status_dirty = false;
        let mut tabs_changed = false;
        let mut sftp_changed = false;

        let wake = self.wake_callback();
        // Per-pane fair budget per UI turn prevents a noisy background log from starving input.
        const MAX_EVENTS_PER_PANE: usize = 64;
        let mut hit_budget = false;
        let focused_id = self.active_pane_id();

        for idx in 0..self.panes.len() {
            let pid = self.panes[idx].pane_id;
            let visible = self.is_pane_visible(pid);
            let is_focused = focused_id == Some(pid);

            let mut drained = Vec::new();
            if let Some(rx) = self.panes[idx].event_rx.as_mut() {
                for _ in 0..MAX_EVENTS_PER_PANE {
                    match rx.try_recv() {
                        Ok(ev) => drained.push(ev),
                        Err(_) => break,
                    }
                }
                if drained.len() == MAX_EVENTS_PER_PANE {
                    hit_budget = true;
                }
            }

            for ev in drained {
                match ev {
                    TransportEvent::Connected => {
                        self.panes[idx].status = TabStatus::Connected;
                        self.panes[idx].status_text = "已连接".to_string();
                        tabs_changed = true;
                    }
                    TransportEvent::Output(bytes) => {
                        let decoded = self.panes[idx].decoder.decode_chunk(&bytes);
                        if let Some(logger) = self.panes[idx].logger.as_mut() {
                            logger.write_output(&decoded);
                        }
                        let res = self.panes[idx].engine.feed_with_events(&decoded);
                        self.apply_feed_side_effects(idx, res);
                        if visible {
                            if !dirty_visible_panes.contains(&pid) {
                                dirty_visible_panes.push(pid);
                            }
                            if is_focused {
                                active_status_dirty = true;
                            }
                        } else if !decoded.is_empty() {
                            // Task 3.2: mark background tab unread activity badge!
                            if let Some(ws_idx) = self.workspace_index_of_pane(pid) {
                                if !self.workspaces[ws_idx].has_unread {
                                    self.workspaces[ws_idx].has_unread = true;
                                    tabs_changed = true;
                                }
                            }
                        }
                    }
                    TransportEvent::Status(msg) => {
                        self.panes[idx].status_text = msg;
                        if is_focused {
                            active_status_dirty = true;
                        }
                    }
                    TransportEvent::Disconnected(reason) => {
                        self.panes[idx].sftp.interrupt();
                        sftp_changed |= is_focused;
                        self.panes[idx].status = TabStatus::Disconnected;
                        self.panes[idx].status_text = reason.clone();
                        self.panes[idx].alive_token.store(false, Ordering::Release);
                        self.panes[idx].write_token.store(false, Ordering::Release);
                        self.panes[idx].cancel_paced_paste();
                        let banner = format!("\r\n\x1b[33m[连接已断开: {reason}]\x1b[0m\r\n");
                        let _ = self.panes[idx].engine.feed(banner.as_bytes());
                        tabs_changed = true;
                        if visible {
                            if !dirty_visible_panes.contains(&pid) {
                                dirty_visible_panes.push(pid);
                            }
                            if is_focused {
                                active_status_dirty = true;
                            }
                        }
                    }
                    TransportEvent::SftpReady(client) => {
                        panes_to_kick_queue.push(pid);
                        let tx = self.panes[idx].sftp.async_tx.clone();
                        let path = self.panes[idx].sftp.current_path.clone();
                        self.panes[idx].sftp.client = Some(client.clone());
                        self.panes[idx].sftp.busy = true;
                        self.panes[idx].sftp.status_line = "SFTP 已连接，正在加载目录...".to_string();
                        let w_cb = wake.clone();
                        self.rt.spawn(async move {
                            match client.list_dir(&path).await {
                                Ok((abs, entries)) => {
                                    let _ = tx.send(SftpAsyncMsg::DirListed { path: abs, entries });
                                }
                                Err(e) => {
                                    let _ = tx.send(SftpAsyncMsg::OpError(e.to_string()));
                                }
                            }
                            w_cb();
                        });
                        if is_focused {
                            sftp_changed = true;
                        }
                    }
                    event @ (TransportEvent::HostKeyVerify(_) | TransportEvent::AuthPrompt(_)) => {
                        self.answer_ssh_challenge(event);
                    }
                }
            }

            let mut sftp_msgs = Vec::new();
            while let Ok(msg) = self.panes[idx].sftp.async_rx.try_recv() {
                sftp_msgs.push(msg);
            }
            for msg in sftp_msgs {
                match msg {
                    SftpAsyncMsg::DirListed { path, entries } => {
                        self.panes[idx].sftp.current_path = path;
                        self.panes[idx].sftp.entries = entries;
                        self.panes[idx].sftp.busy = false;
                        self.panes[idx].sftp.status_line = format!(
                            "共 {} 项（拖拽本地文件可上传）",
                            self.panes[idx].sftp.entries.len()
                        );
                        if is_focused {
                            sftp_changed = true;
                        }
                    }
                    SftpAsyncMsg::PreflightError(batch, error) => {
                        if batch.has_changed().is_err() { continue; }
                        self.panes[idx].sftp.busy = false;
                        self.panes[idx].sftp.status_line = error.clone();
                        self.toast_msg = error;
                        active_status_dirty |= is_focused;
                        sftp_changed |= is_focused;
                    }
                    SftpAsyncMsg::UploadStatReady {
                        batch,
                        remote_dir,
                        candidates,
                        existing,
                    } => {
                        deferred_upload_stats.push((pid, batch, remote_dir, candidates, existing));
                    }
                    SftpAsyncMsg::DownloadWalkReady { batch, items, errors } => {
                        if batch.has_changed().is_err() { continue; }
                        self.panes[idx].sftp.busy = false;
                        if !errors.is_empty() {
                            self.toast_msg = errors.join("; ");
                        }
                        if !items.is_empty() {
                            let n = items.len();
                            self.panes[idx].sftp.queue.enqueue(items);
                            if !panes_to_kick_queue.contains(&pid) {
                                panes_to_kick_queue.push(pid);
                            }
                            if errors.is_empty() {
                                self.toast_msg = format!("远端目录扫描完成，已加入 {n} 个下载文件");
                            }
                        } else if errors.is_empty() {
                            self.toast_msg = "所选远端目录为空，无文件需要下载".to_string();
                        }
                        if is_focused {
                            sftp_changed = true;
                            active_status_dirty = true;
                        }
                    }
                    SftpAsyncMsg::OpError(err) => {
                        self.panes[idx].sftp.busy = false;
                        self.panes[idx].sftp.status_line = format!("错误: {err}");
                        if is_focused {
                            sftp_changed = true;
                        }
                    }
                    SftpAsyncMsg::Progress(prog) => {
                        let finished = prog.finished;
                        let was_upload_ok = finished
                            && matches!(prog.direction, TransferDirection::Upload)
                            && prog.error.is_none();
                        self.panes[idx].sftp.queue.apply_progress(&prog);
                        if let Some(summary) = self.panes[idx].sftp.queue.summary_line() {
                            self.panes[idx].sftp.status_line = summary;
                        }
                        if finished {
                            if !panes_to_kick_queue.contains(&pid) {
                                panes_to_kick_queue.push(pid);
                            }
                            if was_upload_ok {
                                if let Some(client) = self.panes[idx].sftp.client.clone() {
                                    let tx = self.panes[idx].sftp.async_tx.clone();
                                    let dir = self.panes[idx].sftp.current_path.clone();
                                    let w_cb = wake.clone();
                                    self.rt.spawn(async move {
                                        if let Ok((abs, entries)) = client.list_dir(&dir).await {
                                            let _ = tx.send(SftpAsyncMsg::DirListed { path: abs, entries });
                                            w_cb();
                                        }
                                    });
                                }
                            }
                        }
                        if is_focused {
                            sftp_changed = true;
                        }
                    }
                }
            }
        }

        for (pid, batch, remote_dir, candidates, existing) in deferred_upload_stats {
            if batch.has_changed().is_err() { continue; }
            self.finish_sftp_upload_after_stat(pid, batch, remote_dir, candidates, existing);
        }

        for pid in panes_to_kick_queue {
            self.kick_sftp_queue(pid);
        }

        self.update_sync_flush_timer();

        if tabs_changed {
            self.sync_tab_strip();
            self.sync_action_states();
            self.update_broadcast_target_label();
        }
        for pid in dirty_visible_panes {
            self.sync_pane_snapshot(pid);
        }
        if active_status_dirty {
            self.update_status_bar();
            if self.show_broadcast_bar {
                self.update_broadcast_target_label();
            }
        }
        if sftp_changed {
            self.refresh_sftp_list_ui();
            self.sync_action_states();
            self.relayout();
        }
        if hit_budget {
            wake();
        }
    }
}
