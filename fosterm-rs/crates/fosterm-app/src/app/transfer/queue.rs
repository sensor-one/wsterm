//! Per-pane SFTP batch transfer queue state machine & recursive local directory walker (Task 4.2).
//!
//! Decoupled from Win32 UI so every transition (enqueue, progress, pause, resume, cancel,
//! retry failed, clear completed, and recursive directory expansion) is unit-tested cleanly.

use fosterm_core::sftp_policy::{format_transfer_progress, join_remote_path, TransferDirection};
use fosterm_net::sftp::TransferControl;
use fosterm_net::TransferProgressUpdate;
use std::path::{Path, PathBuf};
use std::sync::atomic::Ordering;
use uuid::Uuid;

#[derive(Debug, Clone, PartialEq, Eq)]
pub enum QueueItemStatus {
    Pending,
    Running,
    Paused,
    Completed,
    Failed(String),
    Cancelled,
}

impl QueueItemStatus {
    pub fn label(&self) -> String {
        match self {
            QueueItemStatus::Pending => "等待中".to_string(),
            QueueItemStatus::Running => "传输中".to_string(),
            QueueItemStatus::Paused => "已暂停".to_string(),
            QueueItemStatus::Completed => "已完成".to_string(),
            QueueItemStatus::Failed(e) => format!("失败: {e}"),
            QueueItemStatus::Cancelled => "已取消".to_string(),
        }
    }
}

#[derive(Debug, Clone)]
pub struct QueueItem {
    pub id: String,
    pub checkpoint: std::sync::Arc<tokio::sync::Mutex<fosterm_net::sftp::TransferResume>>,
    pub direction: TransferDirection,
    pub file_name: String,
    pub local_path: PathBuf,
    pub remote_path: String,
    pub allow_overwrite: bool,
    pub status: QueueItemStatus,
    pub percent: u8,
    pub transferred: u64,
    pub total: Option<u64>,
    pub speed_bps: Option<f64>,
    pub eta_secs: Option<u64>,
}

impl QueueItem {
    pub fn expand_upload(task: &fosterm_core::sftp_policy::PlannedTransfer) -> std::io::Result<Vec<Self>> {
        let files = expand_local_upload_entry(Path::new(&task.local_path), &task.remote_path)?;
        Ok(files.into_iter().map(|(local, remote, size)| {
            let name = local.file_name().map(|n| n.to_string_lossy().into_owned())
                .unwrap_or_else(|| remote.clone());
            Self::new(TransferDirection::Upload, name, local, remote, task.allow_overwrite, Some(size))
        }).collect())
    }

    // Some failures (open, stat, preflight cancellation) precede the first progress event.
    pub fn failure(&self, error: String) -> TransferProgressUpdate {
        TransferProgressUpdate {
            task_id: self.id.clone(),
            direction: self.direction,
            file_name: self.file_name.clone(),
            local_path: self.local_path.display().to_string(),
            remote_path: self.remote_path.clone(),
            percent: self.percent,
            transferred: self.transferred,
            total: self.total,
            speed_bps: None,
            eta_secs: None,
            finished: true,
            error: Some(error),
        }
    }

    pub fn new(
        direction: TransferDirection,
        file_name: String,
        local_path: PathBuf,
        remote_path: String,
        allow_overwrite: bool,
        total: Option<u64>,
    ) -> Self {
        Self {
            id: Uuid::new_v4().to_string(),
            checkpoint: Default::default(),
            direction,
            file_name,
            local_path,
            remote_path,
            allow_overwrite,
            status: QueueItemStatus::Pending,
            percent: 0,
            transferred: 0,
            total,
            speed_bps: None,
            eta_secs: None,
        }
    }
}

pub struct SftpTransferQueue {
    pub items: Vec<QueueItem>,
    pub worker_running: bool,
    pub paused: bool,
    pub control: TransferControl,
}

impl SftpTransferQueue {
    pub fn new() -> Self {
        Self {
            items: Vec::new(),
            worker_running: false,
            paused: false,
            control: TransferControl::new(),
        }
    }

