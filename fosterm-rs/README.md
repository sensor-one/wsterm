# FOSTerm (Pure Rust Edition)

FOSTerm is a Windows desktop terminal client built with Rust, Win32 and GDI. The Rust edition is under active development.

## Migration plans

- [Rust 版功能对齐计划与验收清单](docs/feature-parity-roadmap.zh-CN.md)
- [Herdr 兼容与终端输入架构](docs/architecture-herdr.zh-CN.md)

## Architecture

- `crates/fosterm-core`: Shared domain models (sessions, groups, `$TERM` presets, quick command step scheduler, SFTP transfer/conflict policies, EMA speed/ETA estimator, SSH path resolver).
- `crates/fosterm-vault`: Credential encryption using Windows DPAPI (`CryptProtectData`) and AES-256-GCM.
- `crates/fosterm-storage`: Bundled SQLite persistence (`rusqlite`) for sessions, groups, quick commands, per-session quick-command group memory, command history, and user settings.
- `crates/fosterm-import`: Native importers for SecureCRT sessions & button bars (`.ini`) and WindTerm sessions (`.sessions`).
- `crates/fosterm-term`: VT100/xterm terminal emulation (`alacritty_terminal`), scrollback/reflow, OSC 7 CWD tracking, regex output highlighting, and keyboard, mouse and paste handling for terminal applications.
- `crates/fosterm-net`: Async Tokio protocol transports — SSH (`russh`), SFTP (`russh-sftp` with staged `.part` safe overwrite & real-time progress/ETA), Serial (`serialport`), and Local ConPTY (`portable-pty`).
- `crates/fosterm-app`: Win32 desktop interface with a GDI terminal canvas, session tree, terminal tabs, per-pane input state, SFTP side panel and Quick Command Bar.

## Build & Test

```powershell
cargo test --workspace
cargo build --release -p fosterm-app
```
