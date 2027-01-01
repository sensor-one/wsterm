//! High-safety async SFTP client built on `russh-sftp` 4.0.
//!
//! Features:
//! - Staged `.part` uploads with atomic `posix_rename` or rollback-safe `.bak` swap
//! - Exclusive local file creation on download unless overwrite is explicitly approved
//! - Flush + close + exact-size verification before reporting 100% download completion
//! - Real-time EMA-smoothed speed and ETA reporting (~250ms cadence)

use crate::{RemoteDirEntry, TransferProgressUpdate};
use anyhow::{anyhow, Context, Result};
use chrono::DateTime;
use fosterm_core::sftp_policy::{
    download_progress_percent, download_size_matches, make_staged_remote_path, EmaSpeedEstimator,
    ExistingEntry, TransferDirection,
};
use russh_sftp::client::error::Error as SftpError;
use russh_sftp::client::SftpSession;
use russh_sftp::protocol::{OpenFlags, StatusCode};
use std::collections::{HashMap, VecDeque};
use std::path::{Path, PathBuf};
use std::sync::atomic::{AtomicBool, Ordering};
use std::sync::Arc;
use std::time::{Duration, Instant};
use tokio::io::{AsyncReadExt, AsyncWriteExt};
use tokio::sync::mpsc;
use uuid::Uuid;

mod resume;
#[cfg(test)]
mod resume_tests;
pub use resume::TransferResume;

const TRANSFER_CHUNK_SIZE: usize = 64 * 1024;

/// Shared pause & cancellation flags for an active SFTP transfer task or batch.
#[derive(Clone, Default)]
pub struct TransferControl {
    pub cancel: Arc<AtomicBool>,
    pub pause: Arc<AtomicBool>,
    pub interrupted: Arc<AtomicBool>,
}

impl TransferControl {
    pub fn new() -> Self {
        Self {
            cancel: Arc::new(AtomicBool::new(false)),
            pause: Arc::new(AtomicBool::new(false)),
            interrupted: Arc::new(AtomicBool::new(false)),
        }
    }

    pub fn is_cancelled(&self) -> bool {
        self.cancel.load(Ordering::Acquire) || self.interrupted.load(Ordering::Acquire)
    }

    pub fn is_paused(&self) -> bool {
        self.pause.load(Ordering::Acquire)
    }

    /// Cooperatively pauses while `pause == true`, exiting immediately if `cancel` is set.
    pub async fn wait_if_paused_or_cancelled(&self, op_name: &str) -> Result<()> {
        loop {
            if self.is_cancelled() {
                return Err(anyhow!("{op_name} cancelled"));
            }
            if !self.is_paused() {
                return Ok(());
            }
            tokio::time::sleep(Duration::from_millis(80)).await;
        }
    }
}

/// Build a task-owned local `.part` staging path next to `final_local` so downloads never
/// corrupt or partially overwrite an existing destination file on cancel/disconnect.
pub fn make_local_download_part_path(final_local: &Path, token: &str) -> PathBuf {
    let fname = final_local
        .file_name()
        .map(|n| n.to_string_lossy().into_owned())
        .unwrap_or_else(|| "download".to_string());
    let part_name = format!(".{fname}.fosterm-dl-{token}.part");
    match final_local.parent() {
        Some(p) if !p.as_os_str().is_empty() => p.join(part_name),
        _ => PathBuf::from(part_name),
    }
}

#[cfg(windows)]
fn publish_exclusive(part: &Path, dest: &Path) -> std::io::Result<()> {
    use std::os::windows::ffi::OsStrExt;
    use windows_sys::Win32::Storage::FileSystem::MoveFileW;

    fn wide(path: &Path) -> std::io::Result<Vec<u16>> {
        let mut units: Vec<_> = path.as_os_str().encode_wide().collect();
        if units.contains(&0) {
            return Err(std::io::ErrorKind::InvalidInput.into());
        }
        units.push(0);
        Ok(units)
    }
    let src = wide(part)?;
    let dst = wide(dest)?;
    // Same directory, no replace flag. Also works on volumes without hard links.
    if unsafe { MoveFileW(src.as_ptr(), dst.as_ptr()) } == 0 {
        return Err(std::io::Error::last_os_error());
    }
    Ok(())
}

