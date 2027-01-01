# FOSTerm Rust 版 M0–M6 验收交付报告

> 架构：纯 Rust + Win32 Native + GDI ClearType（零 GPU / 零 OpenGL / 零 Qt DLL）  
> 目标环境：Windows 10 / 11 x64（含无独立显卡虚拟机环境）

---

## M7 修复复验

**当前建议继续并行试用，保留旧版。** 下表记录自动化证据。第三节的真实设备、Herdr 和网络联调仍待完成，不能据此认定已满足全面替换条件。

| 范围 | 已验证 | 边界 |
| --- | --- | --- |
| 文件传输 | 覆盖失败保留原件，目录不自动授权覆盖，早期失败释放队列。内存 SFTP v3 服务模拟中断，在新连接上验证双向续传及逐字节结果 | 同一窗格重连后点“重试失败”。进度仅在本次运行保留，关闭窗格会放弃进度。远端掉线时可能留下临时文件。续传核对源大小、时间和断点前最多 64 KiB 的数据 |
| 输入与分屏 | 4,096 条输入按序到达，排队写入可撤销，重连重置终端状态。可通过 [shortcuts.conf](shortcuts.zh-CN.md) 改绑 | 真实分屏焦点切换、Herdr 组合键、鼠标和 IME 仍需实机对照 |
| 资料迁移 | Qt 5.15.2 的 HostInfo 与 QSettings 样本，TERM、分组绑定、跳板引用、失败回滚 | 分组绑定从同目录的 cfg 读取。无法解析的跳板配置、分号分隔的多跳字符串和跳过导入的依赖需手动核对，连接前会校验整条路径 |
| 更新 | 隔离模拟文件验证缺少清单、错误清单、正常升级、回退 | 默认读取 ZIP 同名 .sha256，缺少或不匹配时拒绝升级。需使用可信来源提供的清单 |
| 构建 | cargo test --workspace --offline --locked 共 70 项通过，Windows x64 Release 编译通过 | [模块划分与入口](rust-module-map.zh-CN.md)。下文性能数据为 M6 历史记录，本轮未重新测量 |

## 一、M0–M6 提交范围

| 里程碑 | 核心交付内容 | 代码基线 / 状态 |
|---|---|---|
| **M0 可放心试用** | `FOSTERM_DATA_DIR` 隔离目录、SQLite `quick_check` 与显式故障恢复弹窗、SSH TOFU `known_hosts` 主机指纹与多轮交互认证、菜单/工具栏统一可用态与对话框键位规范 | ✅ 已推送 (`231ee25`) |
| **M1 日常连接** | 旧版 `server.db` 只读副本迁移（预览 + 跳过/重命名策略）、多级嵌套会话树与最近连接、严格快速连接解析（PowerShell / pwsh / CMD / Git Bash / WSL / COM / IPv6）、标签右键与忙碌传输保护 | ✅ 已推送 (`231ee25`) |
| **M2 终端主力版** | UTF-8 / GBK 双向流式编码、全缓冲查找与高亮、去 ANSI 会话日志、只读锁、`Ctrl+滚轮`/`Ctrl+=/-/0` 缩放、`F11` 全屏、多行粘贴预览与逐行延迟、非抢焦 5 条命令历史补全、Herdr/TUI 完整协议与会话级覆盖 | ✅ 已推送 (`420bf3d`) |
| **M3 多会话协作** | 外层二叉树分屏（左右/上下/合并右侧/拆出独立标签/关闭单窗格，全程不断连）、后台标签未读输出圆点提醒、快捷命令管理器（增删改与持久化排序）、可折叠命令输入与安全多目标广播（逐目标编码、连接代次守护、默认排除只读与 TUI） | ✅ 已推送 (`e9d66c7`) |
| **M4 文件工作流** | SFTP 多选与隐藏文件切换、递归目录上传/下载/删除、独立批量传输队列（暂停/继续/重试失败/取消/详情窗）、上传多点取消+目录防覆盖回滚、下载独占 `.part` 暂存与大小校验提交、独立 SFTP 标签页 | ✅ 已推送 (`7e43a91`) |
| **M5 扩展覆盖** | 纯 Rust Telnet（IAC/NAWS/TTYPE）与 RLogin（RFC 1282）、SSH 多跳跳板机（ProxyJump `direct-tcpip`）与本地端口转发（`-L`）、串口全参数与 `WM_DEVICECHANGE` 热插拔提醒、SSH 指纹/Ed25519 密钥管理、统一默认参数原生 RDP 与 Web 独立窗启动、旧库迁移支持 6 类协议 | ✅ 已推送 (`e73c50b`) |
| **M6 替换验收** | 主窗口部分标签与菜单支持中英文切换，部分对话框仍为中文、侧栏宽度与左右互换持久化、独立更新通道策略与 SHA-256 校验、便携版构建脚本（ZIP + `.sha256`）与一键升级/回退脚本 | ✅ 本轮交付 |

