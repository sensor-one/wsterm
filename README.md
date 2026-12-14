<p align="center">
  <img src="doc/fosterm.png" width="64" alt="FOSTerm — Open-Source Multi-Protocol Terminal">
</p>

<h1 align="center">FOSTerm</h1>

<p align="center">
  <strong>Open-Source Multi-Protocol Remote Access &amp; Local/WSL Terminal Client</strong>
</p>

<p align="center">
  <a href="README.md">English</a> |
  <a href="doc/README-zh_CN.md">简体中文</a> |
  <a href="LICENSE.txt">Apache-2.0 License</a> |
  <a href="NOTICE">NOTICE</a>
</p>

---

## Overview

**FOSTerm** is an open-source, lightweight, multi-protocol terminal and remote access client derived from the open-source **WoTerm** project. It brings together remote protocols (**SSH1/SSH2, SFTP, Telnet, RLogin, RDP, VNC, Serial Port**) and native local shells (**PowerShell, PowerShell 7, CMD, Git Bash, and local WSL distributions**) in a single fast, clean desktop workspace.

FOSTerm builds on WoTerm's high-performance terminal engine (`kxterm`) while introducing modern workflow enhancements inspired by **WindTerm** and **SecureCRT**, removing commercial license nags, and keeping the software 100% open-source under the **Apache License 2.0**.

---

## Key Features

### Multi-Protocol & Native Local / WSL Support
- **Remote Protocols**: SSH1 / SSH2, SFTP (embedded assistant & standalone tab), Telnet, RLogin, RDP, VNC, and Serial Port.
- **Native Multi-Shell & WSL (Windows)**: Automatically discovers **Windows PowerShell**, **PowerShell 7 (`pwsh`)**, **CMD**, **Git Bash**, and all locally installed **WSL distributions** (`wsl.exe -l -q`) via ConPTY, allowing independent tabs, split panes, and tab duplication for each environment.
- **Quick URI Bar**: Connect immediately using URIs or shortcuts such as `ssh://root@192.168.1.10:22`, `user@host:port`, `powershell`, `pwsh`, `cmd`, `gitbash`, `wsl`, or `wsl://Ubuntu-24.04`.

### Session Management & Quick Connect (WindTerm-Aligned)
- **Dedicated Session Manager Tab (`Alt+S`)** & collapsible left Session Manager panel with Tree/List views, groups, favorites, recent history, protocol filter, and instant keyword search.
- **Quick Connect (`Alt+Q`)**: Embedded collapsible panel and modal dialog supporting protocol tabs, smart URI parsing, history recall, SSH key / jump host selection, and optional one-click saving to the session database.

### Productivity & Terminal UX (SecureCRT-Aligned)
- **Bottom Quick Command Bar**: Custom command buttons with group filtering, accent colors, broadcast to all split panes, escape sequence parsing (`\r`, `\n`, `\t`, `\x03`), and **per-line timed delays** (`@delay 1.5` or `@delay(2) cmd`) with concurrent multi-tab execution and live status indicator.
- **Session Options (`Alt+O`)**: Category-tree dialog with per-session & global **Backspace / Delete key mapping** (`ASCII DEL 0x7F`, `Ctrl+H 0x08`, `VT220 \x1b[3~`) and quick presets (`Linux / XTerm`, `Cisco / Legacy`, `Follow Keytab`).
- **Instant Copy & Paste**: Copy-on-select on mouse release, `Ctrl+V` / `Ctrl+Shift+V` clipboard paste, and direct right-click context menu.
- **Real-Time Session Logging (From Now)**: Start logging clean ANSI-stripped UTF-8 terminal output from the exact moment enabled, with a live red status-bar indicator and one-click log file/folder access.
- **Select All & Copy All Session Content**: `Edit -> Select All (Ctrl+Shift+A)` and `Copy All Session Content` to copy the entire scrollback buffer cleanly.
- **Tab & Split Workflow**: `Ctrl+Tab` / `Ctrl+Shift+Tab` tab switching, `Alt+1..9` / `Ctrl+1..9` jump, `Ctrl+Shift+D` duplicate tab, `Ctrl+Shift+W` / `Ctrl+F4` close tab, vertical/horizontal split panes, merge-to-right, and floating windows.
- **Bilingual UI**: Full **English** and **Simplified Chinese (`简体中文`)** support with one-click switching under `Tool -> Language` (`工具 -> 语言`) or `Tool -> System options`.
- **Multiple Skins & Terminal Themes**: Built-in `black`, `blue`, `gold`, and `light` skins plus dozens of terminal color schemes.

### High-Performance Terminal Engine
FOSTerm inherits WoTerm's high-speed `kxterm` parsing engine, capable of rendering and searching millions of lines with low memory footprint. See [Performance Details](doc/Performance-en.md).

---

## Common Shortcuts

| Shortcut | Action |
| --- | --- |
| `Alt+S` | Open / Focus Session Manager Tab |
| `Alt+Q` | Open Quick Connect |
| `Alt+N` | New Session |
| `Alt+L` | Open Default Local Shell |
| `Alt+O` | Open Session Options (Appearance, Mapped Keys, Keytab, Advanced) |
| `Ctrl+Tab` / `Ctrl+Shift+Tab` | Next / Previous Tab |
| `Ctrl+1..9` / `Alt+1..9` | Switch to Tab 1..9 |
| `Ctrl+Shift+D` | Duplicate Current Tab |
| `Ctrl+Shift+W` / `Ctrl+F4` | Close Current Tab |
| `Ctrl+Shift+A` | Select All Session Content |
| `Ctrl+V` / `Ctrl+Shift+V` | Paste Clipboard into Active Terminal |
| `Right-Click` | Open Terminal Context Menu |

