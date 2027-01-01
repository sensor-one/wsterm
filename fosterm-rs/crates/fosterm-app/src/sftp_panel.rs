//! SFTP side panel with real-time EMA speed/ETA progress display and
//! panel-scoped duplicate-file conflict confirmation dialog.

use egui::{Color32, Pos2, ProgressBar, Rect, RichText, ScrollArea, Vec2};
use fosterm_core::sftp_policy::{
    compute_centered_rect, format_byte_size, format_transfer_progress, join_remote_path,
    ConflictAction, ExistingEntry, Rect2D, TransferCandidate, TransferDirection,
};
use fosterm_net::sftp::SftpClientHandle;
use fosterm_net::{RemoteDirEntry, TransferProgressUpdate};
use std::collections::HashMap;
use std::path::PathBuf;
use std::sync::atomic::{AtomicBool, Ordering};
use std::sync::Arc;
use tokio::sync::mpsc;
use uuid::Uuid;

pub enum SftpUiResult {
    Listed {
        path: String,
        entries: Vec<RemoteDirEntry>,
    },
    StatChecked {
        remote_dir: String,
        candidates: Vec<TransferCandidate>,
        existing: HashMap<String, ExistingEntry>,
    },
    Error(String),
    Refresh,
}

#[derive(Debug, Clone)]
pub struct PendingConflictBatch {
    pub direction: TransferDirection,
    pub target_dir: String,
    pub candidates: Vec<TransferCandidate>,
    pub existing: HashMap<String, ExistingEntry>,
    pub current_index: usize,
    pub apply_all: Option<ConflictAction>,
    pub apply_all_checked: bool,
    pub approved_tasks: Vec<(TransferCandidate, bool)>, // (candidate, allow_overwrite)
}

pub struct SftpPanelState {
    pub handle: Option<SftpClientHandle>,
    pub current_path: String,
    pub path_input: String,
    pub entries: Vec<RemoteDirEntry>,
    pub selected: Option<String>,
    pub loading: bool,
    pub status_msg: String,
    pub new_dir_modal: Option<String>,
    pub rename_modal: Option<(String, String)>,
    pub active_transfer: Option<TransferProgressUpdate>,
    pub active_cancel: Option<Arc<AtomicBool>>,
    pub pending_conflict: Option<PendingConflictBatch>,
    pub result_tx: mpsc::UnboundedSender<SftpUiResult>,
    pub result_rx: mpsc::UnboundedReceiver<SftpUiResult>,
    pub progress_tx: mpsc::UnboundedSender<TransferProgressUpdate>,
    pub progress_rx: mpsc::UnboundedReceiver<TransferProgressUpdate>,
}

impl Default for SftpPanelState {
    fn default() -> Self {
        let (result_tx, result_rx) = mpsc::unbounded_channel();
        let (progress_tx, progress_rx) = mpsc::unbounded_channel();
        Self {
            handle: None,
            current_path: "~".to_string(),
            path_input: "~".to_string(),
            entries: Vec::new(),
            selected: None,
            loading: false,
            status_msg: String::new(),
            new_dir_modal: None,
            rename_modal: None,
            active_transfer: None,
            active_cancel: None,
            pending_conflict: None,
            result_tx,
            result_rx,
            progress_tx,
            progress_rx,
        }
    }
}

impl SftpPanelState {
    pub fn poll_events(&mut self, rt: &tokio::runtime::Handle, on_wake: Arc<dyn Fn() + Send + Sync>) {
        while let Ok(res) = self.result_rx.try_recv() {
            match res {
                SftpUiResult::Listed { path, entries } => {
                    self.loading = false;
                    self.current_path = path.clone();
                    self.path_input = path;
                    self.entries = entries;
                    self.status_msg.clear();
                }
                SftpUiResult::StatChecked {
                    remote_dir,
                    candidates,
                    existing,
                } => {
                    self.loading = false;
                    self.begin_conflict_resolution(
                        TransferDirection::Upload,
                        remote_dir,
                        candidates,
                        existing,
                        rt,
                        on_wake.clone(),
                    );
                }
                SftpUiResult::Error(err) => {
                    self.loading = false;
                    self.status_msg = format!("Error: {err}");
                }
                SftpUiResult::Refresh => {
                    let path = self.current_path.clone();
                    self.request_list_dir(rt, &path, on_wake.clone());
                }
            }
        }

        while let Ok(prog) = self.progress_rx.try_recv() {
            let finished = prog.finished;
            let is_upload = prog.direction == TransferDirection::Upload;
            if let Some(err) = &prog.error {
                self.status_msg = format!("Transfer failed: {err}");
            } else if finished {
                self.status_msg = format!("Completed: {}", prog.file_name);
            }
            self.active_transfer = if finished { None } else { Some(prog) };
            if finished {
                self.active_cancel = None;
                if is_upload {
                    let path = self.current_path.clone();
                    self.request_list_dir(rt, &path, on_wake.clone());
                }
            }
        }
    }

