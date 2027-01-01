//! Core domain types, policies, parsers, and pure logic for FOSTerm.

pub mod input_settings;
pub mod models;
pub mod path_resolver;
pub mod quick_command;
pub mod sftp_policy;
pub mod update_policy;

pub use input_settings::{
    resolve_effective_input_settings, InputSettings, SessionInputOverrides, TuiRightClickMode,
};
pub use models::*;
pub use path_resolver::{SshPathResolver, SshPathState};
pub use quick_command::{parse_quick_command_steps, EscapeMode, QuickCommandStep};
pub use sftp_policy::{
    compute_centered_rect, download_progress_percent, download_size_matches, format_byte_size,
    format_eta, format_speed, format_transfer_progress, resolve_transfer_batch,
    ConflictAction, ConflictChoice, EmaSpeedEstimator, ExistingEntry, PlannedTransfer,
    TransferBatchResult, TransferCandidate, TransferDirection,
};