#[cfg(not(windows))]
fn publish_exclusive(part: &Path, dest: &Path) -> std::io::Result<()> {
    std::fs::hard_link(part, dest)?;
    let _ = std::fs::remove_file(part);
    Ok(())
}

/// Atomically promote a completed `.part` local download file to `final_local`.
/// When `allow_overwrite == false`, fails cleanly if `final_local` appeared during transfer.
pub fn commit_local_staged_download(
    part_path: &Path,
    final_local: &Path,
    allow_overwrite: bool,
) -> Result<()> {
    if !allow_overwrite {
        // Exclusive publication. A check followed by rename would race another writer.
        let result = publish_exclusive(part_path, final_local).with_context(|| {
            format!("cannot publish '{}'; preserving existing file", final_local.display())
        });
        if result.is_err() {
            let _ = std::fs::remove_file(part_path);
        }
        return result;
    }
    // Both paths are in the same directory. Never unlink the destination first.
    std::fs::rename(part_path, final_local).with_context(|| {
        format!(
            "failed to commit downloaded file to '{}'",
            final_local.display()
        )
    })?;
    Ok(())
}

#[derive(Clone)]
pub struct SftpClientHandle {
    session: Arc<SftpSession>,
}

impl std::fmt::Debug for SftpClientHandle {
    fn fmt(&self, f: &mut std::fmt::Formatter<'_>) -> std::fmt::Result {
        f.debug_struct("SftpClientHandle").finish_non_exhaustive()
    }
}

impl SftpClientHandle {
    pub fn new(session: SftpSession) -> Self {
        Self {
            session: Arc::new(session),
        }
    }

    pub async fn canonicalize(&self, path: &str) -> Result<String> {
        if path == "~" || path.starts_with("~/") {
            if let Ok(Some(expanded)) = self.session.expand_path(path).await {
                return Ok(expanded);
            }
            if path == "~" {
                return Ok(self.session.canonicalize(".").await?);
            }
        }
        Ok(self.session.canonicalize(path).await?)
    }

    pub async fn list_dir(&self, path: &str) -> Result<(String, Vec<RemoteDirEntry>)> {
        let abs_path = self
            .canonicalize(path)
            .await
            .unwrap_or_else(|_| path.to_string());
        let read_dir = self
            .session
            .read_dir(abs_path.as_str())
            .await
            .with_context(|| format!("failed to list remote directory '{abs_path}'"))?;

        let mut entries: Vec<RemoteDirEntry> = read_dir
            .map(|entry| {
                let meta = entry.metadata();
                let ftype = entry.file_type();
                let modified = meta
                    .mtime
                    .and_then(|sec| DateTime::from_timestamp(sec as i64, 0));
                RemoteDirEntry {
                    name: entry.file_name(),
                    is_dir: ftype.is_dir(),
                    is_symlink: ftype.is_symlink(),
                    size: meta.size.unwrap_or(0),
                    permissions: meta.permissions.unwrap_or(0),
                    modified,
                }
            })
            .collect();

        entries.sort_by(|a, b| {
            b.is_dir
                .cmp(&a.is_dir)
                .then_with(|| a.name.to_lowercase().cmp(&b.name.to_lowercase()))
        });
        Ok((abs_path, entries))
    }

    /// Pre-flight check of remote entries before uploading.
    /// Fails closed on any non-`NoSuchFile` error to prevent silent overwrite.
    pub async fn stat_existing_in_dir(
        &self,
        remote_dir: &str,
        names: &[String],
    ) -> Result<HashMap<String, ExistingEntry>> {
        let mut found = HashMap::new();
        for name in names {
            let full = fosterm_core::sftp_policy::join_remote_path(remote_dir, name);
            match self.session.symlink_metadata(full.as_str()).await {
                Ok(meta) => {
                    let ftype = meta.file_type();
                    let modified = meta
                        .mtime
                        .and_then(|sec| DateTime::from_timestamp(sec as i64, 0));
                    found.insert(
                        name.clone(),
                        ExistingEntry {
                            is_dir: ftype.is_dir(),
                            is_symlink: ftype.is_symlink(),
                            size: meta.size.unwrap_or(0),
                            modified,
                        },
                    );
                }
                Err(SftpError::Status(st)) if st.status_code == StatusCode::NoSuchFile => {}
                Err(err) => {
                    return Err(anyhow!(
                        "failed to verify remote entry '{full}': {err}"
                    ));
                }
            }
        }
        Ok(found)
    }

