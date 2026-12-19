<p align="center">
  <img src="fosterm.png" width="64" alt="FOSTerm — 开源多协议终端工具">
</p>

<h1 align="center">FOSTerm</h1>

<p align="center">
  <strong>独立开源、轻量级多协议远程终端与一体化运维工作台</strong>
</p>

<p align="center">
  <a href="../README.md">English</a> |
  <a href="README-zh_CN.md">简体中文</a> |
  <a href="../LICENSE.txt">Apache-2.0 开源协议</a> |
  <a href="../NOTICE">NOTICE 声明</a>
</p>

---

## 项目简介

**FOSTerm** 是一款独立开源、轻量级的多协议远程连接与一体化运维工作台，面向运维工程师、网络工程师与开发者设计。在一个简洁高效的桌面界面中集成了主流远程协议（**SSH1/SSH2、SFTP、Telnet、RLogin、Windows 原生内嵌 RDP、VNC、串口**）、**内置 WebView2 浏览器标签页**以及 Windows 原生多终端环境（**PowerShell、PowerShell 7、CMD、Git Bash 与本机 WSL 发行版**）。

FOSTerm 基于 **libvterm v0.3.3** 终端内核，全面兼容现代 TUI / AI Agent 应用，融合 **WindTerm** 与 **SecureCRT** 的高频操作体验，完全无商业授权弹窗或联网追踪，遵循 **Apache License 2.0** 开源发布（历史代码来源于开源项目 WoTerm，详见 [NOTICE](../NOTICE)）。

---

## 核心功能特性

### 现代终端仿真内核（`libvterm v0.3.3`）
- **全面兼容现代 TUI 与 AI Agent**：完整支持 UTF-8、真彩色、Kitty 键盘协议、OSC 7 路径上报、OSC 99 桌面通知、窗口缩放同步重排，以及 100%–150% 多 DPI 下像素级网格字体对齐渲染。
- **终端输出语法高亮**：自动高亮普通终端输出中的时间戳、IPv4/IPv6/MAC 地址、URL、文件路径与日志级别（`ERROR`/`WARN`/`OK`），不干扰远端 ANSI 配色与全屏 TUI 程序。
- **终端命令智能自动补全**：自动学习常用命令（内置敏感口令/Token 过滤），输入时在光标处弹出候选补全。
- **安全粘贴与多行控制**：支持括号粘贴（`?2004h`）、Shift+Insert / Ctrl+V / 右键直接粘贴模式，以及可编辑多行粘贴确认框与逐行延迟发送（适配思科/华为等网络设备）。

### 多协议远程、内置 Web 与原生 RDP
- **全协议支持**：SSH1/SSH2、SFTP（按需连接右侧 SFTP 面板 + 独立 SFTP 标签 + SSH 当前路径自动同步 + 安全暂存原子上传）、Telnet、RLogin、**Windows 原生内嵌 MsRdpClient RDP**、VNC 与串口。
- **内置 WebView2 浏览器标签页**：直接在标签页内打开内网管理后台、交换机 Web、Proxmox/ESXi 控制台，支持按源站自签证书例外与下载自动跟踪。
- **原生多 Shell 与 WSL（Windows）**：基于 ConPTY 自动发现本机 **PowerShell**、**PowerShell 7 (`pwsh`)**、**CMD**、**Git Bash** 及全部 **WSL 发行版**（`wsl.exe -l -q`）。
- **快捷地址栏直连**：支持直接输入 `ssh://root@192.168.1.10:22`、`https://192.168.1.1:8443`、`powershell`、`pwsh`、`cmd`、`gitbash`、`wsl`、`wsl://Ubuntu-24.04`。

### 运维效率、一键迁移与凭据安全
- **会话与快捷按钮一键迁移**：支持从 **WindTerm**、**SecureCRT**（自定义 SSH2 端口、串口会话、多级分组）与 **XShell** 导入会话，支持导入 **SecureCRT 快捷按钮栏（`.ini`）** 并完整解析 `\p` 延时与转义语法。
- **快捷命令栏与命令输入窗口**：支持分组筛选、延时命令序列（`@delay 1.5`）、溢出展开面板、**自定义按钮宽度**（自动 / 最小宽度 / 固定统一宽度），以及多目标广播命令输入窗口（逐行、定时、Hex、按终端独立编码）。
- **标签页与分屏工作流**：无标签数限制，支持合并右侧标签页、将单分屏或全部分屏还原为独立标签页、标签悬停切换、后台输出活跃提醒、双击行为自定义、启动自动恢复标签、Dige Black 等现代暗色皮肤与多套可切换应用图标。
- **DPAPI 凭据加密与独立数据目录**：保存的凭据通过 Windows DPAPI 加密；用户数据独立保存在 `%LOCALAPPDATA%\FOSTerm\`（从旧版 FOSTerm 升级时首次启动自动从 `%LOCALAPPDATA%\aoyiduo\woterm\fosterm\` 无损复制迁移，不影响原目录）。
- **完整中英文双语界面**：内置简体中文与 English 界面，一键切换。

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
