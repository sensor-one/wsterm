<p align="center">
  <img src="doc/fosterm.png" width="64" alt="FOSTerm — 开源多协议终端工具">
</p>

<h1 align="center">FOSTerm</h1>

<p align="center">
  <strong>独立开源、轻量级多协议远程终端与一体化运维工作台</strong>
</p>

<p align="center">
  <a href="LICENSE.txt">Apache-2.0 开源协议</a> |
  <a href="NOTICE">NOTICE 声明</a> |
  <a href="scripts/releases.json">版本更新日志</a>
</p>

---

## 项目简介

**FOSTerm** 是一款独立开源、轻量级的多协议远程连接与一体化运维工作台，面向运维工程师、网络工程师与开发者设计。在一个简洁高效的桌面界面中集成了主流远程协议（**SSH1/SSH2、SFTP、Telnet、RLogin、Windows 原生内嵌 RDP、VNC、串口**）、**内置 WebView2 浏览器标签页**以及 Windows 原生多终端环境（**PowerShell、PowerShell 7、CMD、Git Bash 与本机 WSL 发行版**）。

FOSTerm 基于 **libvterm v0.3.3** 终端内核，全面兼容现代 TUI / AI Agent 应用，融合 **WindTerm** 与 **SecureCRT** 的高频操作体验，默认采用 **Dige Black** 暗色皮肤与终端配色，完全无商业授权弹窗或联网追踪，遵循 **Apache License 2.0** 开源发布（历史代码来源于开源项目 WoTerm，详见 [NOTICE](NOTICE)）。

---

## 核心功能特性

### 现代终端仿真内核（`libvterm v0.3.3`）
- **全面兼容现代 TUI 与 AI Agent**：完整支持 UTF-8、真彩色、Kitty 键盘协议、OSC 7 路径上报、OSC 99 桌面通知、窗口缩放同步重排，以及 100%–150% 多 DPI 下像素级网格字体对齐渲染。
- **终端输出语法高亮**：自动高亮普通终端输出中的时间戳、IPv4/IPv6/MAC 地址、URL、文件路径与日志级别（`ERROR`/`WARN`/`OK`），不干扰远端 ANSI 配色与全屏 TUI 程序。
- **终端命令智能自动补全**：自动学习常用命令（内置敏感口令/Token 过滤），输入时在光标处弹出候选补全。
- **安全粘贴与多行控制**：支持括号粘贴（`?2004h`）、Shift+Insert / Ctrl+V / 右键直接粘贴模式，以及可编辑多行粘贴确认框与逐行延迟发送（适配思科/华为等网络设备）。

### 多协议远程、内置 Web 与原生 RDP
- **全协议支持**：SSH1/SSH2、SFTP（按标签页记忆展开状态的右侧 SFTP 面板 + 独立 SFTP 标签 + SSH 当前路径自动同步 + 实时下载进度 + 断点续传 + 安全暂存原子上传）、Telnet、RLogin、**Windows 原生内嵌 MsRdpClient RDP**、VNC 与串口。
- **内置 WebView2 浏览器标签页**：直接在标签页内打开内网管理后台、交换机 Web、Proxmox/ESXi 控制台，支持按源站自签证书例外、下载自动跟踪与后台标题/通知提醒。
- **原生多 Shell 与 WSL（Windows）**：基于 ConPTY 自动发现本机 **PowerShell**、**PowerShell 7 (`pwsh`)**、**CMD**、**Git Bash** 及全部 **WSL 发行版**（`wsl.exe -l -q`）。
- **快捷地址栏直连**：支持直接输入 `ssh://root@192.168.1.10:22`、`https://192.168.1.1:8443`、`powershell`、`pwsh`、`cmd`、`gitbash`、`wsl`、`wsl://Ubuntu-24.04`。