---

## 二、M6 原始实测数据（Windows x64 Release）

| 验证维度 | 实测结果 |
|---|---|
| `cargo test --workspace --offline` | **59 / 59 通过**，0 失败，0 告警（`fosterm-core` 17、`fosterm-term` 15、`fosterm-app` 12、`fosterm-net` 6、`fosterm-import` 4、`fosterm-storage` 3、`fosterm-vault` 2） |
| Release 编译（`fosterm-app`） | 0 告警，单文件 `fosterm.exe` **9.96 MB** |
| 便携版压缩包（`FOSTerm-rust-v0.2.0-windows-x64-portable.zip`） | **4.12 MB**（附独立 `.sha256` 校验清单） |
| 冷启动至主窗口就绪（隔离 `FOSTERM_DATA_DIR`） | **457 ms** |
| 空闲工作集 / 私有内存 / 句柄数 | **21.70 MB** / **6.65 MB** / **216 Handles** |
| GPU / 3D / Qt 运行时 DLL 依赖 | **NONE**（`opengl` / `d3d` / `dxgi` / `vulkan` / `qt5` / `qt6` 均未加载） |
| 内网 SHA-256 校验升级与 `-Rollback` 回退实测 | **通过**（校验一致后备份 `.prev` 覆盖更新，回退完整恢复旧二进制，用户资料库零改动） |

---

## 三、待实机联调与显式延期清单

为保证验收口径透明，以下项目尚未在真实外部硬件或内嵌第三方控件环境下运行，需在目标业务机上补充联调或按需排期：

### 待实机联调项（核心协议代码与单测已就绪）
1. **真实 SSH 服务器与跳板链联调**：Linux OpenSSH 多轮 2FA 交互认证、密钥变更 MITM 拦截、多跳 ProxyJump、`-L` 端口转发及真实大文件 SFTP 断网重传。
2. **Herdr / Vim / tmux 实机交互**：在 SSH Linux、Windows ConPTY 及 WSL 内实机核对三种右键策略、Kitty / `modifyOtherKeys` 组合键、OSC 52 剪贴板写入及退出后历史恢复。
3. **物理 USB 转串口设备**：真实 `COM` 端口收发、热插拔事件及不同波特率/流控硬件设备。
4. **多显示器跨 DPI 拖动**：100% ↔ 150% 跨屏拖动下的 GDI 字体与分屏网格自适配视觉核查。

### 明确延期项（不阻塞 SSH / 串口 / SFTP 主力版试用）
1. **VNC 协议客户端**：暂未内置；旧库迁移预览会显式列出 VNC 条目，依赖 VNC 的场景可继续与旧版并存使用。
2. **内嵌 ActiveX RDP / WebView2 标签托管**：当前采用统一参数拉起原生 `mstsc.exe` 与 Edge `--app=` 独立窗口以维持 <10 MB 零外部 DLL 体积；若后续明确需要标签内嵌再另行立项。
3. **Playbook / 脚本扩展与数据库远程备份同步**：待核实实际业务使用频次后单独规划。

---

## 四、并存部署、升级与回退说明

- **数据完全隔离**：Rust 版默认读写 `%LOCALAPPDATA%\FOSTerm\fosterm.db`，绝不修改旧版 `server.db`；如需便携目录隔离可设置 `FOSTERM_DATA_DIR`。
- **一键打包便携版**：
  ```powershell
  powershell -ExecutionPolicy Bypass -File .\fosterm-rs\scripts\package-portable.ps1 -Version 0.2.0
  ```
- **内网校验升级**：
  ```powershell
  powershell -ExecutionPolicy Bypass -File .\update-and-rollback.ps1 -ZipPath .\FOSTerm-rust-v0.2.0-windows-x64-portable.zip -ChecksumPath .\FOSTerm-rust-v0.2.0-windows-x64-portable.zip.sha256
  ```
- **一键回退上一版本**：
  ```powershell
  powershell -ExecutionPolicy Bypass -File .\update-and-rollback.ps1 -Rollback
  ```