    pub async fn mkdir(&self, path: &str) -> Result<()> {
        self.session.create_dir(path).await?;
        Ok(())
    }

    /// Create a remote directory and all missing ancestor directories idempotently (`mkdir -p`).
    pub async fn mkdir_p(&self, remote_path: &str) -> Result<()> {
        let trimmed = remote_path.trim_end_matches('/');
        if trimmed.is_empty() || trimmed == "/" {
            return Ok(());
        }
        let leading_slash = trimmed.starts_with('/');
        let mut current = if leading_slash {
            String::new()
        } else {
            String::new()
        };
        for seg in trimmed.split('/').filter(|s| !s.is_empty()) {
            if leading_slash || !current.is_empty() {
                current.push('/');
            }
            current.push_str(seg);
            match self.session.symlink_metadata(current.as_str()).await {
                Ok(meta) => {
                    if !meta.file_type().is_dir() {
                        return Err(anyhow!(
                            "remote path component '{current}' exists and is not a directory"
                        ));
                    }
                }
                Err(SftpError::Status(st)) if st.status_code == StatusCode::NoSuchFile => {
                    if let Err(err) = self.session.create_dir(current.as_str()).await {
                        // Re-check in case a sibling upload created it concurrently.
                        match self.session.symlink_metadata(current.as_str()).await {
                            Ok(m) if m.file_type().is_dir() => {}
                            _ => {
                                return Err(anyhow!(
                                    "failed to create remote directory '{current}': {err}"
                                ));
                            }
                        }
                    }
                }
                Err(err) => {
                    return Err(anyhow!(
                        "failed to verify remote directory '{current}': {err}"
                    ));
                }
            }
        }
        Ok(())
    }

    /// Recursively enumerate all regular files under `remote_dir` as `(relative_posix_path, size)`.
    /// Skips directory symlinks to avoid infinite cycles.
    pub async fn walk_remote_dir(&self, remote_dir: &str) -> Result<Vec<(String, u64)>> {
        let base = remote_dir.trim_end_matches('/').to_string();
        let mut out = Vec::new();
        let mut queue: VecDeque<(String, String)> = VecDeque::new();
        queue.push_back((base, String::new()));

        while let Some((abs_dir, rel_prefix)) = queue.pop_front() {
            let (_resolved, entries) = self.list_dir(&abs_dir).await?;
            for entry in entries {
                if entry.name == "." || entry.name == ".." {
                    continue;
                }
                let child_abs = fosterm_core::sftp_policy::join_remote_path(&abs_dir, &entry.name);
                let child_rel = if rel_prefix.is_empty() {
                    entry.name.clone()
                } else {
                    format!("{rel_prefix}/{}", entry.name)
                };
                if entry.is_dir && !entry.is_symlink {
                    queue.push_back((child_abs, child_rel));
                } else if !entry.is_dir {
                    out.push((child_rel, entry.size));
                }
            }
        }
        Ok(out)
    }

    pub async fn rename(&self, old_path: &str, new_path: &str) -> Result<()> {
        self.session.rename(old_path, new_path).await?;
        Ok(())
    }

    pub async fn remove_file(&self, path: &str) -> Result<()> {
        self.session.remove_file(path).await?;
        Ok(())
    }

    pub async fn remove_dir(&self, path: &str) -> Result<()> {
        self.session.remove_dir(path).await?;
        Ok(())
    }

