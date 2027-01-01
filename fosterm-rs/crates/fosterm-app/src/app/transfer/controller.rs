use crate::app::*;

impl MainApp {
    pub(in crate::app) fn selected_sftp_indices(&self) -> Vec<usize> {
        let mut out = Vec::new();
        let mut cur: isize = -1;
        loop {
            let next = unsafe {
                SendMessageW(
                    self.sftp_list,
                    LVM_GETNEXTITEM,
                    cur as usize,
                    LVNI_SELECTED as isize,
                )
            };
            if next < 0 {
                break;
            }
            out.push(next as usize);
            cur = next;
        }
        out
    }

    pub(in crate::app) fn refresh_sftp_list_ui(&self) {
        unsafe {
            SendMessageW(self.sftp_list, LVM_DELETEALLITEMS, 0, 0);
        }
        let Some(tab) = self.active_pane_ref() else {
            set_window_text(self.sftp_path_edit, "~");
            set_window_text(self.sftp_prog_lbl, "无活动会话");
            return;
        };
        set_window_text(self.sftp_path_edit, &tab.sftp.current_path);

        let visible = tab.sftp.visible_entries();
        for (i, entry) in visible.iter().enumerate() {
            let icon_name = if entry.is_dir {
                format!("[DIR] {}", entry.name)
            } else if entry.is_symlink {
                format!("[LNK] {}", entry.name)
            } else {
                entry.name.clone()
            };
            let size_str = if entry.is_dir { String::new() } else { format_byte_size(entry.size) };
            let kind_str = if entry.is_dir {
                "目录"
            } else if entry.is_symlink {
                "链接"
            } else {
                "文件"
            };
            lv_insert_row(self.sftp_list, i as i32, &icon_name, &size_str, kind_str);
        }

        set_window_text(
            self.sftp_btn_pause,
            if tab.sftp.queue.paused { "继续" } else { "暂停" },
        );
        if let Some(summary) = tab.sftp.queue.summary_line() {
            set_window_text(self.sftp_prog_lbl, &summary);
            let pct = tab.sftp.queue.active_item().map(|i| i.percent).unwrap_or(100);
            unsafe { SendMessageW(self.sftp_prog_bar, PBM_SETPOS, pct as usize, 0) };
        } else {
            set_window_text(self.sftp_prog_lbl, &tab.sftp.status_line);
            unsafe { SendMessageW(self.sftp_prog_bar, PBM_SETPOS, 0, 0) };
        }
    }

    /// Start the next queued SFTP task for `pane_id` if no worker is currently active.
    pub(in crate::app) fn kick_sftp_queue(&mut self, pane_id: PaneId) {
        let wake = self.wake_callback();
        let job = {
            let Some(pane) = self.pane_by_id_mut(pane_id) else {
                return;
            };
            if pane.sftp.queue.worker_running || pane.sftp.queue.paused {
                return;
            }
            let Some(client) = pane.sftp.client.clone() else {
                return;
            };
            let Some(item) = pane.sftp.queue.take_next_pending() else {
                return;
            };
            let control = pane.sftp.queue.control.clone();
            let tx = pane.sftp.async_tx.clone();
            (client, item, control, tx)
        };

        let (client, item, control, tx) = job;
        self.rt.spawn(async move {
            // Old worker may still be leaving an interrupted connection.
            let mut checkpoint = item.checkpoint.lock().await;
            let (ptx, mut prx) = mpsc::unbounded_channel::<fosterm_net::TransferProgressUpdate>();
            let fwd_tx = tx.clone();
            let fwd_wake = wake.clone();
            let fwd = tokio::spawn(async move {
                let mut finished = false;
                while let Some(u) = prx.recv().await {
                    finished |= u.finished;
                    let _ = fwd_tx.send(SftpAsyncMsg::Progress(u));
                    fwd_wake();
                }
                finished
            });
            let result = match item.direction {
                TransferDirection::Upload => {
                    client
                        .upload_file(
                            item.id.clone(),
                            &mut checkpoint,
                            &item.local_path,
                            &item.remote_path,
                            item.allow_overwrite,
                            control,
                            ptx,
                            wake.clone(),
                        )
                        .await
                }
                TransferDirection::Download => {
                    client
                        .download_file(
                            item.id.clone(),
                            &mut checkpoint,
                            &item.remote_path,
                            &item.local_path,
                            item.allow_overwrite,
                            control,
                            ptx,
                            wake.clone(),
                        )
                        .await
                }
            };
            if !fwd.await.unwrap_or(false) {
                let mut event = item.failure(String::new());
                event.error = result.err().map(|e| format!("{e:#}"));
                if event.error.is_none() {
                    event.percent = 100;
                    event.transferred = item.total.unwrap_or_default();
                }
                let _ = tx.send(SftpAsyncMsg::Progress(event));
            }
            wake();
        });
    }