    pub fn enqueue(&mut self, batch: Vec<QueueItem>) {
        self.items.extend(batch);
    }

    /// Take the next `Pending` item and mark it `Running`, returning a clone for the async worker.
    pub fn take_next_pending(&mut self) -> Option<QueueItem> {
        if self.worker_running || self.paused {
            return None;
        }
        let item = self
            .items
            .iter_mut()
            .find(|i| matches!(i.status, QueueItemStatus::Pending))?;
        item.status = QueueItemStatus::Running;
        item.percent = 0;
        item.transferred = 0;
        item.speed_bps = None;
        item.eta_secs = None;
        self.worker_running = true;
        self.control = TransferControl::new();
        self.control.pause.store(self.paused, Ordering::Release);
        Some(item.clone())
    }

    pub fn apply_progress(&mut self, upd: &TransferProgressUpdate) {
        if let Some(item) = self.items.iter_mut().find(|i| i.id == upd.task_id) {
            item.percent = upd.percent;
            item.transferred = upd.transferred;
            item.total = upd.total;
            item.speed_bps = upd.speed_bps;
            item.eta_secs = upd.eta_secs;
            if upd.finished {
                item.status = match upd.error.as_ref() {
                    Some(e) if e.to_ascii_lowercase().contains("cancel") => {
                        QueueItemStatus::Cancelled
                    }
                    Some(e) => QueueItemStatus::Failed(e.clone()),
                    None => QueueItemStatus::Completed,
                };
            } else {
                item.status = if self.paused {
                    QueueItemStatus::Paused
                } else {
                    QueueItemStatus::Running
                };
            }
        }
        if upd.finished {
            self.worker_running = false;
        }
    }

    pub fn toggle_pause(&mut self) -> bool {
        self.paused = !self.paused;
        self.control.pause.store(self.paused, Ordering::Release);
        for item in &mut self.items {
            if self.paused && matches!(item.status, QueueItemStatus::Running) {
                item.status = QueueItemStatus::Paused;
            } else if !self.paused && matches!(item.status, QueueItemStatus::Paused) {
                item.status = QueueItemStatus::Running;
            }
        }
        self.paused
    }

    pub fn interrupt(&mut self) {
        self.control.interrupted.store(true, Ordering::Release);
        self.control = TransferControl::new();
        self.paused = false;
        self.worker_running = false;
        for item in &mut self.items {
            if matches!(item.status, QueueItemStatus::Running | QueueItemStatus::Pending | QueueItemStatus::Paused) {
                item.status = QueueItemStatus::Failed("连接中断，重连后可重试".into());
            }
        }
    }

    pub fn cancel_all(&mut self) {
        self.paused = false;
        self.control.pause.store(false, Ordering::Release);
        self.control.cancel.store(true, Ordering::Release);
        for item in &mut self.items {
            if matches!(
                item.status,
                QueueItemStatus::Pending | QueueItemStatus::Running | QueueItemStatus::Paused
            ) {
                item.status = QueueItemStatus::Cancelled;
            }
        }
    }

    /// Re-queue all failed (and optionally cancelled) items back to `Pending`.
    pub fn retry_failed(&mut self) -> usize {
        let mut count = 0usize;
        for item in &mut self.items {
            if matches!(item.status, QueueItemStatus::Failed(_)) {
                item.status = QueueItemStatus::Pending;
                item.percent = 0;
                item.transferred = 0;
                item.speed_bps = None;
                item.eta_secs = None;
                count += 1;
            }
        }
        if count > 0 {
            self.paused = false;
            self.control.pause.store(false, Ordering::Release);
        }
        count
    }

    pub fn clear_finished(&mut self) {
        self.items.retain(|i| {
            !matches!(
                i.status,
                QueueItemStatus::Completed | QueueItemStatus::Cancelled
            )
        });
    }

    pub fn has_active_work(&self) -> bool {
        self.worker_running
            || self.items.iter().any(|i| {
                matches!(
                    i.status,
                    QueueItemStatus::Pending | QueueItemStatus::Running | QueueItemStatus::Paused
                )
            })
    }