    pub fn request_list_dir(
        &mut self,
        rt: &tokio::runtime::Handle,
        path: &str,
        on_wake: Arc<dyn Fn() + Send + Sync>,
    ) {
        let Some(handle) = self.handle.clone() else {
            return;
        };
        self.loading = true;
        let path = path.to_string();
        let tx = self.result_tx.clone();
        rt.spawn(async move {
            match handle.list_dir(&path).await {
                Ok((abs, entries)) => {
                    let _ = tx.send(SftpUiResult::Listed { path: abs, entries });
                }
                Err(err) => {
                    let _ = tx.send(SftpUiResult::Error(err.to_string()));
                }
            }
            on_wake();
        });
    }

    fn begin_conflict_resolution(
        &mut self,
        direction: TransferDirection,
        target_dir: String,
        candidates: Vec<TransferCandidate>,
        existing: HashMap<String, ExistingEntry>,
        rt: &tokio::runtime::Handle,
        on_wake: Arc<dyn Fn() + Send + Sync>,
    ) {
        let mut batch = PendingConflictBatch {
            direction,
            target_dir,
            candidates,
            existing,
            current_index: 0,
            apply_all: None,
            apply_all_checked: false,
            approved_tasks: Vec::new(),
        };
        self.advance_conflict_batch(&mut batch);
        if batch.current_index >= batch.candidates.len() {
            self.dispatch_approved_batch(batch, rt, on_wake);
        } else {
            self.pending_conflict = Some(batch);
        }
    }

    fn advance_conflict_batch(&self, batch: &mut PendingConflictBatch) {
        while batch.current_index < batch.candidates.len() {
            let cand = &batch.candidates[batch.current_index];
            if let Some(ex) = batch.existing.get(&cand.file_name) {
                let type_mismatch = cand.is_dir != ex.is_dir;
                match batch.apply_all {
                    Some(ConflictAction::Skip) => {
                        batch.current_index += 1;
                        continue;
                    }
                    Some(ConflictAction::Overwrite) if !type_mismatch => {
                        batch.approved_tasks.push((cand.clone(), true));
                        batch.current_index += 1;
                        continue;
                    }
                    _ => {
                        // Pause and prompt the user inside the SFTP panel.
                        return;
                    }
                }
            } else {
                batch.approved_tasks.push((cand.clone(), false));
                batch.current_index += 1;
            }
        }
    }

    fn dispatch_approved_batch(
        &mut self,
        batch: PendingConflictBatch,
        rt: &tokio::runtime::Handle,
        on_wake: Arc<dyn Fn() + Send + Sync>,
    ) {
        let Some(handle) = self.handle.clone() else {
            return;
        };
        if batch.approved_tasks.is_empty() {
            self.status_msg = "No files queued.".to_string();
            return;
        }
        let cancel = Arc::new(AtomicBool::new(false));
        self.active_cancel = Some(cancel.clone());
        let progress_tx = self.progress_tx.clone();
        let target_dir = batch.target_dir.clone();
        let direction = batch.direction;
        let tasks = batch.approved_tasks;

        rt.spawn(async move {
            for (cand, allow_overwrite) in tasks {
                if cancel.load(Ordering::Acquire) {
                    break;
                }
                if cand.is_dir {
                    continue;
                }
                let task_id = Uuid::new_v4().to_string();
                match direction {
                    TransferDirection::Upload => {
                        let remote = join_remote_path(&target_dir, &cand.file_name);
                        let local = PathBuf::from(&cand.source_path);
                        let _ = handle
                            .upload_file(
                                task_id,
                                &local,
                                &remote,
                                allow_overwrite,
                                cancel.clone(),
                                progress_tx.clone(),
                                on_wake.clone(),
                            )
                            .await;
                    }
                    TransferDirection::Download => {
                        let local = PathBuf::from(&target_dir).join(&cand.file_name);
                        let _ = handle
                            .download_file(
                                task_id,
                                &cand.source_path,
                                &local,
                                allow_overwrite,
                                cancel.clone(),
                                progress_tx.clone(),
                                on_wake.clone(),
                            )
                            .await;
                    }
                }
            }
        });
    }

