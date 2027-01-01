# FOSTerm (Pure Rust Edition)

High-performance, ultra-low-memory native Rust terminal client for Windows (and cross-platform desktop).

## Architecture

- `crates/fosterm-core`: Shared domain models (sessions, groups, `$TERM` presets, quick command step scheduler, SFTP transfer/conflict policies, EMA speed/ETA estimator, SSH path resolver).
- `crates/fosterm-vault`: Credential encryption using Windows DPAPI (`CryptProtectData`) and AES-256-GCM.
- `crates/fosterm-storage`: Bundled SQLite persistence (`rusqlite`) for sessions, groups, quick commands, per-session quick-command group memory, command history, and user settings.
- `crates/fosterm-import`: Native importers for SecureCRT sessions & button bars (`.ini`) and WindTerm sessions (`.sessions`).
- `crates/fosterm-term`: VT100/xterm terminal emulation (`alacritty_terminal`), scrollback/reflow, OSC 7 CWD tracking, regex output highlighting, and command autocomplete.
- `crates/fosterm-net`: Async Tokio protocol transports — SSH (`russh`), SFTP (`russh-sftp` with staged `.part` safe overwrite & real-time progress/ETA), Serial (`serialport`), and Local ConPTY (`portable-pty`).
- `crates/fosterm-app`: Native GPU-accelerated `eframe` / `egui` + `egui_dock` desktop GUI with CJK system font fallback, dockable split tabs, SFTP side panel with panel-scoped conflict dialogs, and Quick Command Bar.

## Build & Test

```powershell
cargo test --workspace
cargo build --release -p fosterm-app
```