    pub fn failed_count(&self) -> usize {
        self.items
            .iter()
            .filter(|i| matches!(i.status, QueueItemStatus::Failed(_)))
            .count()
    }

    pub fn active_item(&self) -> Option<&QueueItem> {
        self.items
            .iter()
            .find(|i| matches!(i.status, QueueItemStatus::Running | QueueItemStatus::Paused))
    }

    pub fn summary_line(&self) -> Option<String> {
        if self.items.is_empty() {
            return None;
        }
        let total = self.items.len();
        let done = self
            .items
            .iter()
            .filter(|i| matches!(i.status, QueueItemStatus::Completed))
            .count();
        let failed = self.failed_count();

        if let Some(cur) = self.active_item() {
            let arrow = match cur.direction {
                TransferDirection::Upload => "↑",
                TransferDirection::Download => "↓",
            };
            let state_tag = if self.paused { "[已暂停] " } else { "" };
            let prog = format_transfer_progress(
                cur.percent,
                cur.transferred,
                cur.total,
                cur.speed_bps,
                cur.eta_secs,
                true,
            );
            return Some(format!(
                "{state_tag}[{}/{}] {arrow} {}  {prog}",
                (done + 1).min(total),
                total,
                cur.file_name
            ));
        }

        if failed > 0 {
            Some(format!(
                "队列结束：成功 {done}/{total}，失败 {failed}（可点「重试」）"
            ))
        } else {
            Some(format!("队列完成：{done}/{total} 项成功"))
        }
    }
}

