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
   cmake -B build -G "Visual Studio 17 2022" -A x64 -DCMAKE_PREFIX_PATH="C:/Qt/5.15.2/msvc2019_64"
   cmake --build build --config Release --parallel
   ```
4. 编译产物位于 `bin/fosterm.exe`，运行时需与同级 `private/` 资源目录一起存放。