### 运维效率、内网升级、一键迁移与凭据安全
- **内网升级检测与一键原地更新**：支持启动后延迟 3 秒静默检测内网 Nginx 更新源，发现新版本时在菜单栏右上角以柔和胶囊提示（不弹窗抢焦点），点击可查看完整更新日志，并支持 **SHA-256 校验 + 一键自动退出覆盖重启**（同时保留浏览器下载兜底）。
- **会话与快捷按钮一键迁移**：支持从 **WindTerm**、**SecureCRT**（自定义 SSH2 端口、串口会话、多级分组）与 **XShell** 导入会话，支持导入 **SecureCRT 快捷按钮栏（`.ini`）** 并完整解析 `\p` 延时与转义语法。
- **会话管理与快捷命令栏**：会话管理支持**鼠标拖拽 / 右键菜单调整分组顺序**及**列宽自适应**；快捷命令栏支持按会话记忆选中分组、延时命令序列（`@delay 1.5`）、溢出展开面板与**自定义按钮宽度**（自动 / 最小宽度 / 固定统一宽度）；命令输入窗口支持多目标广播（逐行、定时、Hex、按终端独立编码）。
- **标签页与分屏工作流**：无标签数限制，支持合并右侧标签页、将单分屏或全部分屏还原为独立标签页、右键复用会话紧邻当前标签页打开、标签悬停切换、后台输出活跃提醒、双击行为自定义、启动自动恢复标签、Dige Black 等现代暗色皮肤与多套可切换应用图标。
- **DPAPI 凭据加密与独立数据目录**：保存的凭据通过 Windows DPAPI 加密；用户数据独立保存在 `%LOCALAPPDATA%\FOSTerm\`（覆盖更新程序目录不会丢失数据；从 v0.1.8 及更早版本升级时首次启动自动从 `%LOCALAPPDATA%\aoyiduo\woterm\fosterm\` 无损复制迁移）。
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

- **开源协议**：FOSTerm 为自由开源软件，遵循 **[Apache License, Version 2.0](LICENSE.txt)** 协议发布。
- **来源致谢**：本项目来源于开源项目 **[WoTerm](https://github.com/aoyiduo/woterm)**（原著作权归属 Guangzhou AoYiDuo Network Technology Co.,Ltd.，Apache License 2.0 协议）。本项目严格遵守 Apache-2.0 第 4 条款，保留上游源代码文件中的原始版权与协议声明，详细归属见根目录 [NOTICE](NOTICE) 文件。
- **完全开源实现**：本仓库包含开源社区版 `kxver/` 实现，不依赖闭源商业授权组件，也移除了所有商业付费引导和联网授权检测，保证代码完全透明、可审计。
- **第三方开源组件**：项目依赖 Qt 5、libssh、OpenSSL、FreeRDP、SQLite / SQLiteCpp、WinPTY、PtyQt、libtelnet、zlib 与 Microsoft WebView2 SDK 等开源库；预编译三方库不纳入 Git 仓库，自行源码编译时需置于 `third/` 目录。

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

## 自动化构建、发版与内网部署指南（维护者 / AI Agent 操作手册）

项目已配置 GitHub Actions 工作流（[`.github/workflows/build-win64.yml`](.github/workflows/build-win64.yml)），基于 `windows-2022`（MSVC 2022 x64 + Qt 5.15.2）自动完成编译、测试、便携版打包、生成内网升级清单 `latest.json` 与 GitHub Release 发布。

### 一、自动化触发机制
- **推送 `main` 分支或提交 PR**：
  1. 自动安装 Qt 5.15.2（`msvc2019_64` + `qtcharts`）并初始化 MSVC 2022 x64 环境。
  2. 从预发布标签 `deps-win64-v1` 下载并校验三方预编译依赖包（带 SHA-256 校验与 Actions 缓存）。
  3. 自动运行 `lrelease` 编译中文语言包 `private/languages/woterm_zh.qm`。
  4. 全量编译 Release x64（`bin/fosterm.exe` 及 `kx*.dll`）。
  5. 通过 `tests/run_tests.ps1` 编译并运行全部自动化测试套件。
  6. 通过 [`scripts/package_win64_portable.ps1`](scripts/package_win64_portable.ps1) 打包便携版 ZIP、读取 [`scripts/releases.json`](scripts/releases.json) 自动生成包含中文更新日志与历史记录的 `latest.json`，并在隔离 `PATH` 环境下执行冒烟启动校验。
  7. 上传构建产物 Artifact（`FOSTerm-dev-<sha>-win64-portable`）。
- **推送 `v*` 版本标签（如 `v0.1.11`）**：
  - 完整执行以上所有步骤后，自动创建/更新对应的 **GitHub Release**，附带三个资产：
    - `FOSTerm-<tag>-win64-portable.zip`（解压即用便携版）
    - `SHA256SUMS.txt`（校验文件）
    - `latest.json`（内网升级与 Web 前端更新日志统一清单）

### 二、外网 GitHub 发布新版本步骤（开发者 / AI Agent 可直接执行）
1. 确认工作区干净、`main` 已与远端同步：
   ```powershell
   git fetch --all --prune
   git status
   ```
2. 更新版本号与中文更新日志并推送 `main`：
   - 修改 [`woterm/version.h`](woterm/version.h) 中的 `WOTERM_VERSION`（例如改为 `"0.1.11"`）。
   - 在 [`scripts/releases.json`](scripts/releases.json) 的 `releases` 顶部新增该版本的 `version`、`release_date` 与中文 `changelog` 列表。
   ```powershell
   git add woterm/version.h scripts/releases.json
   git commit -m "chore(release): bump version to 0.1.11"
   git push origin main
   ```
3. 查看当前最新正式版标签（忽略 `deps-*` 依赖预发布标签）并打新标签推送：
   ```powershell
   git tag -l "v*" --sort=-v:refname
   git tag -a v0.1.11 -m "FOSTerm v0.1.11"
   git push origin v0.1.11
   ```
4. 跟踪云端构建状态直至全部通过：
   ```powershell
   gh run list --workflow=build-win64.yml --limit 3
   gh run watch <run-id>
   ```
5. 验证 Release 页面及三个附件（ZIP + `SHA256SUMS.txt` + `latest.json`）已完整发布：
   ```powershell
   gh release view v0.1.11
   # 如需将 Release 正文替换为自定义中文更新说明：
   # gh release edit v0.1.11 --notes-file <notes.md>
   ```

> **手动触发测试构建（不发正式版）**：在 GitHub 仓库页面进入 **Actions -> Build & Release Windows x64 Portable -> Run workflow**（或命令行执行 `gh workflow run build-win64.yml`），即可生成可下载的便携版 Artifact 而不创建 Release。
>
> **注意事项**：
> - 请勿删除或覆盖 `deps-win64-v1` 预发布标签（除非同步更新 `.github/workflows/build-win64.yml` 中的 `DEPS_RELEASE_TAG` 和 `DEPS_SHA256`）。
> - 如需在本地离线打包便携版与 `latest.json`，可执行：
>   `powershell -ExecutionPolicy Bypass -File scripts/package_win64_portable.ps1 -Version v0.1.11 -QtDir "C:\Qt\5.15.2\msvc2019_64" -SmokeTest`

### 三、内网 Nginx 服务器部署与双端联动
1. 从 GitHub Release 下载 **`FOSTerm-vX.Y.Z-win64-portable.zip`** 与 **`latest.json`**，拷贝进内网并放到 Nginx 静态目录（对应访问地址 `http://10.190.167.117:8081/pool/fosterm/`）：
   ```text
   <nginx_root>/pool/fosterm/
   ├── latest.json                         # 覆盖为最新版本清单
   ├── FOSTerm-v0.1.10-win64-portable.zip  # 历史包可保留
   └── FOSTerm-v0.1.11-win64-portable.zip  # 新版本压缩包
   ```
2. 验证上线成功：
   ```bash
   curl -i --max-time 10 "http://10.190.167.117:8081/pool/fosterm/latest.json"
   curl -I --max-time 10 "http://10.190.167.117:8081/pool/fosterm/FOSTerm-v0.1.11-win64-portable.zip"
   ```
3. **同一份 `latest.json` 双端复用**：
   - **FOSTerm 客户端**：默认内置更新源 `http://10.190.167.117:8081/pool/fosterm/`（支持弹窗内自定义或通过程序根目录 `update.json` 覆盖）；启动 3 秒后静默检查，发现新版本时在菜单栏右上角显示 `● 发现新版本 vX.Y.Z` 胶囊，点击查看更新说明（跨版本自动合并 `history`）并可一键 SHA-256 校验、覆盖重启升级。
   - **内网 Web 前端**：直接 `fetch('/pool/fosterm/latest.json?t=' + Date.now())` 即可渲染最新版本号、发布日期、大小、SHA-256、下载链接、本次更新说明（`changelog`）和历史版本时间线（`history`）；若跨域读取，在 Nginx 对应 `location` 中加一行 `add_header Access-Control-Allow-Origin *;` 即可。