/// Recursively expand a local file or directory into `(local_file_path, target_remote_path, file_size)`.
pub fn expand_local_upload_entry(
    local_root: &Path,
    remote_target_root: &str,
) -> std::io::Result<Vec<(PathBuf, String, u64)>> {
    let meta = std::fs::metadata(local_root)?;
    if meta.is_file() {
        return Ok(vec![(
            local_root.to_path_buf(),
            remote_target_root.to_string(),
            meta.len(),
        )]);
    }
    let mut out = Vec::new();
    let mut stack: Vec<(PathBuf, String)> = vec![(
        local_root.to_path_buf(),
        remote_target_root.to_string(),
    )];
    while let Some((cur_local, cur_remote)) = stack.pop() {
        let mut children: Vec<_> = std::fs::read_dir(&cur_local)?
            .filter_map(|e| e.ok())
            .collect();
        children.sort_by_key(|e| e.file_name());
        for entry in children {
            let p = entry.path();
            let ft = entry.file_type()?;
            if ft.is_symlink() {
                continue;
            }
            let name = entry.file_name().to_string_lossy().into_owned();
            let child_remote = join_remote_path(&cur_remote, &name);
            if ft.is_dir() {
                stack.push((p, child_remote));
            } else if ft.is_file() {
                let sz = entry.metadata().map(|m| m.len()).unwrap_or(0);
                out.push((p, child_remote, sz));
            }
        }
    }
    Ok(out)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn retry_after_disconnect_preserves_task_and_revokes_old_control() {
        let mut queue = SftpTransferQueue::new();
        queue.enqueue(vec![QueueItem::new(TransferDirection::Download, "a".into(),
            "a".into(), "/a".into(), false, Some(100))]);
        let active = queue.take_next_pending().unwrap();
        let old = queue.control.clone();
        queue.toggle_pause();
        queue.interrupt();
        assert!(old.is_cancelled());
        assert!(!old.cancel.load(Ordering::Acquire));
        assert!(!queue.worker_running);
        assert_eq!(queue.retry_failed(), 1);
        let retry = queue.take_next_pending().unwrap();
        assert!(std::sync::Arc::ptr_eq(&active.checkpoint, &retry.checkpoint));
        assert_eq!(active.id, retry.id);
        assert!(!retry.allow_overwrite);
        assert!(!queue.control.is_cancelled());
    }

    #[test]
    fn queue_lifecycle_pause_fail_retry_and_clear() {
        let mut q = SftpTransferQueue::new();
        q.enqueue(vec![
            QueueItem::new(
                TransferDirection::Upload,
                "a.txt".into(),
                PathBuf::from("a.txt"),
                "/srv/a.txt".into(),
                true,
                Some(100),
            ),
            QueueItem::new(
                TransferDirection::Download,
                "b.bin".into(),
                PathBuf::from("b.bin"),
                "/srv/b.bin".into(),
                false,
                Some(200),
            ),
        ]);
        assert!(q.has_active_work());

        let first = q.take_next_pending().unwrap();
        assert_eq!(first.file_name, "a.txt");
        assert!(q.toggle_pause());
        assert!(matches!(q.items[0].status, QueueItemStatus::Paused));
        assert!(!q.toggle_pause());
        assert!(matches!(q.items[0].status, QueueItemStatus::Running));

        // Fail first item
        q.apply_progress(&TransferProgressUpdate {
            task_id: first.id.clone(),
            direction: TransferDirection::Upload,
            file_name: "a.txt".into(),
            local_path: "a.txt".into(),
            remote_path: "/srv/a.txt".into(),
            percent: 50,
            transferred: 50,
            total: Some(100),
            speed_bps: Some(1024.0),
            eta_secs: Some(1),
            finished: true,
            error: Some("network drop".into()),
        });
        assert_eq!(q.failed_count(), 1);
        assert!(!q.worker_running);

        // Complete second item
        let second = q.take_next_pending().unwrap();
        assert_eq!(second.file_name, "b.bin");
        q.apply_progress(&TransferProgressUpdate {
            task_id: second.id.clone(),
            direction: TransferDirection::Download,
            file_name: "b.bin".into(),
            local_path: "b.bin".into(),
            remote_path: "/srv/b.bin".into(),
            percent: 100,
            transferred: 200,
            total: Some(200),
            speed_bps: Some(2048.0),
            eta_secs: Some(0),
            finished: true,
            error: None,
        });

        // Retry failed -> re-queues ONLY `a.txt`
        assert_eq!(q.retry_failed(), 1);
        assert_eq!(q.failed_count(), 0);
        let retried = q.take_next_pending().unwrap();
        assert_eq!(retried.file_name, "a.txt");

        q.clear_finished();
        assert_eq!(q.items.len(), 1);
    }

    #[test]
    fn recursive_local_walk_preserves_nested_remote_paths() {
        let root = std::env::temp_dir().join(format!("fosterm_walk_{}", Uuid::new_v4().simple()));
        let sub = root.join("sub").join("deep");
        std::fs::create_dir_all(&sub).unwrap();
        std::fs::write(root.join("root.txt"), b"123").unwrap();
        std::fs::write(sub.join("leaf.cfg"), b"hello").unwrap();

        let task = fosterm_core::sftp_policy::PlannedTransfer {
            direction: TransferDirection::Upload, local_path: root.display().to_string(),
            remote_path: "/remote/pkg".into(), is_dir: true, allow_overwrite: false,
        };
        let items = QueueItem::expand_upload(&task).unwrap();
        assert_eq!(items.len(), 2);
        assert!(items.iter().all(|i| !i.allow_overwrite));
        let mut queue = SftpTransferQueue::new();
        queue.enqueue(items);
        let first = queue.take_next_pending().unwrap();
        queue.apply_progress(&first.failure("open failed".into()));
        assert!(!queue.worker_running);
        assert_ne!(queue.take_next_pending().unwrap().id, first.id);

        let files = expand_local_upload_entry(&root, "/remote/pkg").unwrap();
        assert_eq!(files.len(), 2);
        let remotes: Vec<&str> = files.iter().map(|(_, r, _)| r.as_str()).collect();
        assert!(remotes.contains(&"/remote/pkg/root.txt"));
        assert!(remotes.contains(&"/remote/pkg/sub/deep/leaf.cfg"));

        let _ = std::fs::remove_dir_all(&root);
    }
}