    /// Recursively remove a remote directory and all of its children.
    pub async fn remove_dir_recursive(&self, remote_dir: &str) -> Result<()> {
        let mut dirs_to_visit: Vec<String> = vec![remote_dir.to_string()];
        let mut dirs_post_order: Vec<String> = Vec::new();

        while let Some(cur) = dirs_to_visit.pop() {
            let (_abs, entries) = self.list_dir(&cur).await?;
            dirs_post_order.push(cur.clone());
            for entry in entries {
                if entry.name == "." || entry.name == ".." {
                    continue;
                }
                let child = fosterm_core::sftp_policy::join_remote_path(&cur, &entry.name);
                if entry.is_dir && !entry.is_symlink {
                    dirs_to_visit.push(child);
                } else {
                    self.session.remove_file(child.as_str()).await?;
                }
            }
        }
        for dir in dirs_post_order.into_iter().rev() {
            self.session.remove_dir(dir.as_str()).await?;
        }
        Ok(())
    }

    /// Upload a local file safely using a temporary `.part` file and atomic promotion.
    /// Supports cooperative pause/resume and multi-point cancellation safety.
    pub async fn upload_file(
        &self,
        task_id: String,
        checkpoint: &mut TransferResume,
        local_path: &Path,
        remote_path: &str,
        allow_overwrite: bool,
        control: TransferControl,
        progress_tx: mpsc::UnboundedSender<TransferProgressUpdate>,
        on_wake: Arc<dyn Fn() + Send + Sync>,
    ) -> Result<()> {
        if checkpoint.published { return Ok(()); }
        control.wait_if_paused_or_cancelled("upload").await?;

        let file_name = local_path
            .file_name()
            .map(|n| n.to_string_lossy().into_owned())
            .unwrap_or_else(|| remote_path.to_string());

        // 1. Validate & open local file BEFORE touching remote target.
        let mut local_file = tokio::fs::File::open(local_path)
            .await
            .with_context(|| format!("failed to open local file '{}'", local_path.display()))?;
        let local_meta = local_file.metadata().await?;
        let total_size = local_meta.len();
        let source = (total_size, local_meta.modified().ok());

        // Ensure remote parent directory exists for recursive folder uploads.
        if let Some((parent_dir, _)) = remote_path.rsplit_once('/') {
            if !parent_dir.is_empty() {
                self.mkdir_p(parent_dir).await?;
            }
        }

        // 2. Check remote target existence & type.
        let remote_exists = match self.session.symlink_metadata(remote_path).await {
            Ok(meta) => {
                if meta.file_type().is_dir() {
                    return Err(anyhow!(
                        "remote target '{remote_path}' is a directory; refusing to overwrite with a file"
                    ));
                }
                if !allow_overwrite {
                    return Err(anyhow!(
                        "remote file '{remote_path}' already exists; upload aborted to prevent overwrite"
                    ));
                }
                true
            }
            Err(SftpError::Status(st)) if st.status_code == StatusCode::NoSuchFile => false,
            Err(err) => {
                return Err(anyhow!("failed to stat remote target '{remote_path}': {err}"));
            }
        };

        let emit = |pct: u8,
                    transferred: u64,
                    speed: Option<f64>,
                    eta: Option<u64>,
                    finished: bool,
                    error: Option<String>| {
            let _ = progress_tx.send(TransferProgressUpdate {
                task_id: task_id.clone(),
                direction: TransferDirection::Upload,
                file_name: file_name.clone(),
                local_path: local_path.display().to_string(),
                remote_path: remote_path.to_string(),
                percent: pct,
                transferred,
                total: Some(total_size),
                speed_bps: speed,
                eta_secs: eta,
                finished,
                error,
            });
            on_wake();
        };

        let mut sent = 0;
        if let Some(part) = &checkpoint.remote {
            if part.source != source {
                return Err(anyhow!("local source changed; start a new upload"));
            }
            match self.session.symlink_metadata(part.path.as_str()).await {
                Ok(meta) if meta.file_type().is_file() => {
                    sent = meta.size.context("missing remote staging size")?;
                }
                Err(SftpError::Status(st)) if st.status_code == StatusCode::NoSuchFile => {
                    checkpoint.remote = None;
                }
                _ => return Err(anyhow!("cannot verify remote staging file")),
            }
        }
        let (staged_path, mut remote_file) = if let Some(part) = &checkpoint.remote {
            let mut file = self.session.open_with_flags(part.path.as_str(), OpenFlags::READ | OpenFlags::WRITE).await?;
            resume::align(&mut local_file, &mut file, sent, Some(total_size)).await?;
            (part.path.clone(), file)
        } else {
            let path = make_staged_remote_path(remote_path, &Uuid::new_v4().simple().to_string())
                .context("invalid upload path")?;
            let file = self.session.open_with_flags(path.as_str(),
                OpenFlags::WRITE | OpenFlags::CREATE | OpenFlags::EXCLUDE).await?;
            checkpoint.remote = Some(resume::RemotePart { path: path.clone(), source });
            (path, file)
        };
        emit(download_progress_percent(sent, Some(total_size)), sent, None, None, false, None);

        let mut buf = vec![0u8; TRANSFER_CHUNK_SIZE];
        let mut delta_bytes: u64 = 0;
        let mut last_tick = Instant::now();
        let mut estimator = EmaSpeedEstimator::default();
        let mut last_pct = download_progress_percent(sent, Some(total_size));

        let upload_res: Result<()> = async {
            loop {
                control.wait_if_paused_or_cancelled("upload").await?;
                let n = local_file.read(&mut buf).await?;
                if n == 0 {
                    break;
                }
                remote_file.write_all(&buf[..n]).await?;
                sent += n as u64;
                delta_bytes += n as u64;

                let elapsed = last_tick.elapsed().as_secs_f64();
                let pct = download_progress_percent(sent, Some(total_size));
                if elapsed >= 0.25 || pct != last_pct {
                    if elapsed >= 0.25 {
                        estimator.update(delta_bytes, elapsed);
                        delta_bytes = 0;
                        last_tick = Instant::now();
                    }
                    last_pct = pct;
                    emit(
                        pct,
                        sent,
                        estimator.speed_bps(),
                        estimator.eta_secs(sent, Some(total_size)),
                        false,
                        None,
                    );
                }
            }
            let after = local_file.metadata().await?;
            if sent != total_size || source != (after.len(), after.modified().ok()) {
                return Err(anyhow!("source changed during upload"));
            }
            remote_file.flush().await?;
            remote_file.shutdown().await?;
            Ok(())
        }
        .await;

        drop(remote_file);
        if let Err(err) = upload_res.and_then(|_| {
            if control.is_cancelled() { Err(anyhow!("upload cancelled")) } else { Ok(()) }
        }) {
            if control.cancel.load(Ordering::Acquire) {
                let _ = self.session.remove_file(staged_path.as_str()).await;
                checkpoint.remote = None;
            }
            emit(last_pct, sent, estimator.speed_bps(), None, true, Some(err.to_string()));
            return Err(err);
        }

        // 4. Promote staged file safely with multi-point cancel & directory-swap protection.
        let promote_res = self
            .promote_staged_file(
                &staged_path,
                remote_path,
                remote_exists,
                allow_overwrite,
                &control,
            )
            .await;
        checkpoint.remote = None;
        match promote_res {
            Ok(()) => {
                checkpoint.published = true;
                emit(100, total_size, estimator.speed_bps(), Some(0), true, None);
                Ok(())
            }
            Err(err) => {
                let _ = self.session.remove_file(staged_path.as_str()).await;
                emit(last_pct, sent, estimator.speed_bps(), None, true, Some(err.to_string()));
                Err(err)
            }
        }
    }

