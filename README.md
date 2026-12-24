<p align="center">
  <img src="doc/fosterm.png" width="64" alt="FOSTerm — 开源多协议终端与远程工作台">
</p>

<h1 align="center">FOSTerm</h1>

<p align="center">
  <strong>独立开源的多协议终端与远程工作台（Windows x64 绿色便携版）</strong>
</p>

<p align="center">
  <a href="LICENSE.txt">Apache-2.0 许可证</a> |
  <a href="NOTICE">开源声明 (NOTICE)</a> |
  <a href="scripts/releases.json">版本更新日志</a>
</p>

---

## 项目简介

**FOSTerm** 是一款独立维护、100% 开源、轻量的桌面端运维与开发工作台，面向运维工程师、网络工程师与开发者。它在一个客户端内整合了多种远程协议（**SSH1/SSH2、SFTP、Telnet、RLogin、Windows 原生内嵌 RDP、VNC、串口**）、**内置 WebView2 浏览器标签页**，以及本地终端（**PowerShell、PowerShell 7、CMD、Git Bash、WSL 发行版**）。

底层基于 **libvterm v0.3.3**，兼容现代 TUI / AI Agent 终端协议，交互习惯借鉴 **WindTerm** 与 **SecureCRT**，默认采用 **Dige Black** 深色主题与配色方案；全代码无商业授权限制、无遥测上报，基于 **Apache License 2.0** 协议发布。

---

## 核心特性

### 现代终端引擎（`libvterm v0.3.3`）
- **全面兼容现代 TUI 与 AI Agent**：支持完整 UTF-8、24 位真彩色、Kitty 键盘协议、OSC 7 工作目录上报、OSC 99 桌面通知、窗口缩放自动重排，以及 100%–150% DPI 下的清晰字体渲染与跨屏自适应。
- **终端输出语法高亮**：自动高亮时间戳、IPv4/IPv6/MAC 地址、URL、文件路径与日志级别（`ERROR`/`WARN`/`OK`），不干扰原有 ANSI 配色及全屏 TUI 应用。
- **智能命令自动补全**：自动学习历史命令（过滤敏感凭据与密码），跟随光标弹出补全候选框。
- **安全粘贴与多行控制**：支持括号粘贴（`?2004h`）、Shift+Insert / Ctrl+V / 右键粘贴模式，以及可编辑的**多行粘贴确认弹窗**（支持逐行延时 `ms`，适配交换机/路由器 `y/n` 交互确认场景）。

### 多协议支持、内置浏览器与原生 RDP
- **远程协议**：SSH1/SSH2、SFTP（按标签页独立记忆展开状态的侧边栏 + 独立 SFTP 标签页 + SSH 目录自动同步 + 实时下载进度 + 断点续传 + 原子上传）、Telnet、RLogin、**Windows 原生内嵌 MsRdpClient RDP**、VNC、串口。
- **内置 WebView2 浏览器标签页**：在标签页内直接打开内网管理后台、交换机 Web、Proxmox/ESXi 控制台及 Web 聊天工具，支持后台页面标题/通知动态高亮与自签名证书放行。
- **本地多 Shell 与 WSL（Windows）**：自动发现 **Windows PowerShell**、**PowerShell 7 (`pwsh`)**、**CMD**、**Git Bash** 以及已安装的 **WSL 发行版**。
- **快速连接 URI 栏**：支持直接输入 `ssh://user@host:port`、`https://192.168.1.1:8443`、`powershell`、`pwsh`、`cmd`、`gitbash`、`wsl`、`wsl://Ubuntu-24.04` 等一键直连。