---

## Open-Source License & Origin Statement

- **License**: FOSTerm is free and open-source software released under the **[Apache License, Version 2.0](LICENSE.txt)**.
- **Origin Attribution**: FOSTerm is derived from the open-source **[WoTerm](https://github.com/aoyiduo/woterm)** project (Copyright &copy; Guangzhou AoYiDuo Network Technology Co.,Ltd., Apache License 2.0). Original copyright headers and license notices are preserved across upstream source files, and detailed attributions are recorded in [NOTICE](NOTICE).
- **Open Community Build**: Unlike upstream commercial builds that link a closed-source `kxver` binary, FOSTerm provides an open-source community `kxver/` implementation in this repository and removes commercial purchase/activation nags, ensuring the entire codebase remains transparent and auditable.
- **Third-Party Libraries**: FOSTerm uses open-source third-party dependencies including Qt 5, libssh, OpenSSL, FreeRDP, SQLite/SQLiteCpp, WinPTY, PtyQt, libtelnet, and zlib. Prebuilt third-party binaries are not committed to Git and should be provided under `third/` when building from source.

---

## Building from Source (Windows x64)

1. Install **Visual Studio 2022 Build Tools (MSVC x64)**, **CMake 3.20+**, and **Qt 5.15.x (`msvc2019_64`)**.
2. Place required third-party dependencies under `third/` (see root `CMakeLists.txt`).
3. Configure and build:
   ```bat
   cmake -B build -G "Visual Studio 17 2022" -A x64 -DCMAKE_PREFIX_PATH="C:/Qt/5.15.2/msvc2019_64" -DCMAKE_POLICY_VERSION_MINIMUM=3.5
   cmake --build build --config Release --parallel
   ```
4. The output executable is generated at `bin/fosterm.exe`, paired with sibling resource directory `private/`.

---

## Automated CI/CD & Release Publishing (For Maintainers & AI Agents)

FOSTerm uses GitHub Actions ([`.github/workflows/build-win64.yml`](.github/workflows/build-win64.yml)) on `windows-2022` (MSVC 2022 x64 + Qt 5.15.2) to automatically build, test, package, and publish Windows x64 Portable releases.

### What CI Runs Automatically
- **On `push` to `main` or Pull Request**:
  1. Installs Qt 5.15.2 (`msvc2019_64` + `qtcharts`) and MSVC 2022 x64.
  2. Downloads and SHA-256 verifies the prebuilt third-party bundle from prerelease tag `deps-win64-v1` (cached by hash).
  3. Compiles Chinese translations (`private/languages/woterm_zh.qm` via `lrelease`).
  4. Builds Release x64 (`bin/fosterm.exe` and `kx*.dll`).
  5. Runs all automated test suites via `tests/run_tests.ps1`.
  6. Packages a self-contained portable ZIP via `scripts/package_win64_portable.ps1` and runs an isolated-`PATH` smoke test.
  7. Uploads `FOSTerm-dev-<sha>-win64-portable` as a workflow Artifact.
- **On pushing a version tag `v*` (e.g., `v0.0.3`)**:
  - Runs all steps above, then automatically creates/updates the GitHub Release for that tag with:
    - `FOSTerm-<tag>-win64-portable.zip`
    - `SHA256SUMS.txt`
    - Auto-generated release notes from commits/PRs.

### How to Publish a New Release (CLI / AI Agent Steps)
1. Ensure `main` is clean, synced with remote, and all changes are committed and pushed:
   ```powershell
   git status
   git push origin main   # or your configured remote, e.g. wsterm
   ```
2. Check the latest existing tag (ignore prerelease `deps-*` tags):
   ```powershell
   git tag -l "v*" --sort=-v:refname
   ```
3. Create an annotated semantic version tag (`vX.Y.Z`) on the target commit and push it:
   ```powershell
   git tag -a v0.0.3 -m "FOSTerm v0.0.3"
   git push origin v0.0.3
   ```
4. Monitor the triggered GitHub Actions run (`Build Windows x64 Portable`) until green:
   ```powershell
   gh run list --workflow=build-win64.yml --limit 3
   gh run watch <run-id>
   ```
5. Verify the published GitHub Release and its attached ZIP + `SHA256SUMS.txt`:
   ```powershell
   gh release view v0.0.3
   ```

> **Manual Trigger (Without Pushing a Tag)**: Open GitHub **Actions -> Build Windows x64 Portable -> Run workflow** (or run `gh workflow run build-win64.yml`) to produce a downloadable Artifact without publishing a Release.
>
> **Important Notes**:
> - Never overwrite or delete the `deps-win64-v1` prerelease unless updating `DEPS_TAG` / `DEPS_SHA256` in `.github/workflows/build-win64.yml`.
> - Local portable packaging (without CI) can be run via:
>   `powershell -ExecutionPolicy Bypass -File scripts/package_win64_portable.ps1 -Version v0.0.3 -QtDir "C:\Qt\5.15.2\msvc2019_64" -SmokeTest`
