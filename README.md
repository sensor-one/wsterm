<p align="center">
  <img src="doc/fosterm.png" width="64" alt="FOSTerm — Open-Source Multi-Protocol Terminal">
</p>

<h1 align="center">FOSTerm</h1>

<p align="center">
  <strong>Independent Open-Source Multi-Protocol Terminal &amp; Remote Workspace</strong>
</p>

<p align="center">
  <a href="README.md">English</a> |
  <a href="doc/README-zh_CN.md">简体中文</a> |
  <a href="LICENSE.txt">Apache-2.0 License</a> |
  <a href="NOTICE">NOTICE</a>
</p>

---

## Overview

**FOSTerm** is an independent, 100% open-source, lightweight desktop workspace for operations engineers, network engineers, and developers. It brings together remote terminal & desktop protocols (**SSH1/SSH2, SFTP, Telnet, RLogin, native Windows RDP, VNC, Serial Port**), **built-in WebView2 browser tabs**, and native local shells (**PowerShell, PowerShell 7, CMD, Git Bash, and local WSL distributions**) in a single fast workspace.

Powered by **libvterm v0.3.3** with modern TUI / AI Agent protocol support and workflows inspired by **WindTerm** and **SecureCRT**, FOSTerm is completely free of commercial licensing limits or telemetry and is distributed under the **Apache License 2.0**.

---

## Key Features

### Modern Terminal Engine (`libvterm v0.3.3`)
- **Full Modern TUI & AI Agent Compatibility**: Full UTF-8, TrueColor, Kitty keyboard protocol, OSC 7 working-directory reporting, OSC 99 desktop notifications, synchronized reflow across window resizes, and pixel-locked grid font rendering across 100%–150% DPI scaling.
- **Terminal Output Syntax Highlighting**: Automatically highlights timestamps, IPv4/IPv6/MAC addresses, URLs, file paths, and log levels (`ERROR`/`WARN`/`OK`) without interfering with ANSI colors or full-screen TUI apps.
- **Smart Command Auto-Completion**: Learns shell history (filtering sensitive tokens/passwords) and displays a cursor-following suggestion popup.
- **Safe Paste & Multi-Line Control**: Bracketed paste (`?2004h`), Shift+Insert / Ctrl+V / right-click paste modes, and an editable multi-line paste confirmation dialog with optional per-line delay (`ms`) for routers/switches.

### Multi-Protocol, Embedded Web & Native RDP
- **Remote Protocols**: SSH1/SSH2, SFTP (on-demand right sidebar + standalone SFTP tab + SSH current-path auto-sync + atomic staged uploads), Telnet, RLogin, **Windows native embedded MsRdpClient RDP**, VNC, and Serial Port.
- **Built-in WebView2 Browser Tabs**: Open intranet dashboards, switches, and Proxmox/ESXi consoles directly inside tabs with per-origin self-signed certificate exceptions and download tracking.
- **Native Multi-Shell & WSL (Windows)**: Auto-discovers **Windows PowerShell**, **PowerShell 7 (`pwsh`)**, **CMD**, **Git Bash**, and all installed **WSL distributions** (`wsl.exe -l -q`).
- **Quick URI Bar**: Connect immediately using `ssh://user@host:port`, `https://192.168.1.1:8443`, `powershell`, `pwsh`, `cmd`, `gitbash`, `wsl`, or `wsl://Ubuntu-24.04`.

### Productivity, Migration & Security
- **One-Click Session & Button Bar Migration**: Import saved sessions from **WindTerm**, **SecureCRT** (custom SSH2 ports, Serial sessions, nested groups), and **XShell**, plus import **SecureCRT Button Bar (`.ini`)** commands with `\p` pause and escape extensions.
- **Flexible Quick Command Bar & Command Input Window**: Custom command groups, delayed command sequences (`@delay 1.5`), overflow popup, **customizable button width** (auto / minimum / uniform fixed width), and a multi-target broadcast command input dock (line-by-line, timed, Hex, per-terminal encoding).
- **Tab & Split Workspace**: Unlimited tabs, merge & restore split panes (single pane or all panes back to tabs), tab hover switching, background output activity highlight, configurable tab double-click action, automatic startup tab restore, Dige Black / dark / light skins, and switchable app icons.
- **DPAPI Credential Encryption & Independent Storage**: Saved credentials are encrypted via Windows DPAPI; user data is stored independently at `%LOCALAPPDATA%\FOSTerm\` (with automatic one-time migration from earlier `%LOCALAPPDATA%\aoyiduo\woterm\fosterm\` installs).
- **Bilingual UI**: Full **English** and **Simplified Chinese (`简体中文`)** interface.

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