    pub(in crate::app) fn open_sftp_queue_dialog(&mut self) {
        let Some(pid) = self.active_pane_id() else {
            return;
        };
        let (items, paused) = match self.pane_by_id(pid) {
            Some(p) => (p.sftp.queue.items.clone(), p.sftp.queue.paused),
            None => return,
        };
        let action = show_transfer_queue_dialog(
            self.hinst,
            self.hwnd,
            self.sftp_host,
            &items,
            paused,
        );
        match action {
            TransferQueueAction::TogglePause => {
                let resumed = if let Some(p) = self.pane_by_id_mut(pid) {
                    !p.sftp.queue.toggle_pause()
                } else {
                    false
                };
                if resumed {
                    self.kick_sftp_queue(pid);
                }
            }
            TransferQueueAction::RetryFailed => {
                let n = self
                    .pane_by_id_mut(pid)
                    .map(|p| p.sftp.queue.retry_failed())
                    .unwrap_or(0);
                if n > 0 {
                    self.kick_sftp_queue(pid);
                    self.toast_msg = format!("已重新入队 {n} 个失败传输项");
                }
            }
            TransferQueueAction::CancelAll => {
                if let Some(p) = self.pane_by_id_mut(pid) {
                    p.sftp.cancel_transfers();
                }
                self.toast_msg = "已取消所有待传和进行中的 SFTP 任务".to_string();
            }
            TransferQueueAction::ClearFinished => {
                if let Some(p) = self.pane_by_id_mut(pid) {
                    p.sftp.queue.clear_finished();
                }
            }
            TransferQueueAction::None => return,
        }
        self.refresh_sftp_list_ui();
        self.sync_action_states();
        self.relayout();
        self.update_status_bar();
    }

    pub(in crate::app) fn sftp_connect_current(&mut self) {
        let Some(tab) = self.active_pane_mut() else {
            return;
        };
        if !tab.protocol.is_ssh_family() {
            self.toast_msg = "当前会话不是 SSH/SFTP，无法连接 SFTP".to_string();
            self.update_status_bar();
            return;
        }
        if let Some(tr) = tab.transport.as_ref() {
            tab.sftp.busy = true;
            tab.sftp.status_line = "正在打开 SFTP 子系统...".to_string();
            if !tr.request_sftp() {
                tab.sftp.busy = false;
                tab.sftp.status_line = "SFTP 请求未发送，请检查连接后重试".to_string();
            }
            self.refresh_sftp_list_ui();
        }
    }

    pub(in crate::app) fn sftp_navigate(&mut self, target_path: String) {
        let wake = self.wake_callback();
        let Some(tab) = self.active_pane_mut() else {
            return;
        };
        let Some(client) = tab.sftp.client.clone() else {
            self.toast_msg = "请先点击「连SFTP」".to_string();
            self.update_status_bar();
            return;
        };
        let tx = tab.sftp.async_tx.clone();
        tab.sftp.busy = true;
        tab.sftp.status_line = format!("正在加载 {target_path}...");
        self.rt.spawn(async move {
            match client.list_dir(&target_path).await {
                Ok((abs, entries)) => {
                    let _ = tx.send(SftpAsyncMsg::DirListed { path: abs, entries });
                }
                Err(e) => {
                    let _ = tx.send(SftpAsyncMsg::OpError(e.to_string()));
                }
            }
            wake();
        });
        self.refresh_sftp_list_ui();
    }

    pub(in crate::app) fn sftp_locate_cwd(&mut self) {
        let cwd = self
            .active_pane_ref()
            .and_then(|t| t.engine.current_cwd().map(|s| s.trim().to_string()))
            .filter(|s| !s.is_empty());
        if let Some(p) = cwd {
            self.sftp_navigate(p);
        } else {
            // Preserve the user's current manual SFTP directory on failure (Task 4.1)!
            self.toast_msg = "未能探测到 SSH 当前工作目录，已保留当前 SFTP 目录".to_string();
            self.update_status_bar();
        }
    }

