<p align="center">
  <img src="fosterm.png" width="64" alt="FOSTerm — 开源多协议终端工具">
</p>

<h1 align="center">FOSTerm</h1>

<p align="center">
  <strong>开源、轻量、多协议远程连接与本地 / WSL 终端客户端</strong>
</p>

<p align="center">
  <a href="../README.md">English</a> |
  <a href="README-zh_CN.md">简体中文</a> |
  <a href="../LICENSE.txt">Apache-2.0 开源协议</a> |
  <a href="../NOTICE">NOTICE 声明</a>
</p>

---

## 项目简介

**FOSTerm** 是一款开源、轻量级的多协议远程连接与本地终端客户端，**基于开源项目 WoTerm 进行衍生改造与功能增强**。它在一个简洁高效的桌面界面中集成了主流远程协议（**SSH1/SSH2、SFTP、Telnet、RLogin、RDP、VNC、串口**）以及 Windows 原生多终端环境（**PowerShell、PowerShell 7、CMD、Git Bash 与本机 WSL 发行版**）。

在继承 WoTerm 高性能终端引擎（`kxterm`）的基础上，FOSTerm 参考 **WindTerm** 与 **SecureCRT** 的高频使用习惯重构并新增了大量实用特性，同时彻底去除商业授权弹窗与推广项，坚持 **Apache License 2.0** 开源发布。

---

## 核心功能特性

### 多协议远程连接与本地 / WSL 原生支持
- **全面远程协议**：SSH1 / SSH2、SFTP（支持终端内嵌 SFTP 助手及独立 SFTP 标签页）、Telnet、RLogin、RDP、VNC、串口（支持十六进制收发与文件发送）。
- **原生多 Shell 与 WSL（Windows）**：基于 ConPTY 自动发现本机 **PowerShell**、**PowerShell 7 (`pwsh`)**、**CMD**、**Git Bash** 及所有已安装的 **WSL 发行版**（`wsl.exe -l -q`），支持为每个环境独立新建标签页、分屏与复制标签页。
- **快捷地址栏直连**：支持直接输入 `ssh://root@192.168.1.10:22`、`user@host:port`、`powershell`、`pwsh`、`cmd`、`gitbash`、`wsl`、`wsl://Ubuntu-24.04` 回车即连。

### 会话管理与快速连接（对齐 WindTerm）
- **独立会话管理标签页（`Alt+S`）** 与可折叠左侧会话面板：支持树形/列表视图切换、分组管理、收藏夹、最近会话、协议筛选及实时关键字过滤。
- **快速连接（`Alt+Q`）**：支持嵌入式侧栏与弹窗模式，具备 URI 智能解析、历史记录回填、密钥与跳板机选择，以及一键保存会话到数据库。

### 高效终端体验（对齐 SecureCRT）
- **底部快捷命令栏**：支持自定义命令按钮、分组筛选、按钮强调色、向当前标签页所有分屏窗格广播发送、转义符解析（`\r`、`\n`、`\t`、`\x03`），以及**按行自定义延迟发送**（如 `@delay 1.5` 或 `@delay(2) 命令`），支持多标签页并发延迟执行与状态栏实时取消。
- **会话选项（`Alt+O`）**：左侧树形分类设置面板，支持按会话或全局自定义 **退格键（Backspace）与删除键（Delete）** 发送序列（`ASCII DEL 0x7F`、`Ctrl+H 0x08`、`VT220 \x1b[3~`），内置 `Linux / XTerm`、`思科 / 传统设备`、`跟随键位方案` 快捷预设，保存后即时生效。
- **便捷复制粘贴与右键菜单**：鼠标选中文本松开即自动复制，按 `Ctrl+V` / `Ctrl+Shift+V` 粘贴剪贴板内容，鼠标右键直接弹出终端右键菜单。
- **实时记录会话日志（从此刻开始）**：一键从当前时刻起将去除 ANSI 控制符的纯净 UTF-8 输出实时写入日志文件，状态栏红色高亮提示，支持点击停止或直接打开日志与目录。
- **全选与复制全部会话内容**：通过 `编辑 -> 全选 (Ctrl+Shift+A)` 或 `复制全部会话内容` 一键复制完整回滚缓冲区内容。
- **标签页与分屏效率**：支持 `Ctrl+Tab` / `Ctrl+Shift+Tab` 左右切标签、`Alt+1..9` / `Ctrl+1..9` 快速跳转、`Ctrl+Shift+D` 复制标签、`Ctrl+Shift+W` / `Ctrl+F4` 关闭标签，以及垂直/水平分屏、合并右侧标签页、浮出独立窗口。
- **中英文自由切换**：内置完整校对的**简体中文**与 **English** 双语界面，可在 **`工具 -> 语言`** 或 **`工具 -> 系统选项`** 中一键切换。
- **多皮肤与终端配色**：内置 `black`、`blue`、`gold`、`light` 四套皮肤及数十种终端配色方案。

### 高性能终端引擎
继承自 WoTerm 的高性能 `kxterm` 终端解析引擎，数秒内可流畅解析并搜索百万级日志行且保持极低内存占用。详见 [性能测试说明](Performance-zh_CN.md)。

---

## 常用快捷键

| 快捷键 | 功能说明 |
| --- | --- |
| `Alt+S` | 打开 / 切换到会话管理标签页 |
| `Alt+Q` | 打开快速连接 |
| `Alt+N` | 新建会话 |
| `Alt+L` | 打开默认本地终端 |
| `Alt+O` | 打开当前会话选项（外观、按键映射、键位方案、高级） |
| `Ctrl+Tab` / `Ctrl+Shift+Tab` | 切换到下一个 / 上一个标签页 |
| `Ctrl+1..9` / `Alt+1..9` | 快速切换到第 1~9 个标签页 |
| `Ctrl+Shift+D` | 复制当前标签页 |
| `Ctrl+Shift+W` / `Ctrl+F4` | 关闭当前标签页 |
| `Ctrl+Shift+A` | 全选当前会话内容 |
| `Ctrl+V` / `Ctrl+Shift+V` | 在终端中粘贴剪贴板内容 |
| `鼠标右键` | 打开终端右键菜单 |

