//! SFTP transfer conflict resolution, staged overwrite naming,
//! EMA-smoothed speed/ETA estimation, and panel-scoped dialog positioning.

use chrono::{DateTime, Utc};
use std::collections::HashMap;

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum TransferDirection {
    Upload,
    Download,
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct TransferCandidate {
    pub source_path: String,
    pub file_name: String,
    pub is_dir: bool,
    pub size: u64,
    pub modified: Option<DateTime<Utc>>,
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct ExistingEntry {
    pub is_dir: bool,
    pub is_symlink: bool,
    pub size: u64,
    pub modified: Option<DateTime<Utc>>,
}

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum ConflictAction {
    Overwrite,
    Skip,
    Cancel,
}

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub struct ConflictChoice {
    pub action: ConflictAction,
    pub apply_to_all: bool,
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct PlannedTransfer {
    pub direction: TransferDirection,
    pub local_path: String,
    pub remote_path: String,
    pub is_dir: bool,
    pub allow_overwrite: bool,
}

#[derive(Debug, Clone, Default, PartialEq, Eq)]
pub struct TransferBatchResult {
    pub cancelled: bool,
    pub skipped_count: usize,
    pub overwritten_count: usize,
    pub tasks: Vec<PlannedTransfer>,
}

pub fn join_remote_path(dir: &str, name: &str) -> String {
    let trimmed = dir.trim_end_matches('/');
    if trimmed.is_empty() {
        format!("/{}", name.trim_start_matches('/'))
    } else {
        format!("{}/{}", trimmed, name.trim_start_matches('/'))
    }
}

pub fn make_staged_remote_path(final_remote: &str, token: &str) -> Option<String> {
    let cleaned = final_remote.trim_end_matches('/');
    if cleaned.is_empty() || cleaned == "/" {
        return None;
    }
    let (dir, name) = match cleaned.rsplit_once('/') {
        Some((d, n)) => (d, n),
        None => ("", cleaned),
    };
    if name.is_empty() || name == "." || name == ".." {
        return None;
    }
    let staged_name = format!(".{}.fosterm-{}.part", name, token);
    if dir.is_empty() && final_remote.starts_with('/') {
        Some(format!("/{}", staged_name))
    } else if dir.is_empty() {
        Some(staged_name)
    } else {
        Some(format!("{}/{}", dir, staged_name))
    }
}

/// Resolve a batch of upload or download candidates before enqueueing any tasks.
/// Prevents silent overwrites both against existing targets and within-batch name collisions.
pub fn resolve_transfer_batch<F>(
    direction: TransferDirection,
    target_dir: &str,
    candidates: &[TransferCandidate],
    existing: &HashMap<String, ExistingEntry>,
    mut prompt: F,
) -> TransferBatchResult
where
    F: FnMut(&TransferCandidate, &ExistingEntry, usize) -> ConflictChoice,
{
    let mut result = TransferBatchResult::default();
    let mut seen_targets: HashMap<String, ExistingEntry> = existing.clone();

    // Count remaining conflicts ahead of time for "Apply to all remaining conflicts (N)".
    let mut remaining_conflicts = 0usize;
    {
        let mut simulated = existing.clone();
        for c in candidates {
            if simulated.contains_key(&c.file_name) {
                remaining_conflicts += 1;
            } else {
                simulated.insert(
                    c.file_name.clone(),
                    ExistingEntry {
                        is_dir: c.is_dir,
                        is_symlink: false,
                        size: c.size,
                        modified: c.modified,
                    },
                );
            }
        }
    }

    let mut apply_all: Option<ConflictAction> = None;

    for cand in candidates {
        let mut allow_overwrite = false;
        if let Some(ex) = seen_targets.get(&cand.file_name).cloned() {
            let type_mismatch = cand.is_dir != ex.is_dir;
            let action = match apply_all {
                Some(ConflictAction::Skip) => ConflictAction::Skip,
                Some(ConflictAction::Overwrite) if !type_mismatch => ConflictAction::Overwrite,
                _ => {
                    let choice = prompt(cand, &ex, remaining_conflicts);
                    if choice.apply_to_all
                        && matches!(choice.action, ConflictAction::Overwrite | ConflictAction::Skip)
                        && (!type_mismatch || choice.action == ConflictAction::Skip)
                    {
                        apply_all = Some(choice.action);
                    }
                    choice.action
                }
            };
            remaining_conflicts = remaining_conflicts.saturating_sub(1);

            match action {
                ConflictAction::Cancel => {
                    result.cancelled = true;
                    result.tasks.clear();
                    return result;
                }
                ConflictAction::Skip => {
                    result.skipped_count += 1;
                    continue;
                }
                ConflictAction::Overwrite => {
                    if type_mismatch {
                        result.skipped_count += 1;
                        continue;
                    }
                    allow_overwrite = true;
                    result.overwritten_count += 1;
                }
            }
        }

        let (local_path, remote_path) = match direction {
            TransferDirection::Upload => (
                cand.source_path.clone(),
                join_remote_path(target_dir, &cand.file_name),
            ),
            TransferDirection::Download => (
                format!("{}/{}", target_dir.trim_end_matches(&['/', '\\'][..]), cand.file_name),
                cand.source_path.clone(),
            ),
        };

        // For file conflicts within the same batch, keep only the winning overwrite task;
        // for directories, keep both so directories merge rather than dropping files.
        if !cand.is_dir {
            result.tasks.retain(|t| match direction {
                TransferDirection::Upload => t.remote_path != remote_path,
                TransferDirection::Download => t.local_path != local_path,
            });
        }

        result.tasks.push(PlannedTransfer {
            direction,
            local_path,
            remote_path,
            is_dir: cand.is_dir,
            allow_overwrite,
        });

        seen_targets.insert(
            cand.file_name.clone(),
            ExistingEntry {
                is_dir: cand.is_dir,
                is_symlink: false,
                size: cand.size,
                modified: cand.modified,
            },
        );
    }

    result
}

/// Reserve 100% until flush + close + size verification succeed.
pub fn download_progress_percent(received: u64, expected: Option<u64>) -> u8 {
    match expected {
        Some(total) if total > 0 => {
            let pct = ((received as f64 / total as f64) * 100.0).floor() as u64;
            pct.min(99) as u8
        }
        _ => 0,
    }
}

pub fn download_size_matches(received: u64, expected: Option<u64>) -> bool {
    match expected {
        Some(total) => received == total,
        None => true,
    }
}

/// Exponential moving average speed & ETA estimator for smooth transfer UI.
#[derive(Debug, Clone)]
pub struct EmaSpeedEstimator {
    alpha: f64,
    smoothed_bps: Option<f64>,
}

impl Default for EmaSpeedEstimator {
    fn default() -> Self {
        Self::new(0.3)
    }
}

impl EmaSpeedEstimator {
    pub fn new(alpha: f64) -> Self {
        Self {
            alpha: alpha.clamp(0.05, 1.0),
            smoothed_bps: None,
        }
    }

    pub fn reset(&mut self) {
        self.smoothed_bps = None;
    }

    pub fn update(&mut self, bytes_delta: u64, elapsed_secs: f64) -> Option<f64> {
        if elapsed_secs <= 0.0 {
            return self.smoothed_bps;
        }
        let instant = bytes_delta as f64 / elapsed_secs;
        let next = match self.smoothed_bps {
            Some(prev) => self.alpha * instant + (1.0 - self.alpha) * prev,
            None => instant,
        };
        self.smoothed_bps = Some(next);
        self.smoothed_bps
    }

    pub fn speed_bps(&self) -> Option<f64> {
        self.smoothed_bps
    }

    pub fn eta_secs(&self, transferred: u64, total: Option<u64>) -> Option<u64> {
        let total = total?;
        if transferred >= total {
            return Some(0);
        }
        let bps = self.smoothed_bps?;
        if bps < 1.0 {
            return None;
        }
        let remaining = (total - transferred) as f64;
        Some((remaining / bps).ceil() as u64)
    }
}

pub fn format_byte_size(bytes: u64) -> String {
    const KB: f64 = 1024.0;
    const MB: f64 = KB * 1024.0;
    const GB: f64 = MB * 1024.0;
    let b = bytes as f64;
    if b < KB {
        format!("{} B", bytes)
    } else if b < MB {
        let kb = b / KB;
        if kb < 10.0 {
            format!("{:.2} KB", kb)
        } else {
            format!("{:.1} KB", kb)
        }
    } else if b < GB {
        let mb = b / MB;
        if mb < 10.0 {
            format!("{:.2} MB", mb)
        } else {
            format!("{:.1} MB", mb)
        }
    } else {
        format!("{:.2} GB", b / GB)
    }
}

pub fn format_speed(bps: f64) -> String {
    if bps >= 1024.0 * 1024.0 {
        format!("{:.1} MB/s", bps / (1024.0 * 1024.0))
    } else if bps >= 1024.0 {
        format!("{:.1} KB/s", bps / 1024.0)
    } else {
        format!("{:.0} B/s", bps.max(0.0))
    }
}

pub fn format_eta(secs: u64) -> String {
    if secs < 60 {
        format!("{}s", secs)
    } else if secs < 3600 {
        format!("{}m {:02}s", secs / 60, secs % 60)
    } else {
        format!("{}h {:02}m", secs / 3600, (secs % 3600) / 60)
    }
}

pub fn format_transfer_progress(
    percent: u8,
    transferred: u64,
    total: Option<u64>,
    speed_bps: Option<f64>,
    eta_secs: Option<u64>,
    compact: bool,
) -> String {
    let mut parts = Vec::new();
    match total {
        Some(t) => {
            parts.push(format!("{}%", percent.min(100)));
            if !compact && t > 0 {
                parts.push(format!("{} / {}", format_byte_size(transferred), format_byte_size(t)));
            }
        }
        None => {
            parts.push(format_byte_size(transferred));
        }
    }
    if let Some(bps) = speed_bps {
        parts.push(format_speed(bps));
    }
    if let Some(eta) = eta_secs {
        parts.push(format!("ETA {}", format_eta(eta)));
    }
    parts.join("  ")
}

/// Pure rectangle helper (x, y, width, height) for centering a modal inside a panel
/// while clamping to viewport/screen bounds.
#[derive(Debug, Clone, Copy, PartialEq)]
pub struct Rect2D {
    pub x: f32,
    pub y: f32,
    pub w: f32,
    pub h: f32,
}

pub fn compute_centered_rect(anchor: Rect2D, dialog_w: f32, dialog_h: f32, bounds: Rect2D) -> Rect2D {
    let w = dialog_w.max(1.0);
    let h = dialog_h.max(1.0);
    let mut x = anchor.x + (anchor.w - w) * 0.5;
    let mut y = anchor.y + (anchor.h - h) * 0.5;

    if w <= anchor.w {
        x = x.clamp(anchor.x, anchor.x + anchor.w - w);
    }
    if h <= anchor.h {
        y = y.clamp(anchor.y, anchor.y + anchor.h - h);
    }

    if bounds.w > 0.0 && bounds.h > 0.0 {
        let max_x = (bounds.x + bounds.w - w).max(bounds.x);
        let max_y = (bounds.y + bounds.h - h).max(bounds.y);
        x = x.clamp(bounds.x, max_x);
        y = y.clamp(bounds.y, max_y);
    }

    Rect2D { x, y, w, h }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn batch_resolves_within_batch_collisions_and_merges_dirs() {
        let cands = vec![
            TransferCandidate {
                source_path: "A/foo.txt".into(),
                file_name: "foo.txt".into(),
                is_dir: false,
                size: 10,
                modified: None,
            },
            TransferCandidate {
                source_path: "B/foo.txt".into(),
                file_name: "foo.txt".into(),
                is_dir: false,
                size: 20,
                modified: None,
            },
        ];
        let existing = HashMap::new();
        let mut prompts = 0;
        let res = resolve_transfer_batch(
            TransferDirection::Upload,
            "/dst",
            &cands,
            &existing,
            |_, _, _| {
                prompts += 1;
                ConflictChoice {
                    action: ConflictAction::Overwrite,
                    apply_to_all: false,
                }
            },
        );
        assert_eq!(prompts, 1);
        assert_eq!(res.tasks.len(), 1);
        assert_eq!(res.tasks[0].local_path, "B/foo.txt");
        assert!(res.tasks[0].allow_overwrite);
    }

    #[test]
    fn staged_path_handles_root_and_nested() {
        assert_eq!(
            make_staged_remote_path("/tmp/a.bin", "1234").as_deref(),
            Some("/tmp/.a.bin.fosterm-1234.part")
        );
        assert_eq!(
            make_staged_remote_path("/a.bin", "1234").as_deref(),
            Some("/.a.bin.fosterm-1234.part")
        );
        assert!(make_staged_remote_path("/", "1234").is_none());
    }

    #[test]
    fn ema_speed_and_eta_formatting() {
        let mut est = EmaSpeedEstimator::default();
        est.update(1024 * 1024, 1.0);
        assert_eq!(est.eta_secs(1024 * 1024, Some(5 * 1024 * 1024)), Some(4));
        let txt = format_transfer_progress(20, 1024 * 1024, Some(5 * 1024 * 1024), est.speed_bps(), Some(4), false);
        assert!(txt.contains("20%"));
        assert!(txt.contains("1.0 MB/s"));
        assert!(txt.contains("ETA 4s"));
    }

    #[test]
    fn centered_rect_stays_in_sftp_panel_and_clamps_to_screen() {
        let screen = Rect2D { x: 0.0, y: 0.0, w: 1920.0, h: 1080.0 };
        let right_panel = Rect2D { x: 1600.0, y: 40.0, w: 320.0, h: 980.0 };
        let r = compute_centered_rect(right_panel, 280.0, 220.0, screen);
        assert!(r.x >= right_panel.x && r.x + r.w <= right_panel.x + right_panel.w);
        assert_eq!(r.x, 1620.0);
    }
}