    pub(in crate::app) fn sftp_upload_paths(&mut self, paths: Vec<PathBuf>) {
        if paths.is_empty() {
            return;
        }
        let Some(pid) = self.active_pane_id() else {
            return;
        };
        let Some((client, remote_dir, tx, mut batch)) = self.pane_by_id_mut(pid).and_then(|t| {
            let client = t.sftp.client.clone()?;
            t.sftp.busy = true;
            t.sftp.status_line = "正在后台检查远端同名项...".to_string();
            Some((client, t.sftp.current_path.clone(), t.sftp.async_tx.clone(), t.sftp.preflight()))
        }) else {
            self.toast_msg = "请先连接 SFTP 后再上传".to_string();
            self.update_status_bar();
            return;
        };

        let mut candidates = Vec::new();
        let mut names = Vec::new();
        for p in paths {
            if let Ok(meta) = std::fs::metadata(&p) {
                if meta.is_file() || meta.is_dir() {
                    if let Some(name) = p.file_name().map(|n| n.to_string_lossy().into_owned()) {
                        names.push(name.clone());
                        candidates.push(TransferCandidate {
                            source_path: p.display().to_string(),
                            file_name: name,
                            is_dir: meta.is_dir(),
                            size: if meta.is_dir() { 0 } else { meta.len() },
                            modified: None,
                        });
                    }
                }
            }
        }
        if candidates.is_empty() {
            if let Some(t) = self.pane_by_id_mut(pid) {
                t.sftp.busy = false;
            }
            return;
        }

        // M12: Move remote conflict stat off the Win32 UI thread so slow links never freeze terminals!
        let wake = self.wake_callback();
        self.refresh_sftp_list_ui();
        self.relayout();
        self.rt.spawn(async move {
            let result = tokio::select! {
                _ = batch.changed() => return,
                result = client.stat_existing_in_dir(&remote_dir, &names) => result,
            };
            match result {
                Ok(existing) => {
                    let _ = tx.send(SftpAsyncMsg::UploadStatReady {
                        batch,
                        remote_dir,
                        candidates,
                        existing,
                    });
                }
                Err(e) => {
                    let _ = tx.send(SftpAsyncMsg::PreflightError(batch, format!(
                        "检查远端同名项失败，已中止上传: {e}"
                    )));
                }
            }
            wake();
        });
    }

    pub(in crate::app) fn finish_sftp_upload_after_stat(
        &mut self,
        pid: PaneId,
        token: crate::pane::Preflight,
        remote_dir: String,
        candidates: Vec<TransferCandidate>,
        existing: HashMap<String, ExistingEntry>,
    ) {
        if let Some(p) = self.pane_by_id_mut(pid) {
            p.sftp.busy = false;
        }
        let batch =
            self.resolve_conflicts(TransferDirection::Upload, &remote_dir, &candidates, &existing);
        if batch.cancelled || batch.tasks.is_empty() {
            self.toast_msg = "已取消 SFTP 上传".to_string();
            self.refresh_sftp_list_ui();
            self.update_status_bar();
            return;
        }

        // Expand files AND recursive directories into flat ordered queue items!
        let mut queue_items = Vec::new();
        for task in batch.tasks {
            match QueueItem::expand_upload(&task) {
                Ok(expanded) => queue_items.extend(expanded),
                Err(e) => {
                    self.toast_msg = format!("扫描本地路径失败 ({}): {e}", task.local_path);
                }
            }
        }
        if queue_items.is_empty() {
            self.toast_msg = "所选目录中没有可上传的文件".to_string();
            self.refresh_sftp_list_ui();
            self.update_status_bar();
            return;
        }

        if token.has_changed().is_err() { return; }
        drop(token);
        let enqueued = queue_items.len();
        if let Some(p) = self.pane_by_id_mut(pid) {
            p.sftp.queue.enqueue(queue_items);
        }
        self.kick_sftp_queue(pid);
        self.toast_msg = format!("已加入 SFTP 上传队列（共 {enqueued} 个文件）");
        self.refresh_sftp_list_ui();
        self.sync_action_states();
        self.relayout();
        self.update_status_bar();
    }