    async fn promote_staged_file(
        &self,
        staged_path: &str,
        final_path: &str,
        remote_exists: bool,
        allow_overwrite: bool,
        control: &TransferControl,
    ) -> Result<()> {
        if control.is_cancelled() {
            return Err(anyhow!("upload cancelled before commit"));
        }

        // Re-verify destination is not a directory.
        match self.session.symlink_metadata(final_path).await {
            Ok(meta) => {
                if meta.file_type().is_dir() {
                    return Err(anyhow!(
                        "remote target '{final_path}' became a directory; preserving directory"
                    ));
                }
                if !allow_overwrite {
                    return Err(anyhow!(
                        "remote target '{final_path}' appeared during upload; preserving existing file"
                    ));
                }
            }
            Err(SftpError::Status(st)) if st.status_code == StatusCode::NoSuchFile => {}
            Err(err) => {
                return Err(anyhow!("failed to verify '{final_path}' before commit: {err}"));
            }
        }

        if control.is_cancelled() {
            return Err(anyhow!("upload cancelled after stat check"));
        }

        if allow_overwrite && self.session.posix_rename(staged_path, final_path).await.unwrap_or(false) {
            return Ok(());
        }

        if control.is_cancelled() {
            return Err(anyhow!("upload cancelled before rename"));
        }

        if self.session.rename(staged_path, final_path).await.is_ok() {
            return Ok(());
        }

        if !remote_exists && !allow_overwrite {
            return Err(anyhow!("failed to rename staged file to '{final_path}'"));
        }

        if control.is_cancelled() {
            return Err(anyhow!("upload cancelled before backup swap"));
        }

        // Re-stat right before `.bak` swap in case another process turned `final_path` into a directory!
        match self.session.symlink_metadata(final_path).await {
            Ok(meta) if meta.file_type().is_dir() => {
                return Err(anyhow!(
                    "remote target '{final_path}' became a directory before swap; aborting"
                ));
            }
            Ok(_) => {}
            Err(err) => {
                return Err(anyhow!(
                    "failed to re-verify '{final_path}' before backup swap: {err}"
                ));
            }
        }

        // Standard SFTP v3 fallback: swap via `.bak` with rollback safety; NEVER unlink original first.
        let backup_path = format!("{staged_path}.bak");
        self.session
            .rename(final_path, backup_path.as_str())
            .await
            .with_context(|| {
                format!("server refused atomic swap; original file '{final_path}' preserved")
            })?;

        // Verify the moved backup is NOT a directory; roll back immediately if it is or if cancelled.
        let backup_is_dir = self
            .session
            .symlink_metadata(backup_path.as_str())
            .await
            .map(|m| m.file_type().is_dir())
            .unwrap_or(false);
        if backup_is_dir || control.is_cancelled() {
            let reason = if backup_is_dir {
                "backup target was a directory"
            } else {
                "upload cancelled during commit"
            };
            if let Err(rb_err) = self.session.rename(backup_path.as_str(), final_path).await {
                return Err(anyhow!(
                    "{reason} and rollback failed ({rb_err}); backup preserved at '{backup_path}'"
                ));
            }
            return Err(anyhow!("{reason}; original target '{final_path}' restored"));
        }

        if let Err(err) = self.session.rename(staged_path, final_path).await {
            if let Err(rb_err) = self.session.rename(backup_path.as_str(), final_path).await {
                return Err(anyhow!(
                    "commit failed ({err}) and rollback failed ({rb_err}); backup preserved at '{backup_path}'"
                ));
            }
            return Err(anyhow!(
                "commit failed ({err}); original file '{final_path}' restored"
            ));
        }

        let _ = self.session.remove_file(backup_path.as_str()).await;
        Ok(())
    }

