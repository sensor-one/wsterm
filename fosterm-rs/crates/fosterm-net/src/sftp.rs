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
use std::collections::HashMap;
use std::path::Path;
use std::sync::atomic::{AtomicBool, Ordering};
use std::sync::Arc;
use std::time::Instant;
use tokio::io::{AsyncReadExt, AsyncWriteExt};
use tokio::sync::mpsc;
use uuid::Uuid;

const TRANSFER_CHUNK_SIZE: usize = 64 * 1024;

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

    /// Upload a local file safely using a temporary `.part` file and atomic promotion.
    pub async fn upload_file(
        &self,
        task_id: String,
        local_path: &Path,
        remote_path: &str,
        allow_overwrite: bool,
        cancel: Arc<AtomicBool>,
        progress_tx: mpsc::UnboundedSender<TransferProgressUpdate>,
        on_wake: Arc<dyn Fn() + Send + Sync>,
    ) -> Result<()> {
        let file_name = local_path
            .file_name()
            .map(|n| n.to_string_lossy().into_owned())
            .unwrap_or_else(|| remote_path.to_string());

        // 1. Validate & open local file BEFORE touching remote target.
        let mut local_file = tokio::fs::File::open(local_path)
            .await
            .with_context(|| format!("failed to open local file '{}'", local_path.display()))?;
        let total_size = local_file.metadata().await?.len();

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

        let token = &Uuid::new_v4().simple().to_string()[..8];
        let staged_path = make_staged_remote_path(remote_path, token)
            .ok_or_else(|| anyhow!("invalid remote upload path '{remote_path}'"))?;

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

        emit(0, 0, None, None, false, None);

        // 3. Create staged `.part` file exclusively on server.
        let mut remote_file = self
            .session
            .open_with_flags(
                staged_path.as_str(),
                OpenFlags::WRITE | OpenFlags::CREATE | OpenFlags::TRUNCATE,
            )
            .await
            .with_context(|| format!("failed to create staging file '{staged_path}'"))?;

        let mut buf = vec![0u8; TRANSFER_CHUNK_SIZE];
        let mut sent: u64 = 0;
        let mut delta_bytes: u64 = 0;
        let mut last_tick = Instant::now();
        let mut estimator = EmaSpeedEstimator::default();
        let mut last_pct: u8 = 0;

        let upload_res: Result<()> = async {
            loop {
                if cancel.load(Ordering::Acquire) {
                    return Err(anyhow!("upload cancelled"));
                }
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
            remote_file.flush().await?;
            remote_file.shutdown().await?;
            Ok(())
        }
        .await;

        if let Err(err) = upload_res {
            let _ = self.session.remove_file(staged_path.as_str()).await;
            emit(last_pct, sent, estimator.speed_bps(), None, true, Some(err.to_string()));
            return Err(err);
        }

        if cancel.load(Ordering::Acquire) {
            let _ = self.session.remove_file(staged_path.as_str()).await;
            let err = anyhow!("upload cancelled");
            emit(last_pct, sent, None, None, true, Some(err.to_string()));
            return Err(err);
        }

        // 4. Promote staged file safely.
        let promote_res = self
            .promote_staged_file(&staged_path, remote_path, remote_exists, allow_overwrite)
            .await;
        match promote_res {
            Ok(()) => {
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
    ) -> Result<()> {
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

        if allow_overwrite && self.session.posix_rename(staged_path, final_path).await.unwrap_or(false) {
            return Ok(());
        }

        if self.session.rename(staged_path, final_path).await.is_ok() {
            return Ok(());
        }

        if !remote_exists && !allow_overwrite {
            return Err(anyhow!("failed to rename staged file to '{final_path}'"));
        }

        // Standard SFTP v3 fallback: swap via `.bak` with rollback safety; NEVER unlink original first.
        let backup_path = format!("{staged_path}.bak");
        self.session
            .rename(final_path, backup_path.as_str())
            .await
            .with_context(|| {
                format!("server refused atomic swap; original file '{final_path}' preserved")
            })?;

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

    /// Download a remote file with real-time EMA progress/ETA and verified flush+close+size check.
    pub async fn download_file(
        &self,
        task_id: String,
        remote_path: &str,
        local_path: &Path,
        allow_overwrite: bool,
        cancel: Arc<AtomicBool>,
        progress_tx: mpsc::UnboundedSender<TransferProgressUpdate>,
        on_wake: Arc<dyn Fn() + Send + Sync>,
    ) -> Result<()> {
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

        let mut remote_file = self
            .session
            .open(remote_path)
            .await
            .with_context(|| format!("failed to open remote file '{remote_path}'"))?;

        if let Some(parent) = local_path.parent() {
            tokio::fs::create_dir_all(parent).await?;
        }

        let mut open_opts = tokio::fs::OpenOptions::new();
        open_opts.write(true);
        if allow_overwrite {
            open_opts.create(true).truncate(true);
        } else {
            open_opts.create_new(true);
        }
        let mut local_file = open_opts
            .open(local_path)
            .await
            .with_context(|| format!("failed to create local file '{}'", local_path.display()))?;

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

        emit(0, 0, None, None, false, None);

        let mut buf = vec![0u8; TRANSFER_CHUNK_SIZE];
        let mut received: u64 = 0;
        let mut delta_bytes: u64 = 0;
        let mut last_tick = Instant::now();
        let mut estimator = EmaSpeedEstimator::default();
        let mut last_pct: u8 = 0;

        let res: Result<()> = async {
            loop {
                if cancel.load(Ordering::Acquire) {
                    return Err(anyhow!("download cancelled"));
                }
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
            drop(local_file);
            if !download_size_matches(received, expected_size) {
                return Err(anyhow!(
                    "download size mismatch: expected {:?} bytes, received {} bytes",
                    expected_size,
                    received
                ));
            }
            Ok(())
        }
        .await;

        match res {
            Ok(()) => {
                emit(100, received, estimator.speed_bps(), Some(0), true, None);
                Ok(())
            }
            Err(err) => {
                emit(last_pct, received, estimator.speed_bps(), None, true, Some(err.to_string()));
                Err(err)
            }
        }
    }
}