---

## 开源协议与项目来源声明

- **开源协议**：FOSTerm 为自由开源软件，遵循 **[Apache License, Version 2.0](../LICENSE.txt)** 协议发布。
- **来源致谢**：本项目来源于开源项目 **[WoTerm](https://github.com/aoyiduo/woterm)**（原著作权归属 Guangzhou AoYiDuo Network Technology Co.,Ltd.，Apache License 2.0 协议）。本项目严格遵守 Apache-2.0 第 4 条款，保留上游源代码文件中的原始版权与协议声明，详细归属见根目录 [NOTICE](../NOTICE) 文件。
- **完全开源实现**：本仓库包含开源社区版 `kxver/` 实现，不依赖闭源商业授权组件，也移除了所有商业付费引导和联网授权检测，保证代码完全透明、可审计。
- **第三方开源组件**：项目依赖 Qt 5、libssh、OpenSSL、FreeRDP、SQLite / SQLiteCpp、WinPTY、PtyQt、libtelnet、zlib 等开源库；预编译三方库不纳入 Git 仓库，自行源码编译时需置于 `third/` 目录。

---

## 从源码构建（Windows x64）

1. 安装 **Visual Studio 2022 Build Tools (MSVC x64)**、**CMake 3.20+** 与 **Qt 5.15.x (`msvc2019_64`)**。
2. 在项目根目录准备 `third/` 三方依赖（目录结构参见根 `CMakeLists.txt`）。
3. 配置并编译 Release 版本：
   ```bat
   cmake -B build -G "Visual Studio 17 2022" -A x64 -DCMAKE_PREFIX_PATH="C:/Qt/5.15.2/msvc2019_64" -DCMAKE_POLICY_VERSION_MINIMUM=3.5
   cmake --build build --config Release --parallel
   ```
4. 编译产物位于 `bin/fosterm.exe`，运行时需与同级 `private/` 资源目录一起存放。

---

## 自动化构建与发版指南（维护者 / AI Agent 操作手册）

项目已配置 GitHub Actions 工作流（[`.github/workflows/build-win64.yml`](../.github/workflows/build-win64.yml)），基于 `windows-2022`（MSVC 2022 x64 + Qt 5.15.2）自动完成编译、测试、便携版打包与 GitHub Release 发布。

### 自动化触发机制
- **推送 `main` 分支或提交 PR**：
  1. 自动安装 Qt 5.15.2（`msvc2019_64` + `qtcharts`）并初始化 MSVC 2022 x64 环境。
  2. 从预发布标签 `deps-win64-v1` 下载并校验三方预编译依赖包（带 SHA-256 校验与 Actions 缓存）。
  3. 自动运行 `lrelease` 编译中文语言包 `private/languages/woterm_zh.qm`。
  4. 全量编译 Release x64（`bin/fosterm.exe` 及 `kx*.dll`）。
  5. 通过 `tests/run_tests.ps1` 编译并运行全部自动化测试套件。
  6. 通过 `scripts/package_win64_portable.ps1` 打包便携版 ZIP，并在隔离 `PATH` 环境下执行冒烟启动校验。
  7. 上传构建产物 Artifact（`FOSTerm-dev-<sha>-win64-portable`）。
- **推送 `v*` 版本标签（如 `v0.0.3`）**：
  - 完整执行以上所有步骤后，自动创建/更新对应的 **GitHub Release**，附带：
    - `FOSTerm-<tag>-win64-portable.zip`（解压即用便携版）
    - `SHA256SUMS.txt`（校验文件）
    - 自动生成的更新日志（Release Notes）。

### 自动发布新版本步骤（开发者 / AI Agent 可直接执行）
1. 确认工作区干净、`main` 已包含所有待发布提交并已推送至远端：
   ```powershell
   git status
   git push origin main   # 若远端名称为 wsterm，则替换为 git push wsterm main
   ```
2. 查看当前最新正式版标签（忽略 `deps-*` 依赖预发布标签）：
   ```powershell
   git tag -l "v*" --sort=-v:refname
   ```
3. 打上新的语义化版本附注标签（`vX.Y.Z`）并推送至远端，自动触发发版流水线：
   ```powershell
   git tag -a v0.0.3 -m "FOSTerm v0.0.3"
   git push origin v0.0.3
   ```
4. 跟踪云端构建状态直至全部通过：
   ```powershell
   gh run list --workflow=build-win64.yml --limit 3
   gh run watch <run-id>
   ```
5. 验证 Release 页面及附件是否完整发布：
   ```powershell
   gh release view v0.0.3
   ```

> **手动触发测试构建（不发正式版）**：在 GitHub 仓库页面进入 **Actions -> Build Windows x64 Portable -> Run workflow**（或命令行执行 `gh workflow run build-win64.yml`），即可生成可下载的便携版 Artifact 而不创建 Release。
>
> **注意事项**：
> - 请勿删除或覆盖 `deps-win64-v1` 预发布标签（除非同步更新 `.github/workflows/build-win64.yml` 中的 `DEPS_TAG` 和 `DEPS_SHA256`）。
> - 如需在本地离线打包便携版，可执行：
>   `powershell -ExecutionPolicy Bypass -File scripts/package_win64_portable.ps1 -Version v0.0.3 -QtDir "C:\Qt\5.15.2\msvc2019_64" -SmokeTest`