    /// Download a remote file via a task-owned `.part` file with pause/resume, EMA progress/ETA,
    /// flush+close+size verification, and safe atomic promotion to `local_path`.
    pub async fn download_file(
        &self,
        task_id: String,
        checkpoint: &mut TransferResume,
        remote_path: &str,
        local_path: &Path,
        allow_overwrite: bool,
        control: TransferControl,
        progress_tx: mpsc::UnboundedSender<TransferProgressUpdate>,
        on_wake: Arc<dyn Fn() + Send + Sync>,
    ) -> Result<()> {
        if checkpoint.published { return Ok(()); }
        control.wait_if_paused_or_cancelled("download").await?;

        let file_name = remote_path
            .rsplit('/')
            .next()
            .filter(|s| !s.is_empty())
            .unwrap_or(remote_path)
            .to_string();

        let meta = self
            .session
            .metadata(remote_path)
            .await
            .with_context(|| format!("failed to stat remote file '{remote_path}'"))?;
        if meta.file_type().is_dir() {
            return Err(anyhow!("remote path '{remote_path}' is a directory"));
        }
        let expected_size = meta.size;

        if !allow_overwrite && local_path.exists() {
            return Err(anyhow!(
                "local file '{}' already exists; download aborted to prevent overwrite",
                local_path.display()
            ));
        }
        if local_path.is_dir() {
            return Err(anyhow!(
                "local path '{}' is a directory; refusing to overwrite",
                local_path.display()
            ));
        }

        let mut remote_file = self
            .session
            .open(remote_path)
            .await
            .with_context(|| format!("failed to open remote file '{remote_path}'"))?;

        if let Some(parent) = local_path.parent() {
            tokio::fs::create_dir_all(parent).await?;
        }

        let source = (expected_size, meta.mtime);
        let (part_path, mut local_file, mut received) = if let Some(part) = &checkpoint.local {
            if part.source != source {
                return Err(anyhow!("remote source changed; start a new download"));
            }
            let attrs = tokio::fs::symlink_metadata(&part.path).await?;
            if !part.matches(&attrs) {
                return Err(anyhow!("download staging file changed"));
            }
            let mut file = tokio::fs::OpenOptions::new().read(true).write(true).open(&part.path).await?;
            resume::align(&mut remote_file, &mut file, part.written, expected_size).await?;
            (part.path.clone(), file, part.written)
        } else {
            let path = make_local_download_part_path(local_path, &Uuid::new_v4().simple().to_string());
            let file = tokio::fs::OpenOptions::new().write(true).create_new(true).open(&path).await?;
            checkpoint.local = Some(resume::LocalPart { path: path.clone(), source, written: 0, modified: None });
            (path, file, 0)
        };

        let emit = |pct: u8,
                    transferred: u64,
                    speed: Option<f64>,
                    eta: Option<u64>,
                    finished: bool,
                    error: Option<String>| {
            let _ = progress_tx.send(TransferProgressUpdate {
                task_id: task_id.clone(),
                direction: TransferDirection::Download,
                file_name: file_name.clone(),
                local_path: local_path.display().to_string(),
                remote_path: remote_path.to_string(),
                percent: pct,
                transferred,
                total: expected_size,
                speed_bps: speed,
                eta_secs: eta,
                finished,
                error,
            });
            on_wake();
        };

        emit(download_progress_percent(received, expected_size), received, None, None, false, None);

        let mut buf = vec![0u8; TRANSFER_CHUNK_SIZE];
        let mut delta_bytes: u64 = 0;
        let mut last_tick = Instant::now();
        let mut estimator = EmaSpeedEstimator::default();
        let mut last_pct = download_progress_percent(received, expected_size);

        let res: Result<()> = async {
            loop {
                control.wait_if_paused_or_cancelled("download").await?;
                let n = remote_file.read(&mut buf).await?;
                if n == 0 {
                    break;
                }
                local_file.write_all(&buf[..n]).await?;
                received += n as u64;
                delta_bytes += n as u64;

                let elapsed = last_tick.elapsed().as_secs_f64();
                let pct = download_progress_percent(received, expected_size);
                if elapsed >= 0.25 || (expected_size.is_some() && pct != last_pct) {
                    if elapsed >= 0.25 {
                        estimator.update(delta_bytes, elapsed);
                        delta_bytes = 0;
                        last_tick = Instant::now();
                    }
                    last_pct = pct;
                    emit(
                        pct,
                        received,
                        estimator.speed_bps(),
                        estimator.eta_secs(received, expected_size),
                        false,
                        None,
                    );
                }
            }
            local_file.flush().await?;
            if control.is_cancelled() {
                return Err(anyhow!("download cancelled"));
            }
            if !download_size_matches(received, expected_size) {
                return Err(anyhow!(
                    "download size mismatch: expected {:?} bytes, received {} bytes",
                    expected_size,
                    received
                ));
            }
            let after = self.session.metadata(remote_path).await?;
            if (after.size, after.mtime) != source {
                return Err(anyhow!("remote source changed during download"));
            }
            Ok(())
        }
        .await;

        let flushed = local_file.flush().await;
        drop(local_file);
        if let Some(part) = &mut checkpoint.local {
            part.written = received;
            part.modified = tokio::fs::symlink_metadata(&part_path).await.ok().and_then(|m| m.modified().ok());
        }
        let res = res.and_then(|_| {
            flushed?;
            if control.is_cancelled() { return Err(anyhow!("download cancelled")); }
            let result = commit_local_staged_download(&part_path, local_path, allow_overwrite);
            checkpoint.local = None;
            result
        });
        match res {
            Ok(()) => {
                checkpoint.published = true;
                emit(100, received, estimator.speed_bps(), Some(0), true, None);
                Ok(())
            }
            Err(err) => {
                if control.cancel.load(Ordering::Acquire) || received == 0 {
                    checkpoint.local = None;
                }
                emit(last_pct, received, estimator.speed_bps(), None, true, Some(err.to_string()));
                Err(err)
            }
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn staged_local_download_preserves_existing_file_when_overwrite_disallowed() {
        let dir = std::env::temp_dir().join(format!("fosterm_dl_test_{}", Uuid::new_v4().simple()));
        std::fs::create_dir_all(&dir).unwrap();
        let target = dir.join("config.txt");
        let part = make_local_download_part_path(&target, "abcd1234");
        std::fs::write(&target, b"ORIGINAL").unwrap();
        std::fs::write(&part, b"NEW_DATA").unwrap();

        // When overwrite is false, commit MUST fail and preserve ORIGINAL while cleaning up .part!
        let err = commit_local_staged_download(&part, &target, false).unwrap_err();
        assert!(err.to_string().contains("preserving existing file"));
        assert_eq!(std::fs::read(&target).unwrap(), b"ORIGINAL");
        assert!(!part.exists());

        std::fs::write(&part, b"fresh").unwrap();
        commit_local_staged_download(&part, &dir.join("fresh"), false).unwrap();
        assert!(!part.exists());

        // When overwrite is true, commit replaces atomically and removes .part!
        std::fs::write(&part, b"UPDATED").unwrap();
        commit_local_staged_download(&part, &target, true).unwrap();
        assert_eq!(std::fs::read(&target).unwrap(), b"UPDATED");
        assert!(!part.exists());

        let _ = std::fs::remove_dir_all(&dir);
    }

    #[test]
    fn failed_replace_preserves_original() {
        let dir = std::env::temp_dir().join(Uuid::new_v4().to_string());
        std::fs::create_dir(&dir).unwrap();
        let target = dir.join("saved");
        let part = dir.join("missing.part");
        std::fs::write(&target, b"original").unwrap();
        assert!(commit_local_staged_download(&part, &target, true).is_err());
        assert_eq!(std::fs::read(&target).unwrap(), b"original");
        #[cfg(windows)]
        {
            use std::os::windows::fs::OpenOptionsExt;
            std::fs::write(&part, b"new").unwrap();
            let _lock = std::fs::OpenOptions::new().read(true).share_mode(0).open(&part).unwrap();
            assert!(commit_local_staged_download(&part, &target, true).is_err());
            assert_eq!(std::fs::read(&target).unwrap(), b"original");
        }
        std::fs::remove_dir_all(dir).unwrap();
    }

    #[tokio::test]
    async fn transfer_control_pauses_resumes_and_cancels_cleanly() {
        let ctrl = TransferControl::new();
        ctrl.pause.store(true, Ordering::Release);
        let ctrl_bg = ctrl.clone();
        let unpause = tokio::spawn(async move {
            tokio::time::sleep(Duration::from_millis(120)).await;
            ctrl_bg.pause.store(false, Ordering::Release);
        });
        assert!(ctrl.wait_if_paused_or_cancelled("upload").await.is_ok());
        unpause.await.unwrap();

        ctrl.cancel.store(true, Ordering::Release);
        assert!(ctrl.wait_if_paused_or_cancelled("upload").await.is_err());
    }
}