    pub(in crate::app) fn sftp_download_selected(&mut self) {
        let sel_indices = self.selected_sftp_indices();
        if sel_indices.is_empty() {
            self.toast_msg = "请先在 SFTP 列表中选择一个或多个文件/目录".to_string();
            self.update_status_bar();
            return;
        }
        let Some(pid) = self.active_pane_id() else {
            return;
        };
        let (client, remote_dir, local_dir_init, tx, selected_entries, mut token) = {
            let Some(tab) = self.pane_by_id(pid) else {
                return;
            };
            let Some(client) = tab.sftp.client.clone() else {
                return;
            };
            let vis = tab.sftp.visible_entries();
            let chosen: Vec<_> = sel_indices
                .into_iter()
                .filter_map(|i| vis.get(i).map(|e| (*e).clone()))
                .collect();
            (
                client,
                tab.sftp.current_path.clone(),
                tab.sftp.local_dir.clone(),
                tab.sftp.async_tx.clone(),
                chosen,
                tab.sftp.preflight(),
            )
        };
        if selected_entries.is_empty() {
            return;
        }

        let Some(dest_dir) = rfd::FileDialog::new()
            .set_directory(&local_dir_init)
            .pick_folder()
        else {
            return;
        };
        if let Some(p) = self.pane_by_id_mut(pid) {
            p.sftp.local_dir = dest_dir.clone();
        }

        let mut existing = HashMap::new();
        let mut candidates = Vec::new();
        for entry in &selected_entries {
            let local_target = dest_dir.join(&entry.name);
            if let Ok(meta) = std::fs::metadata(&local_target) {
                existing.insert(
                    entry.name.clone(),
                    ExistingEntry {
                        is_dir: meta.is_dir(),
                        is_symlink: false,
                        size: if meta.is_dir() { 0 } else { meta.len() },
                        modified: None,
                    },
                );
            }
            candidates.push(TransferCandidate {
                source_path: join_remote_path(&remote_dir, &entry.name),
                file_name: entry.name.clone(),
                is_dir: entry.is_dir,
                size: entry.size,
                modified: entry.modified,
            });
        }

        let batch = self.resolve_conflicts(
            TransferDirection::Download,
            &dest_dir.display().to_string(),
            &candidates,
            &existing,
        );
        if batch.cancelled || batch.tasks.is_empty() {
            return;
        }

        let mut queue_items = Vec::new();
        if token.has_changed().is_err() { return; }
        let mut dir_tasks = Vec::new();
        for task in batch.tasks {
            if !task.is_dir {
                let local_p = PathBuf::from(&task.local_path);
                let fname = local_p
                    .file_name()
                    .map(|n| n.to_string_lossy().into_owned())
                    .unwrap_or_else(|| task.remote_path.clone());
                let size = selected_entries
                    .iter()
                    .find(|e| e.name == fname)
                    .map(|e| e.size);
                queue_items.push(QueueItem::new(
                    TransferDirection::Download,
                    fname,
                    local_p,
                    task.remote_path,
                    task.allow_overwrite,
                    size,
                ));
            } else {
                dir_tasks.push(task);
            }
        }

        let immediate_count = queue_items.len();
        if !queue_items.is_empty() {
            if let Some(p) = self.pane_by_id_mut(pid) {
                p.sftp.queue.enqueue(queue_items);
            }
            self.kick_sftp_queue(pid);
        }

        // M12: Move recursive remote directory walking off the UI thread!
        if !dir_tasks.is_empty() {
            if let Some(p) = self.pane_by_id_mut(pid) {
                p.sftp.busy = true;
                p.sftp.status_line = "正在后台遍历远端目录...".to_string();
            }
            let wake = self.wake_callback();
            self.rt.spawn(async move {
                let mut walked_items = Vec::new();
                let mut errors = Vec::new();
                for task in dir_tasks {
                    let result = tokio::select! {
                        _ = token.changed() => return,
                        result = client.walk_remote_dir(&task.remote_path) => result,
                    };
                    match result {
                        Ok(files) => {
                            let base_local = PathBuf::from(&task.local_path);
                            for (rel_posix, size) in files {
                                let remote_file = join_remote_path(&task.remote_path, &rel_posix);
                                let mut local_file = base_local.clone();
                                for part in rel_posix.split('/').filter(|s| !s.is_empty()) {
                                    local_file.push(part);
                                }
                                let fname = local_file
                                    .file_name()
                                    .map(|n| n.to_string_lossy().into_owned())
                                    .unwrap_or(rel_posix);
                                walked_items.push(QueueItem::new(
                                    TransferDirection::Download,
                                    fname,
                                    local_file,
                                    remote_file,
                                    task.allow_overwrite,
                                    Some(size),
                                ));
                            }
                        }
                        Err(e) => {
                            errors.push(format!("遍历远端目录失败 ({}): {e}", task.remote_path));
                        }
                    }
                }
                let _ = tx.send(SftpAsyncMsg::DownloadWalkReady {
                    batch: token,
                    items: walked_items,
                    errors,
                });
                wake();
            });
            self.toast_msg = if immediate_count > 0 {
                format!("已加入 {immediate_count} 个文件，正在后台扫描远端目录...")
            } else {
                "正在后台扫描远端目录...".to_string()
            };
        } else if immediate_count > 0 {
            drop(token);
            self.toast_msg = format!("已加入 SFTP 下载队列（共 {immediate_count} 个文件）");
        } else {
            self.toast_msg = "所选远端目录中没有可下载的文件".to_string();
        }

        self.refresh_sftp_list_ui();
        self.sync_action_states();
        self.relayout();
        self.update_status_bar();
    }