### 效率、迁移、内网升级与安全
- **内网升级检测与一键更新**：支持启动后静默检测内网 Nginx 更新源，发现新版本时在菜单栏右上角以柔和胶囊提示（不打断当前终端操作），点击可查看完整更新日志，并支持 **SHA-256 校验 + 一键自动退出覆盖重启**（同时提供浏览器下载兜底）。
- **一键导入会话与按钮栏**：支持导入 **WindTerm**、**SecureCRT**（含自定义 SSH2 端口、串口、嵌套分组及按钮栏 `.ini`）与 **XShell** 会话。
- **灵活的会话管理与快捷命令栏**：会话管理支持**鼠标拖拽/右键菜单调整分组顺序**与**列宽自适应**；快捷命令栏支持按会话记忆分组、自定义按钮宽度与延迟命令序列（`@delay 1.5`）；命令输入框支持多目标广播、定时发送与 Hex 模式。
- **标签页与分屏工作区**：无标签页数量上限，支持分屏合并与还原、右键复用会话紧邻当前标签页打开、后台输出活动高亮、可配置双击标签页行为、关闭自动记忆并在启动时恢复标签页，内置 Dige Black / 深色 / 浅色多套皮肤。
- **DPAPI 凭据加密与独立数据目录**：保存的密码及常用账号组使用 Windows DPAPI 加密存储；用户数据独立保存在 `%LOCALAPPDATA%\FOSTerm\`（覆盖更新程序目录不会丢失任何数据；从 v0.1.8 及更早版本升级时自动无损迁移旧目录）。
- **中英双语界面**：内置完整 **简体中文** 与 **English** 界面。

---

## 常用快捷键

| 快捷键 | 功能说明 |
| --- | --- |
| `Alt+S` | 打开 / 聚焦会话管理标签页 |
| `Alt+Q` | 打开快速连接 |
| `Alt+N` | 新建会话 |
| `Alt+L` | 打开默认本地终端 |
| `Alt+O` | 打开当前会话选项（外观、按键映射、键盘方案、高级） |
| `Ctrl+Tab` / `Ctrl+Shift+Tab` | 切换到下一个 / 上一个标签页 |
| `Ctrl+1..9` / `Alt+1..9` | 快速切换到第 1..9 个标签页 |
| `Ctrl+Shift+D` | 复制当前标签页 |
| `Ctrl+Shift+W` / `Ctrl+F4` | 关闭当前标签页 |
| `Ctrl+Shift+A` | 全选终端内容 |
| `Ctrl+V` / `Ctrl+Shift+V` | 粘贴剪贴板内容到当前终端 |
| `鼠标右键` | 打开终端右键菜单（或按设置直接粘贴） |

---

## 外网发版与内网部署发布流程

FOSTerm 采用**「外网 GitHub 自动构建打包 → 产物拷贝至内网 Nginx 发布」**的双网协同流程。打包产物自带标准 `latest.json`，一份文件同时供 **FOSTerm 客户端自动更新** 和 **内网 Web 前端展示更新日志** 使用。

### 一、外网 GitHub 发版步骤（维护者 / AI 执行）

1. **同步代码并确认工作区干净**：
   ```bash
   git fetch --all --prune
   git status
   ```
2. **更新版本号与中文更新日志**：
   - 修改 [`woterm/version.h`](woterm/version.h) 中的 `WOTERM_VERSION`（例如改为 `"0.1.11"`）。
   - 在 [`scripts/releases.json`](scripts/releases.json) 的 `releases` 数组**最顶部**新增该版本条目（填写 `version`、`release_date` 与中文 `changelog` 列表）。
   - 提交并推送到 `main`：
     ```bash
     git add woterm/version.h scripts/releases.json
     git commit -m "chore(release): bump version to 0.1.11"
     git push origin main
     ```
3. **打语义化版本 Tag 并推送以触发自动发版**：
   ```bash
   # 查看已有最新版本 tag（忽略 deps-* 依赖包 tag）
   git tag -l "v*" --sort=-v:refname

   # 创建并推送新版本 tag
   git tag -a v0.1.11 -m "FOSTerm v0.1.11"
   git push origin v0.1.11
   ```
4. **监控 GitHub Actions 构建与测试**：
   GitHub Actions（[`.github/workflows/build-win64.yml`](.github/workflows/build-win64.yml)）会在 `windows-2022` 上自动完成：
   - 编译中文翻译（`lrelease` → `woterm_zh.qm`）；
   - MSVC 2022 x64 Release 编译；
   - 运行全部自动化测试套件（`tests/run_tests.ps1`）；
   - 调用 [`scripts/package_win64_portable.ps1`](scripts/package_win64_portable.ps1) 打包便携版 ZIP、生成 `SHA256SUMS.txt` 与包含完整中文 `changelog` + `history` 的 `latest.json`，并执行隔离 `PATH` 启动冒烟测试；
   - 自动创建对应 `v*` 的 GitHub Release 并上传以下三个资产：
     - `FOSTerm-vX.Y.Z-win64-portable.zip`
     - `SHA256SUMS.txt`
     - `latest.json`
   ```bash
   gh run list --workflow=build-win64.yml --limit 3
   gh run watch <run-id>
   ```
5. **检查 Release 资产（可选补充中文 Release 说明）**：
   ```bash
   gh release view v0.1.11
   # 如需将 Release 页面正文替换为中文更新说明：
   # gh release edit v0.1.11 --notes-file <notes.md>
   ```

> **仅构建测试包（不发 Release）**：可在 GitHub 页面点击 **Actions → Build & Release Windows x64 Portable → Run workflow**（或执行 `gh workflow run build-win64.yml`），产出的测试包会保存在 Workflow Artifacts 中。  
> **注意**：请勿删除或覆盖预发布依赖标签 `deps-win64-v1`，除非同步更新工作流中的 `DEPS_RELEASE_TAG` 与 `DEPS_SHA256`。

---

### 二、内网 Nginx 服务器部署步骤

从 GitHub Release 下载新版本的 **`FOSTerm-vX.Y.Z-win64-portable.zip`** 与 **`latest.json`**，拷贝进内网后交给内网服务器（或内网 AI）部署：

1. **放置文件**：将两个文件放入 Nginx 静态目录（对应访问路径 `http://10.190.167.117:8081/pool/fosterm/`）：
   ```text
   <nginx_root>/pool/fosterm/
   ├── latest.json                         # 覆盖为最新一份
   ├── FOSTerm-v0.1.10-win64-portable.zip  # 历史包可保留供回退
   └── FOSTerm-v0.1.11-win64-portable.zip  # 新版本压缩包
   ```
