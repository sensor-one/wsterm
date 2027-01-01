use crate::app::*;

impl MainApp {
    pub(in crate::app) fn resolve_conflicts(
        &self,
        direction: TransferDirection,
        target: &str,
        candidates: &[TransferCandidate],
        existing: &std::collections::HashMap<String, ExistingEntry>,
    ) -> fosterm_core::sftp_policy::TransferBatchResult {
        resolve_transfer_batch(direction, target, candidates, existing, |cand, ex, rem| {
            show_sftp_conflict_dialog(
                self.hinst, self.hwnd, self.sftp_host, direction, &cand.file_name, cand.size,
                ex.size, cand.is_dir != ex.is_dir, rem,
            )
        })
    }
}