    pub(in crate::app) fn sftp_delete_selected(&mut self) {
        let sel_indices = self.selected_sftp_indices();
        if sel_indices.is_empty() {
            return;
        }
        let Some(tab) = self.active_pane_ref() else {
            return;
        };
        let Some(client) = tab.sftp.client.clone() else {
            return;
        };
        let vis = tab.sftp.visible_entries();
        let entries: Vec<_> = sel_indices
            .into_iter()
            .filter_map(|i| vis.get(i).map(|e| (*e).clone()))
            .collect();
        if entries.is_empty() {
            return;
        }
        let dir = tab.sftp.current_path.clone();
        let prompt_str = if entries.len() == 1 {
            let e = &entries[0];
            format!(
                "确定删除远端{} \"{}\" 吗？（目录将递归删除其全部子项）",
                if e.is_dir { "目录" } else { "文件" },
                e.name
            )
        } else {
            let preview: String = entries
                .iter()
                .take(4)
                .map(|e| e.name.as_str())
                .collect::<Vec<_>>()
                .join(", ");
            format!(
                "确定删除选中的 {} 个远端项吗？\n（{}{}；目录将递归删除）",
                entries.len(),
                preview,
                if entries.len() > 4 { " 等" } else { "" }
            )
        };
        let prompt = to_wide(&prompt_str);
        let title = to_wide("确认删除远端项");
        let answer = unsafe { MessageBoxW(self.hwnd, prompt.as_ptr(), title.as_ptr(), MB_YESNO | MB_ICONWARNING) };
        if answer != IDYES {
            return;
        }
        let wake = self.wake_callback();
        let tx = tab.sftp.async_tx.clone();
        self.rt.spawn(async move {
            let mut last_err = None;
            for entry in entries {
                let remote_path = join_remote_path(&dir, &entry.name);
                let res = if entry.is_dir && !entry.is_symlink {
                    client.remove_dir_recursive(&remote_path).await
                } else {
                    client.remove_file(&remote_path).await
                };
                if let Err(e) = res {
                    last_err = Some(e.to_string());
                }
            }
            if let Some(err) = last_err {
                let _ = tx.send(SftpAsyncMsg::OpError(format!("删除部分失败: {err}")));
            }
            if let Ok((abs, entries)) = client.list_dir(&dir).await {
                let _ = tx.send(SftpAsyncMsg::DirListed { path: abs, entries });
            }
            wake();
        });
    }

    pub(in crate::app) fn sftp_rename_selected(&mut self) {
        let sel_indices = self.selected_sftp_indices();
        let Some(&sel_idx) = sel_indices.first() else {
            return;
        };
        let Some(tab) = self.active_pane_ref() else {
            return;
        };
        let vis = tab.sftp.visible_entries();
        let Some(entry) = vis.get(sel_idx).map(|e| (*e).clone()) else {
            return;
        };
        let Some(client) = tab.sftp.client.clone() else {
            return;
        };
        let dir = tab.sftp.current_path.clone();
        let Some(new_name) = show_text_input_dialog(
            self.hinst,
            self.hwnd,
            self.sftp_host,
            "重命名远端项",
            &format!("将 \"{}\" 重命名为:", entry.name),
            &entry.name,
        ) else {
            return;
        };
        if new_name == entry.name || new_name.contains('/') {
            return;
        }
        let old_path = join_remote_path(&dir, &entry.name);
        let new_path = join_remote_path(&dir, &new_name);
        let tx = tab.sftp.async_tx.clone();
        let wake = self.wake_callback();
        self.rt.spawn(async move {
            match client.rename(&old_path, &new_path).await {
                Ok(()) => {
                    if let Ok((abs, entries)) = client.list_dir(&dir).await {
                        let _ = tx.send(SftpAsyncMsg::DirListed { path: abs, entries });
                    }
                }
                Err(e) => {
                    let _ = tx.send(SftpAsyncMsg::OpError(format!("重命名失败: {e}")));
                }
            }
            wake();
        });
    }
}