2. **验证线上可访问**：
   ```bash
   curl -i --max-time 10 "http://10.190.167.117:8081/pool/fosterm/latest.json"
   curl -I --max-time 10 "http://10.190.167.117:8081/pool/fosterm/FOSTerm-v0.1.11-win64-portable.zip"
   ```
   确认均返回 `HTTP/1.1 200 OK`、JSON 中中文无乱码且 ZIP 返回正确的 `Content-Length` 即可完成上线。

---

### 三、`latest.json` 数据格式与双端联动说明

CI 自动生成的 `latest.json`（UTF-8 无 BOM）示例如下：

```json
{
  "version": "0.1.11",
  "release_date": "2026-12-25",
  "package_url": "FOSTerm-v0.1.11-win64-portable.zip",
  "sha256": "4a02825dcb486bc5b736b7caf599db8d...",
  "size": 41562191,
  "changelog": [
    "新增：帮助菜单内网升级检测、右上角胶囊提示与一键自动升级"
  ],
  "history": [
    {
      "version": "0.1.11",
      "release_date": "2026-12-25",
      "package_url": "FOSTerm-v0.1.11-win64-portable.zip",
      "changelog": [
        "新增：帮助菜单内网升级检测、右上角胶囊提示与一键自动升级"
      ]
    }
  ]
}
```

- **FOSTerm 客户端侧**：
  - **更新源优先级**：`弹窗内自定义设置` ＞ `程序根目录/update.json`（格式 `{"update_url": "http://..."}`） ＞ `内置默认地址 (http://10.190.167.117:8081/pool/fosterm/)`。
  - **检测机制**：启动后延迟 3 秒静默请求 `latest.json?_t=<时间戳>`（默认开启，可在更新弹窗中关闭）；发现新版本时仅在菜单栏右上角显示 `● 发现新版本 vX.Y.Z` 胶囊，绝不主动弹窗或静默升级。
  - **跨版本日志**：如果用户跨多个版本升级，客户端会自动从 `history` 中合并展示所有高于当前版本的更新说明。
  - **安全升级**：点击“立即下载并升级”后先校验目录写权限 → 流式下载 → SHA-256 校验 → 系统 `tar.exe` 临时解压验包 → 退出并覆盖重启（保留全部用户配置与已开标签页）；如遇只读目录或安全软件拦截，可随时点击“浏览器下载”手动覆盖。
- **内网 Web 前端侧**：
  - 前端直接 `fetch('/pool/fosterm/latest.json?t=' + Date.now())` 即可渲染最新版本号、发布日期、文件大小、SHA-256、下载链接、本次更新说明（`changelog`）与历史版本时间线（`history`）。
  - 若 Web 前端与 `10.190.167.117:8081` 不同源，在 Nginx 对应 `location` 中添加 `add_header Access-Control-Allow-Origin *;` 即可跨域读取。

---

## 本地从源码构建（Windows x64）

1. 安装 **Visual Studio 2022 Build Tools（MSVC x64）**、**CMake 3.20+** 与 **Qt 5.15.x（`msvc2019_64`）**。
2. 将所需第三方依赖放入 `third/` 目录（参见根目录 `CMakeLists.txt`）。
3. 配置并编译：
   ```bat
   cmake -B build -G "Visual Studio 17 2022" -A x64 -DCMAKE_PREFIX_PATH="C:/Qt/5.15.2/msvc2019_64" -DCMAKE_POLICY_VERSION_MINIMUM=3.5
   cmake --build build --config Release --parallel
   ```
4. 编译产物位于 `bin/fosterm.exe`，配套资源目录为同级的 `private/`。
5. 如需本地直接打出绿色便携 ZIP 包与 `latest.json`：
   ```powershell
   powershell -ExecutionPolicy Bypass -File scripts/package_win64_portable.ps1 `
     -Version v0.1.11 -QtDir "C:\Qt\5.15.2\msvc2019_64" -SmokeTest
   ```

---

## 开源协议与项目溯源

- **开源协议**：FOSTerm 基于 **[Apache License, Version 2.0](LICENSE.txt)** 协议发布，免费且完全开源。
- **项目溯源**：FOSTerm 衍生自开源项目 **[WoTerm](https://github.com/aoyiduo/woterm)**（Copyright &copy; 广州奥易多网络科技有限公司，Apache License 2.0）。所有上游源文件的原始版权与许可头均完整保留，详细声明见 [NOTICE](NOTICE)。
- **全透明社区构建**：与上游链接闭源 `kxver` 二进制的商业版不同，FOSTerm 在本仓库内提供了开源社区版 `kxver/` 实现，并移除所有商业授权与激活弹窗，保证代码完全透明可审计。
- **第三方开源库**：项目使用 Qt 5、libvterm、libssh、OpenSSL、FreeRDP、SQLite/SQLiteCpp、WinPTY、PtyQt、libtelnet、zlib 与 Microsoft WebView2 SDK 等第三方组件。预编译第三方二进制文件不提交至 Git 仓库，本地构建时请置于 `third/` 目录下。