    /// Render the SFTP side panel inside `ui`.
    pub fn show(
        &mut self,
        ui: &mut egui::Ui,
        rt: &tokio::runtime::Handle,
        ssh_connected: bool,
        ssh_cwd: Option<&str>,
        on_connect_sftp: &mut bool,
        on_wake: Arc<dyn Fn() + Send + Sync>,
    ) {
        let panel_rect = ui.max_rect();

        if self.handle.is_none() {
            ui.vertical_centered(|ui| {
                ui.add_space(40.0);
                if ssh_connected {
                    ui.label("SFTP 按需连接模式（兼容思科/华为等纯 SSH 网络设备）");
                    ui.add_space(8.0);
                    if ui.button("连接 SFTP").clicked() {
                        *on_connect_sftp = true;
                        self.loading = true;
                        self.status_msg = "正在连接 SFTP...".into();
                    }
                } else {
                    ui.label("请先打开或切换到已连接的 SSH 会话标签页。");
                }
                if !self.status_msg.is_empty() {
                    ui.add_space(8.0);
                    ui.colored_label(Color32::from_rgb(229, 192, 123), &self.status_msg);
                }
            });
            return;
        }

        // Toolbar row: Home / Up / Refresh / Locate SSH CWD / Upload / Download / MkDir.
        ui.horizontal_wrapped(|ui| {
            if ui.small_button("🏠").on_hover_text("主目录 (~)").clicked() {
                self.request_list_dir(rt, "~", on_wake.clone());
            }
            if ui.small_button("⬆").on_hover_text("上级目录").clicked() {
                let parent = parent_posix_dir(&self.current_path);
                self.request_list_dir(rt, &parent, on_wake.clone());
            }
            if ui.small_button("🔄").on_hover_text("刷新").clicked() {
                let p = self.current_path.clone();
                self.request_list_dir(rt, &p, on_wake.clone());
            }
            if ui
                .small_button("🎯")
                .on_hover_text("定位到 SSH 终端当前目录")
                .clicked()
            {
                if let Some(cwd) = ssh_cwd {
                    self.request_list_dir(rt, cwd, on_wake.clone());
                } else {
                    self.status_msg = "尚未探测到 SSH 当前目录".into();
                }
            }
            if ui.small_button("⬆上传").clicked() {
                if let Some(files) = rfd::FileDialog::new().pick_files() {
                    let mut candidates = Vec::new();
                    let mut names = Vec::new();
                    for f in files {
                        if let Ok(meta) = std::fs::metadata(&f) {
                            let name = f
                                .file_name()
                                .map(|n| n.to_string_lossy().into_owned())
                                .unwrap_or_default();
                            if !name.is_empty() {
                                names.push(name.clone());
                                candidates.push(TransferCandidate {
                                    source_path: f.display().to_string(),
                                    file_name: name,
                                    is_dir: meta.is_dir(),
                                    size: meta.len(),
                                    modified: meta.modified().ok().map(chrono::DateTime::from),
                                });
                            }
                        }
                    }
                    if !candidates.is_empty() {
                        if let Some(handle) = self.handle.clone() {
                            self.loading = true;
                            let remote_dir = self.current_path.clone();
                            let tx = self.result_tx.clone();
                            let wake = on_wake.clone();
                            rt.spawn(async move {
                                match handle.stat_existing_in_dir(&remote_dir, &names).await {
                                    Ok(existing) => {
                                        let _ = tx.send(SftpUiResult::StatChecked {
                                            remote_dir,
                                            candidates,
                                            existing,
                                        });
                                    }
                                    Err(err) => {
                                        let _ = tx.send(SftpUiResult::Error(format!(
                                            "远端重名校验失败，已暂停上传以防误覆盖：{err}"
                                        )));
                                    }
                                }
                                wake();
                            });
                        }
                    }
                }
            }
            if ui.small_button("⬇下载").clicked() {
                if let Some(sel_name) = self.selected.clone() {
                    if let Some(entry) = self.entries.iter().find(|e| e.name == sel_name).cloned() {
                        if !entry.is_dir {
                            if let Some(save_dir) = rfd::FileDialog::new().pick_folder() {
                                let remote_path = join_remote_path(&self.current_path, &entry.name);
                                let cand = TransferCandidate {
                                    source_path: remote_path,
                                    file_name: entry.name.clone(),
                                    is_dir: false,
                                    size: entry.size,
                                    modified: entry.modified,
                                };
                                let mut existing = HashMap::new();
                                let local_target = save_dir.join(&entry.name);
                                if let Ok(meta) = std::fs::metadata(&local_target) {
                                    existing.insert(
                                        entry.name.clone(),
                                        ExistingEntry {
                                            is_dir: meta.is_dir(),
                                            is_symlink: meta.file_type().is_symlink(),
                                            size: meta.len(),
                                            modified: meta.modified().ok().map(chrono::DateTime::from),
                                        },
                                    );
                                }
                                self.begin_conflict_resolution(
                                    TransferDirection::Download,
                                    save_dir.display().to_string(),
                                    vec![cand],
                                    existing,
                                    rt,
                                    on_wake.clone(),
                                );
                            }
                        }
                    }
                }
            }
            if ui.small_button("+目录").clicked() {
                self.new_dir_modal = Some(String::new());
            }
        });

        // Path input bar.
        ui.horizontal(|ui| {
            let resp = ui.add(
                egui::TextEdit::singleline(&mut self.path_input)
                    .desired_width(ui.available_width() - 36.0),
            );
            if resp.lost_focus() && ui.input(|i| i.key_pressed(egui::Key::Enter)) {
                let p = self.path_input.trim().to_string();
                self.request_list_dir(rt, &p, on_wake.clone());
            }
            if ui.small_button("Go").clicked() {
                let p = self.path_input.trim().to_string();
                self.request_list_dir(rt, &p, on_wake.clone());
            }
        });

        // Active transfer progress bar with real-time percentage + EMA speed + ETA.
        if let Some(prog) = self.active_transfer.clone() {
            ui.add_space(4.0);
            egui::Frame::group(ui.style()).show(ui, |ui| {
                ui.horizontal(|ui| {
                    let icon = match prog.direction {
                        TransferDirection::Upload => "⬆",
                        TransferDirection::Download => "⬇",
                    };
                    ui.label(RichText::new(format!("{icon} {}", prog.file_name)).strong());
                    ui.with_layout(egui::Layout::right_to_left(egui::Align::Center), |ui| {
                        if ui.small_button("取消").clicked() {
                            if let Some(c) = &self.active_cancel {
                                c.store(true, Ordering::Release);
                            }
                        }
                    });
                });
                let compact = ui.available_width() < 260.0;
                let text = format_transfer_progress(
                    prog.percent,
                    prog.transferred,
                    prog.total,
                    prog.speed_bps,
                    prog.eta_secs,
                    compact,
                );
                let frac = match prog.total {
                    Some(_) => (prog.percent as f32 / 100.0).clamp(0.0, 1.0),
                    None => 0.5,
                };
                ui.add(
                    ProgressBar::new(frac)
                        .text(text)
                        .animate(prog.total.is_none()),
                );
            });
        }

        if !self.status_msg.is_empty() {
            ui.label(RichText::new(&self.status_msg).small().color(Color32::from_rgb(160, 200, 255)));
        }
        ui.separator();

        // Remote file list.
        let mut enter_dir: Option<String> = None;
        let mut delete_target: Option<(String, bool)> = None;
        ScrollArea::vertical().auto_shrink([false; 2]).show(ui, |ui| {
            for entry in &self.entries {
                let is_sel = self.selected.as_deref() == Some(entry.name.as_str());
                let icon = if entry.is_dir {
                    "📁"
                } else if entry.is_symlink {
                    "🔗"
                } else {
                    "📄"
                };
                let size_str = if entry.is_dir {
                    String::new()
                } else {
                    format_byte_size(entry.size)
                };
                let row_text = if size_str.is_empty() {
                    format!("{icon} {}", entry.name)
                } else {
                    format!("{icon} {}  ({})", entry.name, size_str)
                };

                let resp = ui.selectable_label(is_sel, row_text);
                if resp.clicked() {
                    self.selected = Some(entry.name.clone());
                }
                if resp.double_clicked() && entry.is_dir {
                    enter_dir = Some(join_remote_path(&self.current_path, &entry.name));
                }
                resp.context_menu(|ui| {
                    if ui.button("重命名").clicked() {
                        self.rename_modal = Some((entry.name.clone(), entry.name.clone()));
                        ui.close();
                    }
                    if ui.button("删除").clicked() {
                        delete_target = Some((
                            join_remote_path(&self.current_path, &entry.name),
                            entry.is_dir,
                        ));
                        ui.close();
                    }
                });
            }
        });

        if let Some(dir) = enter_dir {
            self.request_list_dir(rt, &dir, on_wake.clone());
        }
        if let Some((path, is_dir)) = delete_target {
            if let Some(handle) = self.handle.clone() {
                let tx = self.result_tx.clone();
                let wake = on_wake.clone();
                rt.spawn(async move {
                    let res = if is_dir {
                        handle.remove_dir(&path).await
                    } else {
                        handle.remove_file(&path).await
                    };
                    match res {
                        Ok(()) => {
                            let _ = tx.send(SftpUiResult::Refresh);
                        }
                        Err(e) => {
                            let _ = tx.send(SftpUiResult::Error(e.to_string()));
                        }
                    }
                    wake();
                });
            }
        }

        // Panel-scoped MkDir popup.
        if let Some(mut name) = self.new_dir_modal.take() {
            let mut keep = true;
            let pos = center_in_panel(panel_rect, ui.ctx().content_rect(), 250.0, 100.0);
            egui::Window::new("新建远端目录")
                .fixed_pos(pos)
                .fixed_size(Vec2::new(250.0, 90.0))
                .collapsible(false)
                .show(ui.ctx(), |ui| {
                    ui.text_edit_singleline(&mut name);
                    ui.horizontal(|ui| {
                        if ui.button("创建").clicked() && !name.trim().is_empty() {
                            if let Some(handle) = self.handle.clone() {
                                let full = join_remote_path(&self.current_path, name.trim());
                                let tx = self.result_tx.clone();
                                let wake = on_wake.clone();
                                rt.spawn(async move {
                                    match handle.mkdir(&full).await {
                                        Ok(()) => {
                                            let _ = tx.send(SftpUiResult::Refresh);
                                        }
                                        Err(e) => {
                                            let _ = tx.send(SftpUiResult::Error(e.to_string()));
                                        }
                                    }
                                    wake();
                                });
                            }
                            keep = false;
                        }
                        if ui.button("取消").clicked() {
                            keep = false;
                        }
                    });
                });
            if keep {
                self.new_dir_modal = Some(name);
            }
        }

        // Panel-scoped Rename popup.
        if let Some((old_name, mut new_name)) = self.rename_modal.take() {
            let mut keep = true;
            let pos = center_in_panel(panel_rect, ui.ctx().content_rect(), 250.0, 100.0);
            egui::Window::new("重命名")
                .fixed_pos(pos)
                .fixed_size(Vec2::new(250.0, 90.0))
                .collapsible(false)
                .show(ui.ctx(), |ui| {
                    ui.text_edit_singleline(&mut new_name);
                    ui.horizontal(|ui| {
                        if ui.button("确定").clicked() && !new_name.trim().is_empty() {
                            if let Some(handle) = self.handle.clone() {
                                let old_p = join_remote_path(&self.current_path, &old_name);
                                let new_p = join_remote_path(&self.current_path, new_name.trim());
                                let tx = self.result_tx.clone();
                                let wake = on_wake.clone();
                                rt.spawn(async move {
                                    match handle.rename(&old_p, &new_p).await {
                                        Ok(()) => {
                                            let _ = tx.send(SftpUiResult::Refresh);
                                        }
                                        Err(e) => {
                                            let _ = tx.send(SftpUiResult::Error(e.to_string()));
                                        }
                                    }
                                    wake();
                                });
                            }
                            keep = false;
                        }
                        if ui.button("取消").clicked() {
                            keep = false;
                        }
                    });
                });
            if keep {
                self.rename_modal = Some((old_name, new_name));
            }
        }

        // Panel-scoped upload/download conflict confirmation dialog!
        // Always anchored strictly inside the SFTP panel rectangle (never center of entire MainWindow).
        if let Some(mut batch) = self.pending_conflict.take() {
            let cand = batch.candidates[batch.current_index].clone();
            let ex = batch.existing.get(&cand.file_name).cloned();
            if let Some(ex) = ex {
                let type_mismatch = cand.is_dir != ex.is_dir;
                let dlg_w = (panel_rect.width() - 16.0).clamp(240.0, 400.0);
                let dlg_h = 210.0;
                let pos = center_in_panel(panel_rect, ui.ctx().content_rect(), dlg_w, dlg_h);

                let mut chosen: Option<ConflictAction> = None;
                egui::Window::new("文件已存在")
                    .fixed_pos(pos)
                    .fixed_size(Vec2::new(dlg_w, dlg_h))
                    .collapsible(false)
                    .resizable(false)
                    .show(ui.ctx(), |ui| {
                        let dir_label = match batch.direction {
                            TransferDirection::Upload => "上传",
                            TransferDirection::Download => "下载",
                        };
                        ui.label(format!(
                            "目标路径已存在同名条目 \"{}\"，是否覆盖？（{}）",
                            cand.file_name, dir_label
                        ));
                        ui.add_space(4.0);
                        egui::Frame::group(ui.style()).show(ui, |ui| {
                            ui.label(format!(
                                "源文件：{}",
                                format_byte_size(cand.size)
                            ));
                            ui.label(format!(
                                "已存在：{}",
                                format_byte_size(ex.size)
                            ));
                        });
                        if batch.candidates.len() - batch.current_index > 1 {
                            ui.checkbox(&mut batch.apply_all_checked, "对后续同名冲突应用此操作");
                        }
                        ui.add_space(6.0);
                        ui.horizontal(|ui| {
                            if !type_mismatch && ui.button("覆盖").clicked() {
                                chosen = Some(ConflictAction::Overwrite);
                            }
                            if ui.button("跳过").clicked() {
                                chosen = Some(ConflictAction::Skip);
                            }
                            if ui.button("取消").clicked() {
                                chosen = Some(ConflictAction::Cancel);
                            }
                        });
                    });

                if let Some(act) = chosen {
                    match act {
                        ConflictAction::Cancel => {
                            self.status_msg = "已取消传输".into();
                        }
                        ConflictAction::Skip => {
                            if batch.apply_all_checked {
                                batch.apply_all = Some(ConflictAction::Skip);
                            }
                            batch.current_index += 1;
                            self.advance_conflict_batch(&mut batch);
                            if batch.current_index >= batch.candidates.len() {
                                self.dispatch_approved_batch(batch, rt, on_wake);
                            } else {
                                self.pending_conflict = Some(batch);
                            }
                        }
                        ConflictAction::Overwrite => {
                            if batch.apply_all_checked {
                                batch.apply_all = Some(ConflictAction::Overwrite);
                            }
                            batch.approved_tasks.push((cand, true));
                            batch.current_index += 1;
                            self.advance_conflict_batch(&mut batch);
                            if batch.current_index >= batch.candidates.len() {
                                self.dispatch_approved_batch(batch, rt, on_wake);
                            } else {
                                self.pending_conflict = Some(batch);
                            }
                        }
                    }
                } else {
                    self.pending_conflict = Some(batch);
                }
            }
        }
    }
}

fn center_in_panel(panel: Rect, screen: Rect, w: f32, h: f32) -> Pos2 {
    let r = compute_centered_rect(
        Rect2D {
            x: panel.left(),
            y: panel.top(),
            w: panel.width(),
            h: panel.height(),
        },
        w,
        h,
        Rect2D {
            x: screen.left(),
            y: screen.top(),
            w: screen.width(),
            h: screen.height(),
        },
    );
    Pos2::new(r.x, r.y)
}

fn parent_posix_dir(path: &str) -> String {
    let trimmed = path.trim_end_matches('/');
    if trimmed.is_empty() || trimmed == "/" {
        return "/".to_string();
    }
    match trimmed.rsplit_once('/') {
        Some(("", _)) => "/".to_string(),
        Some((p, _)) => p.to_string(),
        None => "~".to_string(),
    }
}
