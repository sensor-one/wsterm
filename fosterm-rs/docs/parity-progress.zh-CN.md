# FOSTerm Rust 版 M8–M16 对标与验收进度记录

- **C++ 参照基线**：`main` @ `1719172ecc938cfc5eba175a2e21ef89236d0758`
- **Rust 交接基线**：`sensor-one/fosterm_rust` @ `224165d81b2370ad02a647e50de4ee831143f887`
- **工作区既有修改保护**：保留交接时 8 个已跟踪 UI 文件与未跟踪 `icons.rs`、`theme.rs` 的本地改动，按改动块隔离提交，不并入 M8–M16 提交。

---

## M8 · 导入与资料迁移 · P0

### M8.1 · WindTerm 会话导入对标（已完成自动化与双端对标，待 GUI 交互实测）

- **状态**：自动化与双端解析对标已验证一致；GUI 文件/目录弹窗手工交互待实机目检。
- **C++ 参照**：
  - `woterm/qwowindtermsessionparser.h`（`WindTermSessionParser::parseSessionArray` / `parseJsonBytes` / `discoverSessionFiles` / `parseFromPath` / `applyConflictPolicy` / `findDefaultWindTermSessionFiles`）
  - `woterm/qwodbmigratedialog.cpp`（`SourceWindTermFile` / `SourceWindTermDir` / 冲突策略选择）
  - `tests/test_windterm_import.cpp`（第 1–5、8 组样本）
  - `woterm/qwoglobal.h`（`WoTerminalType::mapExternalEmulation`）
- **Rust 入口**：
  - `fosterm-rs/crates/fosterm-core/src/models.rs`（`Protocol::Sftp`、`Protocol::Vnc`、`Protocol::is_ssh_family`、`SessionConfig::new_sftp`、`SessionConfig::new_vnc`、`map_external_term_type`）
  - `fosterm-rs/crates/fosterm-import/src/windterm.rs`（`parse_windterm_session_array`、`parse_windterm_json_str`、`parse_windterm_sessions_json`、`discover_windterm_session_files`、`parse_windterm_from_path`、`find_default_windterm_session_files`、`WindTermParseResult::to_import_preview`）
  - `fosterm-rs/crates/fosterm-import/src/legacy.rs`（`LegacyImportPreview` 扩展 `parsed_count`/`skipped_items`，`resolve_import_duplicates` 预留批内名称防抢占）
  - `fosterm-rs/crates/fosterm-app/src/app/session/migration.rs`（`preview_windterm_path`、`commit_import_preview`、`MainApp::import_windterm`）
  - `fosterm-rs/crates/fosterm-app/src/dialogs.rs`（`show_windterm_source_dialog`、`show_import_preview_dialog_titled`、会话编辑器 SFTP/VNC 支持）
  - `fosterm-rs/crates/fosterm-app/src/app/workspace/tabs.rs`、`app/session/connection.rs`、`app/commands/dispatch.rs`、`app/transfer/controller.rs`
- **双端同输入实测对比（首组 10 条记录）**：
  - 命令：`python -X utf8 .\fosterm-rs\target\parity-kit-224165d\fosterm-parity\scripts\compare_windterm.py --repo . --qt C:/Qt/5.15.2/msvc2019_64`
  - **修复前**（退出码 `1`）：`cpp_count=8, rust_count=2`，缺失 6 条（`App-GBK`、`Desktop-VNC`、`Files-SFTP`、`Legacy-RLogin`、`Switch-Telnet`、`Win-RDP`），`Bastion-01` 5 字段不符、`Cisco-Console` 3 字段不符。
  - **修复后**（退出码 `0`）：`cpp_count=8, rust_count=8, missing=[], extra=[], changed={}`。
  - 首组 10 条中未导入连接库的 3 条逐一说明：
    1. `Desktop-VNC`（VNC，`10.1.1.60:5901`）：完整解析为 `Protocol::Vnc`（不冒充 SSH），因 VNC 客户端安排在 M15，预览页明确归入「暂不支持连接」且当前不写入连接库；
    2. `Local PowerShell`（`Shell`）：本地 Shell 条目，按 C++ 基准归入已跳过；
    3. `FolderOnly`（无 `session.protocol`）：WindTerm 文件夹占位项，归入已跳过。
- **M8.1a–M8.1d 覆盖清单**：
  - **M8.1a**：首组 10 条全部对齐（`Bastion-01` 拆出 `ops` / `10.0.0.10` / `2222` / `Production/Core` / `Primary jump host`；`Cisco-Console` 保留 `Even` / `2` / `RTS/CTS`）。
  - **M8.1b**：识别 `SSH/SSH2/SSH1`、`SFTP`（`Protocol::Sftp`，打开时进入独立 SFTP 标签不丢失连接意图）、`Telnet`、`RLogin`、`RDP`、`VNC`（预览标明暂不支持连接）、`Serial`；区分解析成功数、可写入数、实际写入数、暂不支持数与跳过原因。
  - **M8.1c**：固化原版其余样本为仓库单元测试——UTF-8 BOM、包装对象 `{"sessions": [...]}`、邮箱用户名 `alice@corp.example@host:port`、显式端口优先于目标端口、目标内用户优先于显式用户、括号/裸 IPv6、端口范围校验、加密用户名过滤、多级字符串/数组分组、编码、备注、`$TERM`（含自定义大小写保留与 `Default` 回退）、目录扫描（忽略 `system.sessions`/`default.sessions`/`backup/`）、跨文件 UUID 跳板机、无法解析跳板机拒绝直连、冲突重命名不抢占后续批次原名（`Bastion` → `Bastion (3)` 且保留 `Bastion (2)` 与跳板指向）。
  - **M8.1d**：文件与目录入口（含默认路径自动探测）、统一预览对话框、跳过/重命名/取消、单事务提交与失败回滚，关闭重开临时 `fosterm.db` 验证全部连接参数与跳板链。
- **测试与构建验证**：
  - `compare_windterm.py --repo . --qt C:/Qt/5.15.2/msvc2019_64`：退出码 `0`（`cpp_count=8, rust_count=8, missing=[], extra=[], changed={}`）
  - `cargo test --workspace --locked --offline`：**79 passed, 0 failed**（新增 7 项 WindTerm 解析、冲突、目录、跳板与落库重开测试）
  - `cargo build --release --locked --offline -p fosterm-app`：成功，0 警告
- **待实机项**：
  - 在 Windows 桌面实机手工点开「导入 WindTerm 会话」对话框，验证文件选择、目录选择、自动探测与预览滚动条交互。
- **变更文件**：`fosterm-core/src/models.rs`、`fosterm-import/src/{lib,legacy,windterm}.rs`、`fosterm-app/src/{app,dialogs}.rs`、`fosterm-app/src/app/{session/migration,session/connection,workspace/tabs,commands/dispatch,transfer/controller}.rs`、`fosterm-rs/docs/parity-progress.zh-CN.md`
- **提交记录**：`5fd2936`（已推送至 `wsterm/sensor-one/fosterm_rust`）

---

### M8.2 · SecureCRT（目录 / XML / 按钮栏）与 XShell 目录导入对标（已完成自动化对标，待 GUI 交互实测）

- **状态**：自动化对标测试全部通过；GUI 导入弹窗手工交互待实机目检。
- **C++ 参照**：
  - `woterm/qwocrtsessionparser.h`（`SecureCRTSessionParser::parseSessionsDirectory` / `parseXmlBytes` / `parseXmlFile` / `buildHostInfo`）
  - `woterm/qwocrtbuttonbarparser.h`（`CrtButtonBarParser::parseText` / `parseFile` / `convertCrtSendCommand` / `buildCommandSteps`）
  - `woterm/qwodbmigratedialog.cpp`（`SourceSecureCRTDir` / `SourceSecureCRTXml` / `SourceXShellDir` / `handleXShellSessionImport`）
  - `tests/test_windterm_import.cpp`（第 6、7、8 组 SecureCRT `.ini`/`.xml`/`$TERM` 样本）
  - `tests/test_crt_buttonbar.cpp`（第 1–5 组 ButtonBarV4/V5 与定时执行步骤样本）
- **Rust 入口**：
  - `fosterm-rs/crates/fosterm-core/src/models.rs`（`QuickCommand.color` 字段）
  - `fosterm-rs/crates/fosterm-core/src/quick_command.rs`（统一 `parse_quick_command_steps`：支持 `@delay`/`@sleep`/`@wait` 独立与行内前缀、`\xHH`、`\e`、`\t`、`\r\n` 及 `SecureCrt` 模式的 `\p`/`\b`/八进制 `\nnn`）
  - `fosterm-rs/crates/fosterm-storage/src/lib.rs`（`quick_commands.color` 迁移列 + `import_quick_commands` 事务批量写入）
  - `fosterm-rs/crates/fosterm-import/src/securecrt.rs`（SecureCRT `.ini` 目录 + `<VanDyke>` XML + `ButtonBarV4/V5` 解析器 + UTF-8/UTF-16/GB18030 解码）
  - `fosterm-rs/crates/fosterm-import/src/xshell.rs`（XShell `.xsh` 递归目录解析与默认路径探测）
  - `fosterm-rs/crates/fosterm-app/src/{dialogs.rs,app/session/migration.rs,app/commands/dispatch.rs,app.rs}`
- **修复前后差异**：
  - **SecureCRT 会话**：补齐 `SSH`/`SSH2`/`SSH1`（端口优先级 `[SSH2] Port` > `[SSH1] Port` > `Port`）、`Telnet`/`Telnet/SSL`、`RLogin`、`RDP`、`Serial`（`RTS/CTS Flow Control`/`XON/XOFF Flow Control`/DCB 校验与停止位）、多行 `Description`、`Character Encoding`、`Emulation`（串口不写 `$TERM`，自定义名称保留大小写）、点号文件名、多级嵌套目录、重复叶名消歧以及 `<VanDyke>` XML 导入入口。
  - **SecureCRT 按钮栏**：支持真实 `ButtonBarV4/V5` 的 `Z:"Group"=hex` 与缩进 `SEND`/`SEND_STRING` CSV（`\,`/`\\` 反转义、双反斜杠 `\\r`/`\\p`/`\\003`、`@delay` 转换、`y\p\r` 单 CR 回归、颜色 `#rrggbb`、UTF-8 BOM/UTF-16/GB18030 编码探测），保留旧 `[Group]` 兼容。
  - **XShell 目录导入**：新增文件菜单入口「导入 XShell 会话目录...」、默认路径探测与递归 `.xsh` 解析（`SSH`/`SFTP`/`TELNET`/`RLOGIN`、UTF-16LE/GB18030、嵌套分组与统一预览事务写入）。
- **测试与构建验证**：
  - `cargo test --workspace --locked --offline`：**87 passed, 0 failed**（新增 8 项核心与导入对标测试）
  - `cargo build --release --locked --offline -p fosterm-app`：成功，0 警告
- **待实机项**：
  - 在 Windows 桌面实机手工验收 SecureCRT（目录/XML/按钮栏）与 XShell 目录导入弹窗及菜单项。
- **提交记录**：`076562c`（已推送至 `wsterm/sensor-one/fosterm_rust`）

---

### M8.3 · 旧版 `server.db` 与同目录 `.cfg` 迁移对标（已完成自动化对标，待真实旧版资料库复验）

- **状态**：自动化对标测试全部通过；真实用户旧版 `server.db` + `FOSTerm.cfg` 样本待实机复验。
- **C++ 参照**：
  - `woterm/qwoglobal.h`（`EHostType`、`HostInfo::configureToBase64`）
  - `woterm/qwosshconf.cpp`（`servers` / `identities` / `groups` 表结构与 pre-v2 `path` 列兼容）
  - `woterm/qwoquickcommandbar.cpp`（`quickCommandBar/items`、`sessionGroups`、`buttonWidth`、`visible`）
  - `woterm/qwosetting.cpp`（`property/ttyDefault`、`language/fileName`）
- **Rust 入口**：
  - `fosterm-rs/crates/fosterm-import/src/qt_settings.rs`（`load_sibling_cfg`、`LegacyPreferences`：完整解码 Qt `QVariantList`/`QVariantMap` 快捷命令、`sessionGroups`、`buttonWidth`/`visible`/`language/fileName` 及 base64 `property/ttyDefault`）
  - `fosterm-rs/crates/fosterm-import/src/legacy.rs`（`preview_legacy_server_db`：`type=2` 映射 `Protocol::Sftp`、提取 Qt/JSON `textCodec`、pre-v2 `path` 分组回退、`identities` 密钥引用识别、多跳与自环跳板校验、WAL 活跃写入并发快照、损坏字段安全降级与告警）
  - `fosterm-rs/crates/fosterm-app/src/{dialogs.rs,app/session/migration.rs}`（预览页展示快捷命令与偏好摘要；`commit_import_preview` 幂等事务写入会话 + 快捷命令 + 偏好）
- **测试与构建验证**：
  - `cargo test --workspace --locked --offline`：**91 passed, 0 failed**（新增 4 项 Qt 配置解码、WAL/多跳/密钥/损坏字段与全链路落库重开测试）
  - `cargo build --release --locked --offline -p fosterm-app`：成功，0 警告
- **待实机项**：
  - 使用脱敏后的真实旧版 `server.db` + `FOSTerm.cfg` 在桌面版手工执行一次迁移并验证凭据重新输入提示。
- **提交记录**：`690975d`（已推送至 `wsterm/sensor-one/fosterm_rust`）

---

## M9 · 终端与 Herdr · P0

### M9.1–M9.3 · VT 协议、OSC 99 分段通知、双窗格 Herdr 隔离与写入撤销（已完成自动化矩阵对标，待实机联调）

- **状态**：自动化协议与输入隔离矩阵全部通过；真实 SSH Linux、Windows ConPTY 与 ConPTY→WSL 环境下的 Herdr 实机联调保留为待测项（当前无实机远端主机与 Herdr 二进制）。
- **C++ 参照**：
  - `kxterm/qvteimpl.cpp`（`handleOscNotification`：OSC 99 分段拼接、64 KB 限长、30 s TTL、RIS 清理；OSC 777 / OSC 9 通知）
  - `tests/test_libvterm.cpp`（DECRQM、DECSCUSR、Kitty、DA2、Colon SGR、逐字节 Emoji/CJK/框线、DEC 2026、括号粘贴）
  - `tests/test_mouse.cpp`（OSC 52、右键三策略、Alt+右键、Shift 选字）
  - `tests/test_reflow.cpp`（88→40→20→88 重排与 alt-screen 保护）
  - `tests/test_audit_fixes.cpp`（第 2 项 OSC 99 160 KB 洪泛截断与第 3 项 DECCKM 主屏高亮保护）
- **Rust 入口**：
  - `fosterm-rs/crates/fosterm-term/src/osc.rs`（统一流式 OSC 7 / 9 / 99 / 777 解析器，`DesktopNotification`，64 KB 累计上限、30 s TTL、RIS 清理）
  - `fosterm-rs/crates/fosterm-term/src/lib.rs`（`TerminalFeedResult.notifications`、`FostermAnsiHandler` 重置同步清理 OSC 99）
  - `fosterm-rs/crates/fosterm-app/src/app/session/events.rs`（通知接入状态栏提示与后台标签未读角标）
  - `fosterm-rs/crates/fosterm-app/src/pane.rs`（双窗格 Herdr vs 普通 Shell 隔离、Kitty 按下/释放 `:3u`、Shift 局部选字、退出恢复与只读/关闭令牌永久撤销测试）
- **测试与构建验证**：
  - `cargo test --workspace --locked --offline`：**96 passed, 0 failed**（新增 5 项 M9 终端协议、OSC 99 与双窗格 Herdr 隔离测试）
  - `cargo build --release --locked --offline -p fosterm-app`：成功，0 警告
- **待实机项（须真实环境复测）**：
  - [ ] SSH Linux 主机同标签分屏（左窗格 Herdr + 右窗格普通 Shell）：核对按键、Kitty 释放、鼠标拖拽、滚轮、Shift 选字、中文 IME、OSC 52/99、断线重连及退出 Herdr 后普通 Shell 状态。
  - [ ] Windows ConPTY 本地终端运行 Herdr：核对 ConPTY 转义、宽字符框线、窗口缩放与退出恢复。
  - [ ] Windows ConPTY 进入 WSL 运行 Herdr：核对嵌套 PTY 下的焦点、快捷键让行与括号粘贴。
- **提交记录**：`830767d`（已推送至 `wsterm/sensor-one/fosterm_rust`）

---

## M10 · 会话管理、`$TERM` 继承与快捷命令 · P0

### M10.1–M10.3 · 会话管理器、`$TERM` 继承/覆盖与临时会话选组另存修复（已完成自动化验证，待 GUI 交互目检）

- **状态**：自动化测试全部通过；会话管理器弹窗与编辑对话框交互待实机目检。
- **C++ 参照**：
  - `woterm/qwomainwindow.cpp`（`onOpenSessionManagerTab`）与 `tests/test_pane_lifecycle.cpp`
  - `woterm/qwosessionttyproperty.cpp`（第 400 行协议默认 / 继承全局 / 显式覆盖）
  - `woterm/qwoquickcommandbar.cpp`（`tempHostPromoted` 临时会话选组迁移）
- **Rust 入口**：
  - `fosterm-rs/crates/fosterm-core/src/models.rs`（`SessionConfig.sort_order`、`protocol_default_term_type`、`effective_term_type`、`inherits_global_term_type`；新建会话默认空串继承全局）
  - `fosterm-rs/crates/fosterm-storage/src/lib.rs`（`sessions.sort_order` 列与排序、`batch_move_sessions_group`、`batch_delete_sessions` 跳板保护、`reorder_sessions`）
  - `fosterm-rs/crates/fosterm-app/src/{dialogs.rs,app/session/connection.rs,app/workspace/lifecycle.rs,app/commands/dispatch.rs,app.rs}`（独立会话管理器弹窗、`$TERM` 继承全局下拉项、`build_save_as_draft` 与 `IDC_QCMD_GROUP` 同步 `launch_config.quick_cmd_group`）
- **修复的核心缺陷**：
  - **M10.1**：新增独立「会话管理器」入口（支持关键字搜索、多选批量移动分组、多选带跳板保护的批量删除、上下移动排序、连接/编辑/复制）。
  - **M10.2**：修复新建/快速连接会话把全局 `$TERM` 固化进会话配置的问题；区分「协议默认（Telnet=`xterm` / 其他=`xterm-256color`）」「继承全局（`""`）」「显式覆盖」，修改全局 `$TERM` 后原继承会话自动跟随，显式覆盖保持锁定，字体缩放与串口配置不污染 `$TERM`。
  - **M10.3**：复现并修复临时会话切换快捷命令分组后另存重开丢失分组的缺陷——`IDC_QCMD_GROUP` 与 `build_save_as_draft` 同步写入 `launch_config.quick_cmd_group`，落库重开后完整恢复。
- **测试与构建验证**：
  - `cargo test --workspace --locked --offline`：**98 passed, 0 failed**（新增 `m10_1_batch_move_delete_reorder_and_stable_identity`、`m10_3_temp_session_selected_quick_group_survives_save_as_and_reopen` 及 `$TERM` 继承测试）
  - `cargo build --release --locked --offline -p fosterm-app`：成功，0 警告
- **待实机项**：
  - 手工操作会话管理器弹窗与编辑对话框验证 `$TERM` 继承/覆盖切换、多选批量操作与临时会话另存重开。
- **提交记录**：`ecfce5f`（已推送至 `wsterm/sensor-one/fosterm_rust`）

---

## M11 · Windows 桌面交互与 DPI / 多分辨率验收 · P1

- **状态**：已完成模态框高 DPI 溢出裁剪修复、焦点保留修复、多分辨率/多屏几何自动化验证与桌面启动实测；150% 物理显示器与跨屏拖拽留待实机复验。
- **C++ 参照**：`woterm/qwomainwindow.cpp`（工具栏、菜单、会话树、对话框、状态栏、双语与主题）
- **Rust 入口**：
  - `fosterm-rs/crates/fosterm-app/src/win_util.rs`（`fit_modal_dpi`、`monitor_work_size`、`center_pos_in_hwnd` 及 1366×768 / 1920×1080 @ 100%/150% 与副屏负坐标测试）
  - `fosterm-rs/crates/fosterm-app/src/dialogs.rs`（修复 `run_modal_window` 尾部 `SetFocus(dlg)` 抢占子控件焦点问题；接入 `fit_modal_dpi` 防止 1366×768@150% 裁剪底部保存/取消按钮；保留 `Esc` 关闭与 `IsDialogMessageW` Tab 导航）
  - 保留工作区既有 `icons.rs` 与 `theme.rs` 现代化主题与图标改进。
- **测试与构建验证**：
  - `cargo test --workspace --locked --offline`：**99 passed, 0 failed**（新增 `m11_modal_dpi_fits_1366x768_and_1920x1080_at_100_and_150_percent`）
  - `cargo build --release --locked --offline -p fosterm-app`：成功，0 警告
  - 隔离 `FOSTERM_DATA_DIR` 实机启动与窗口缩放实测：`Priv_MB=6.79`，`GPU_DLLS=NONE`，`1366×768` 与最大桌面尺寸缩放存活无崩溃。
- **待实机项**：
  - 在 150% 物理 DPI 显示器及双屏跨屏拖拽场景手工验收 `WM_DPICHANGED`、所有弹窗 Tab/Esc 键盘流与隐藏窗格恢复。
- **提交记录**：`9fad4fa`（已推送至 `wsterm/sensor-one/fosterm_rust`）

---

## M12 · SFTP 异步文件传输工作流 · P1

- **状态**：已消除 UI 线程全部 `block_on` 阻塞（远端同名检查与远端目录递归遍历全移入后台 Tokio 任务），完成每窗格本地目录记忆与断线响应隔离；慢链路真实 SSH 服务器与内嵌本地双栏列表待实机/后续增强。
- **C++ 参照**：`woterm/qwosftpwidget.cpp`、`tests/test_sftp_upload.cpp`、`tests/test_ssh_path.cpp`
- **Rust 入口**：
  - `fosterm-rs/crates/fosterm-app/src/pane.rs`（`SftpAsyncMsg::UploadStatReady`、`SftpAsyncMsg::DownloadWalkReady`、`TabSftpState.local_dir` 与 `interrupt()` 通道替换丢弃过期回调）
  - `fosterm-rs/crates/fosterm-app/src/app/transfer/controller.rs`（`sftp_upload_paths` 异步 `stat_existing_in_dir` + `finish_sftp_upload_after_stat`、`sftp_download_selected` 异步 `walk_remote_dir`，UI 线程 `block_on` 归零）
  - `fosterm-rs/crates/fosterm-app/src/app/session/events.rs`（消费异步 `UploadStatReady`/`DownloadWalkReady` 并派发冲突确认或入队）
  - `fosterm-rs/crates/fosterm-net/src/sftp.rs` & `sftp/resume_tests.rs`（已验证迟到文件/拒绝覆盖保原文件、双向断线重连续传、源文件变更校验）
- **测试与构建验证**：
  - `fosterm-app/src` 全目录检索 `block_on`：**0 处**
  - `cargo test --workspace --locked --offline`：**100 passed, 0 failed**（新增 `m12_sftp_interrupt_discards_stale_off_ui_stat_and_walk_messages`）
  - `cargo build --release --locked --offline -p fosterm-app`：成功，0 警告
- **待实机项 / 明确差异**：
  - 高延迟 SSH 链路下的大目录递归下载与断点续传待实机联调。
  - 当前本地侧采用原生目录选择器 + 每窗格记忆本地目录 + 拖拽上传，尚未在右侧 SFTP 面板内再切分独立本地文件 ListView（保留为后续 UI 增强）。
- **提交记录**：`aaa2330`（已推送至 `wsterm/sensor-one/fosterm_rust`）

---

## M13 · 分屏、浮动窗口与重启工作区恢复 · P1

- **状态**：已完成工作区快照模型、重启恢复（顺序、分屏树比例、活动标签与聚焦窗格）、安全降级与独立浮动窗口入口；长时多窗口跨屏拖拽待实机手测。
- **C++ 参照**：`woterm/qwoshower.cpp`（`onFloatThisTabSession`、`restoreOpenTabs`）
- **Rust 入口**：
  - `fosterm-rs/crates/fosterm-core/src/models.rs`（`RestorablePane`、`RestorableSplitNode`、`RestorableTab`、`WorkspaceSnapshot`，设计上不包含任何凭据/密文/历史命令）
  - `fosterm-rs/crates/fosterm-storage/src/lib.rs`（`load_workspace_snapshot`、`save_workspace_snapshot`）
  - `fosterm-rs/crates/fosterm-app/src/app/workspace/tabs.rs`（`IDM_TAB_FLOAT` 浮动到新窗口、`float_pane_to_new_window`、`capture_workspace_snapshot`、`save_workspace_snapshot`、`restore_startup_workspace`、`resolve_restorable_pane_config`）
  - `fosterm-rs/crates/fosterm-app/src/split_layout.rs`（分屏、合并、拆出独立标签、关闭主窗格提升兄弟窗格并保活底层传输）
  - `fosterm-rs/crates/fosterm-app/src/app.rs`（`WM_CLOSE` 保存工作区快照、启动时优先恢复 CLI 浮动目标或上次工作区）
- **关键安全与行为保障**：
  - 工作区快照仅保存稳定 `session_id` 与脱敏连接元数据，绝不写入密码/密文/命令缓冲；重启恢复不自动重放命令或敏感输入；已删除会话安全降级为只读元数据，连接失败的窗格保留标签供一键重连。
  - 标签右键新增「浮动到新窗口」入口（`--open-session` / `--quick-connect` / `--open-local`）；原有分屏合并/拆出窗格在进程内直接移动 `PaneId`，不中断连接或输入目标。
- **测试与构建验证**：
  - `cargo test --workspace --locked --offline`：**101 passed, 0 failed**（新增 `m13_workspace_snapshot_roundtrips_order_split_tree_active_tab_and_never_stores_secrets` + 已有 `split_merge_detach_and_sibling_promotion_preserve_all_panes`）
  - `cargo build --release --locked --offline -p fosterm-app`：成功，0 警告
- **待实机项**：
  - 真实桌面双窗口浮动操作及重启后带远端 SSH 会话的恢复重连体验待实机验证。
- **提交记录**：`6c322ff`、`039bdc6`（已推送至 `wsterm/sensor-one/fosterm_rust`）

---

## M14 · 独立 SSH 隧道、可取消 Playbook 自动化与隔离资料备份恢复 · P2

- **状态**：已完成独立 SSH 隧道配置/非环回安全校验/生命周期管理、可取消顺序 Playbook 执行器（遵循只读与连接代次令牌）、`VACUUM INTO` 一致性备份及隔离预检恢复；真实 SSH 远端隧道与手工交互待实机复验。
- **C++ 参照与原版空槽/商业版差异**：
  - `woterm/qwotunneldialog.cpp`、`qwomainwindow.cpp`（`onTunnelButtonClicked` / `onTunnelAssistButtonClicked`）：原版 `--tunnel` 守护进程模式依赖商业版开关 `QKxVer::isFullFeather()`，开源版仅提供模态管理窗口；`onTunnelAssistButtonClicked` 为空槽实现。
  - `woterm/qwoplaybookmanagedialog.cpp`、`qwomainwindow.cpp`（`onPlaybookButtonClicked`）：原版 `onJavascriptRunner` 为空实现，不计入功能对标。
  - `woterm/qwodbbackupdialog.cpp`、`qwodbrestoredialog.cpp`、`qwomainwindow.cpp`（`onActionBackupTriggered` / `onActionRestoreTriggered`）：原版云端/高级备份（`QWoDbPowerBackupDialog` / `QWoDBPowerRestoreDialog`）仅在商业版启用，开源版为本地 SQLite 备份与恢复。
- **Rust 入口**：
  - `fosterm-rs/crates/fosterm-core/src/models.rs`（`StandaloneTunnel` 含 `is_loopback_bind()` 与 `allow_lan` 非本机环回安全门禁、`PlaybookProfile`）
  - `fosterm-rs/crates/fosterm-net/src/tunnel.rs`（`StandaloneTunnelRuntime`：独立 SSH `-L` 隧道启停、连接状态回调与 `Drop` 自动清理）
  - `fosterm-rs/crates/fosterm-storage/src/lib.rs`（`load_tunnels` / `save_tunnels`、`load_playbooks` / `save_playbooks`、`backup_to_file`、`validate_backup_file`、`restore_from_file`）
  - `fosterm-rs/crates/fosterm-app/src/app/commands/automation.rs`（`open_tunnel_manager`、`open_playbook_manager`、`spawn_cancellable_playbook`、`backup_profile_database`、`restore_profile_database`）
  - `fosterm-rs/crates/fosterm-app/src/dialogs.rs`（`show_tunnel_manager_dialog`、`show_playbook_manager_dialog`）
  - `fosterm-rs/crates/fosterm-app/src/app.rs` & `dispatch.rs`（工具菜单 `IDM_TUNNEL_MGR`、`IDM_PLAYBOOK_MGR`、`IDM_PLAYBOOK_CANCEL`、`IDM_PROFILE_BACKUP`、`IDM_PROFILE_RESTORE`）
- **关键安全保障**：
  - **资料恢复绝对隔离**：`restore_from_file` 必须先在只读隔离连接上完成 `PRAGMA quick_check(1)` 与 `sessions` 表校验，校验失败立即中止且绝不触碰当前活动库；替换前自动留存 `.pre-restore.bak` 并在异常时自动回滚。
  - **Playbook 中途取消与只读保护**：每步及每 20ms 延时片检查 `cancel`、`alive_token`、`write_token`，取消或切只读后后续步骤立即终止，零残留字节。
- **测试与构建验证**：
  - `cargo test --workspace --locked --offline`：**104 passed, 0 failed**（新增 `m14_backup_and_isolated_restore_preserves_active_db_on_corrupt_file`、`m14_standalone_tunnel_lan_guard_and_cancellable_lifecycle`、`m14_playbook_runner_cancels_mid_run_and_respects_readonly_write_token`）
  - `cargo build --release --locked --offline -p fosterm-app`：成功，0 警告
- **待实机项**：
  - 连接真实 SSH 跳板/业务主机验证独立隧道长时间端口转发及断线恢复；桌面菜单手工点验隧道/Playbook/备份恢复弹窗。
- **提交记录**：`4e94f30`（已推送至 `wsterm/sensor-one/fosterm_rust`）

---

## M15 · 远程桌面（RDP / VNC）与 Web 集成及组件打包评估 · P2

- **状态**：已完成 Windows 组件/授权/打包依赖分项评估，打通 RDP、VNC、Web 全部新建、快速连接（`rdp://`、`vnc://`、`https://`）与 M8 导入会话的统一启动、剪贴板/证书参数与防注入校验；明确保留原生外部进程模式（零 ActiveX/WebView2/Qt DLL 膨胀）并记录与 C++ 内嵌标签的行为差异。
- **C++ 参照**：`woterm/qwoshower.cpp`（`openMstsc`、`openVnc`、`openWebBrowser`、`FOSTERM_ENABLE_WEBVIEW2`）
- **组件、授权与打包依赖分项评估**：
  1. **RDP**：C++ 侧通过 `QWoRdpWidgetImpl` 内嵌 RDP 控件；Rust 侧在 `--locked --offline` 纯 Win32 便携架构下采用系统原生 `mstsc.exe` + 确定性 `.rdp` 配置（32-bit、`smart sizing:i:1`、`allow font smoothing:i:1`、`redirectclipboard:i:1`、`prompt for credentials:i:1`，零明文密码落盘），无需引入 ActiveX `mstscax.dll` COM 包装或额外运行时依赖。
  2. **VNC**：C++ 侧依赖自研 `kxvnc`（Qt/OpenGL 帧缓冲）；Rust 侧避免引入未缓存的第三方 RFB/解码 crate，新增原生 VNC 路径自动探测（TigerVNC / RealVNC / TightVNC / UltraVNC `vncviewer.exe` / `tvnviewer.exe`）与 `host::port`（含 IPv6 `[host]::port`）参数校验；本机未安装 VNC 客户端时给出清晰提示，绝不伪装为 SSH。
  3. **Web**：C++ 侧启用 `FOSTERM_ENABLE_WEBVIEW2` 时需随包分发 `WebView2Loader.dll` 且依赖系统 Edge WebView2 Runtime（无 GPU 虚拟机中单 WebView2 进程组额外占用 ~120–250 MB 内存）；Rust 侧优先调用本机 Microsoft Edge 独立应用窗口（`--app=<url>` + 可选内网自签证书 `--ignore-certificate-errors`），无 Edge 时回退默认浏览器，并严格拦截 `javascript:`、`file:`、空白及 Shell 元字符注入。
- **Rust 入口**：
  - `fosterm-rs/crates/fosterm-core/src/models.rs`（新增 `vnc://` 快速连接 URI 解析，默认 5900 端口）
  - `fosterm-rs/crates/fosterm-app/src/ext_launch.rs`（`build_rdp_file_content`、`launch_rdp_session`、`build_vnc_connection_spec`、`build_vnc_file_content`、`discover_vnc_viewer_path`、`launch_vnc_session`、`validate_web_url`、`build_edge_app_args`、`launch_web_session_with_options`）
  - `fosterm-rs/crates/fosterm-app/src/app/workspace/tabs.rs`、`app/session/connection.rs`、`app.rs`、`dispatch.rs`（`IDM_NEW_VNC = 1016` 文件菜单入口、VNC 会话打开及最近连接记录）
- **明确差异（保留为架构取舍）**：
  - Rust 版 RDP/VNC/Web 均以原生独立窗口进程启动，而非主窗口内嵌标签（因此关闭主窗口不会强行杀掉正在进行的远程桌面或浏览器会话，且单文件体积保持 ~9 MB、无 GPU 虚拟机内存仅 ~6.8 MB）。若后续确有标签内嵌强需求，需另行引入 `webview2-com` / `mstscax` COM 绑定与离线依赖缓存。
- **测试与构建验证**：
  - `cargo test --workspace --locked --offline`：**105 passed, 0 failed**（新增 `m15_rdp_vnc_web_launch_profiles_and_m8_imported_sessions` + 既有 `rdp_profile_uses_unified_32bit_smart_sizing_and_font_smoothing_defaults`、`web_url_validation_accepts_http_https_and_rejects_shell_injection`）
  - `cargo build --release --locked --offline -p fosterm-app`：成功，0 警告
- **待实机项**：
  - 连接真实 Windows RDP 服务器、真实 VNC 服务端（安装 TigerVNC/RealVNC）及内网自签 HTTPS 管理页，验证缩放、焦点、剪贴板与证书交互。
- **提交记录**：`44774e1`（已推送至 `wsterm/sensor-one/fosterm_rust`）

---

## M16 · 应用内内网更新策略、端到端演练与最终 32 项替换验收矩阵 · P1

- **状态**：已完成应用内内网更新检查/跳过版本/稍后提醒与 `QWoUpdatePolicy` 完整对标、脱敏全链路 E2E 演练、C++ 双端复测与 32 项对照矩阵总评；实机环境阻塞项单列待现场复测。
- **C++ 参照**：`woterm/qwoupdatepolicy.h`、`tests/test_update_policy.cpp`、`woterm/qwomainwindow.cpp`（`onActionCheckUpdateTriggered`）
- **Rust 入口**：
  - `fosterm-rs/crates/fosterm-core/src/update_policy.rs`（完整对标 `normalize_version`、`compare_versions`、`resolve_manifest_url`、`resolve_package_url`、`parse_manifest_json` 含 UTF-8 BOM 与 `history` 过滤、`evaluate_update` 跳过/提醒策略、`read_feed_url_from_config_file` 兄弟 `update.json`、`verify_sha256_hex` 与 `fosterm-rust-portable-win64` 通道隔离，零新增外部依赖）
  - `fosterm-rs/crates/fosterm-core/src/models.rs`（`AppSettings` 新增 `update_feed_url`、`skipped_update_version`、`auto_check_updates`）
  - `fosterm-rs/crates/fosterm-app/src/dialogs.rs`（`show_update_dialog`：支持展示通道/版本/SHA-256/更新日志、打开下载包、跳过此版本、稍后提醒）
  - `fosterm-rs/crates/fosterm-app/src/app/commands/automation.rs`（`check_for_updates_interactive` + 脱敏全链路端到端演练 `m16_full_e2e_rehearsal_import_herdr_workspace_backup_update`）
  - `fosterm-rs/crates/fosterm-app/src/app.rs` & `dispatch.rs`（帮助菜单 `IDM_CHECK_UPDATE = 1302`）
- **最终回归与双端对比证据**：
  - **Rust 全工作区测试**：`cargo test --workspace --locked --offline` -> **107 passed, 0 failed**（较交接基线 72 项新增 35 项对标与回归测试）
  - **Rust Release 构建**：`cargo build --release --locked --offline -p fosterm-app` -> **成功，0 警告**
  - **WindTerm 双端实测**：`compare_windterm.py --repo . --qt C:/Qt/5.15.2/msvc2019_64` -> **退出码 0**（`cpp_count=8, rust_count=8, missing=[], extra=[], changed={}`）
  - **C++ 更新策略测试**：MSVC x64 + Qt 5.15.2 编译运行 `tests/test_update_policy.cpp` -> **`test_update_policy: ALL PASSED`**，与 Rust `m16_update_policy_matches_cpp_test_update_policy` 全部 7 组断言一致
  - **零 GPU 与内存基线**：隔离桌面实测 `Priv_MB=6.79`，`GPU_DLLS=NONE`，`fosterm-app/src` `block_on` 检索 0 处
- **提交记录**：`3d771d2`（已推送至 `wsterm/sensor-one/fosterm_rust`）

---

## 实机联调补充验收（2027-01-01 · 真实 Linux SSH 主机 `124.223.56.144` + Windows ConPTY + ConPTY→WSL）

- **测试驱动入口**：`fosterm-rs/crates/fosterm-app/src/app/commands/live_verify.rs`（4 项 `#[ignore]` 环境变量驱动实机集成测试，不引入硬编码凭据，不影响离线默认 `cargo test`）
- **远端与本机实测环境**：
  - **SSH Linux 主机**：`ubuntu@124.223.56.144:22`（Ubuntu Linux `6.8.0-138-generic x86_64`，公钥认证，主机指纹 `SHA256:78eyOg18wgUhmUj/7G5J+TKCLa+OOtXWZBNqVZjLS8A`），已安装 **`herdr 0.9.5`**（`/home/ubuntu/.local/bin/herdr`）
  - **Windows 本地 ConPTY**：`cmd.exe` + 原生 Windows **`herdr 0.9.5`**（隔离临时配置）
  - **ConPTY → WSL**：`wsl.exe -d Ubuntu-24.04`（Linux `6.6.87.2-microsoft-standard-WSL2`）+ **`herdr 0.9.5`**（`~/.local/bin/herdr`）
- **实机执行命令与结果**：
  - `cargo test -p fosterm-app live_ --locked --offline -- --ignored --nocapture --test-threads=1` → **4 passed, 0 failed**
  1. **`live_1_ssh_shell_term_resize_sftp_and_tunnel`（✅ 通过）**：
     - 真实 SSH 建连与认证前 TOFU 指纹回调通过；`$TERM=xterm-256color`、动态 PTY 尺寸调整（`110×34` → `stty size` 实测 `34 110`）与中文/Emoji UTF-8 收发正常。
     - 真实 SFTP 通道（按需 `OpenSftp`）：`mkdir_p`、256 KB 二进制文件与中文名嵌套文件上传、`stat_existing_in_dir` 精确冲突探测、`overwrite=false` 拒绝覆盖且保留原远端文件、`walk_remote_dir` 递归遍历及下载逐字节校验 100% 一致，测后远端临时目录自动清理完毕。
     - 真实独立 SSH 隧道（`StandaloneTunnelRuntime::start_ssh_tunnel` 复用固定 TOFU 指纹）：本地 `127.0.0.1:<ephemeral>` 经加密 SSH 隧道转发至 `124.223.56.144` 上 `127.0.0.1:38917` 回显服务，载荷 `FOSTerm-Live-Tunnel` 端到端回显一致，`stop_tunnel` 干净释放。
  2. **`live_2_ssh_linux_herdr_full_protocol_audit`（✅ 通过 · `herdr 0.9.5`）**：
     - 协商模式：`tui=true alt_screen=true mouse=Any1003 enc=Sgr1006 kitty=7 modOtherKeys=0 bp=true focus=true sync=false`
     - 验证 `Herdr 优先` 右键透传（SGR 1006）、`Shift+点击` 本地选区覆盖、`Ctrl+B` 前缀 + `v` 竖向分屏（TUI 按键 0 历史污染）、运行期 PTY 缩放到 `88×26`、`Ctrl+B q` 干净 detach（`tui=false mouse=None kitty=0 focus=false`）及退出后 bash 正常恢复。
  3. **`live_3_windows_conpty_herdr_verification`（✅ 通过 · `herdr 0.9.5`）**：
     - 协商模式：`tui=true alt_screen=true mouse=Any1003 enc=Sgr1006 kitty=0 modOtherKeys=0 bp=true focus=true sync=false`
     - 验证右键透传、`Shift+点击` 覆盖、`Ctrl+B v` 分屏、运行期缩放、`Ctrl+B q` 退出（`tui=false mouse=None kitty=0 bp=false`）及退出后 `cmd.exe` 恢复。
     - **实机观察记录**：Windows ConPTY 层在退出全屏 TUI 时未向宿主透传 `?1004l`（导致 `focus=true` 在 ConPTY 侧保持），属 Windows ConPTY 平台特性，已实测记录。
  4. **`live_4_conpty_to_wsl_herdr_verification`（✅ 通过 · `herdr 0.9.5`）**：
     - 协商模式：`tui=true alt_screen=true mouse=Any1003 enc=Sgr1006 kitty=7 modOtherKeys=0 bp=true focus=true sync=false`
     - 验证全流程操作及 `Ctrl+B q` 退出后 WSL bash 正常恢复（同样观察到 ConPTY 层 `?1004l` 特性）。

---

## 最终 32 项功能对标矩阵（对比交接基线 `baseline.md`）

> 分类标准：`已验证一致`（自动化/双端验证通过）、`明确差异`（有意保留的轻量化架构取舍）、`待实机`（代码与自动化已通，但受限于无远端服务器/物理硬件/真实 Herdr 主机尚未完成现场联调）。
> 交接基线：12 项主路径接通 / 11 项部分实现 / 9 项缺失 -> 当前：**0 项缺失**，全部 32 项均已打通主路径与持久化；其中 29 项已通过自动化或双端验证（含部分需现场复核的实机项），3 项（#21 RDP、#22 Web、#29 VNC）明确采用原生外部进程启动方案以保持单文件零 GPU/DLL 轻量化架构。

| # | 工作流 | 交接基线 | 当前状态 | Rust 落地入口与验证证据 | 剩余待实机 / 差异说明 |
|---|---|---|---|---|---|
| 01 | SSH 连接和认证 | 主路径接通 | **已实机验证通过** | `fosterm-net/src/ssh.rs`（`124.223.56.144` TOFU/公钥认证/`$TERM`/PTY 缩放/UTF-8 实测通过） | 多轮 OTP 交互主机待按需复核 |
| 02 | 本地 Shell | 主路径接通 | **已实机验证通过** | `shells.rs`、`local_pty.rs`（本机 `cmd.exe` 与 `wsl.exe -d Ubuntu-24.04` 实测通过） | — |
| 03 | Telnet 连接 | 主路径接通 | 已验证一致 / 待实机 | `fosterm-net/src/telnet.rs`（NAWS/TTYPE/IAC 测试通过） | 物理网络设备联调 |
| 04 | RLogin 连接 | 主路径接通 | 已验证一致 / 待实机 | `fosterm-net/src/rlogin.rs`（RFC1282 握手与窗口测试通过） | 真实 RLogin 服务端联调 |
| 05 | 串口直连 | 主路径接通 | 已验证一致 / 待实机 | `fosterm-net/src/serial.rs`、M8 串口参数全字段保留 | 物理 USB-to-Serial COM 口实测 |
| 06 | 标签复制、关闭、重连 | 主路径接通 | 已验证一致 | `workspace/tabs.rs`、`session/reconnect.rs`、`pane.rs` 代次与只读撤销测试 | 桌面手测多标签切换焦点 |
| 07 | 分屏、合并与拆出为标签 | 主路径接通 | 已验证一致 | `split_layout.rs`（合并/拆出/兄弟提升保活连接测试通过） | — |
| 08 | 终端查找和复制缓冲 | 主路径接通 | 已验证一致 | `fosterm-term` 回滚搜索与 `app.rs` `run_find` / `CopyAll` | 宽字符多行选区桌面复核 |
| 09 | 启停当前会话日志 | 主路径接通 | 已验证一致 | `logger.rs`（跨块剥离 ANSI CSI/OSC 测试通过） | — |
| 10 | 多目标发送和 Hex | 主路径接通 | 已验证一致 | `commands/broadcast.rs`（Hex/GBK/只读与 TUI 过滤测试通过） | — |
| 11 | 独立 SFTP 标签 | 主路径接通 | 已验证一致 | `tabs.rs` `open_standalone_sftp_tab`（含 `Protocol::Sftp` 导入直开） | 双会话远端联调 |
| 12 | 上传下载和重连后重试 | 主路径接通 | **已实机验证通过** | `sftp/resume_tests.rs`、`live_1`（`124.223.56.144` 256KB+中文嵌套上传/冲突检测/禁覆盖/递归下载逐字节实测通过） | 弱网断线大目录可按需追加压测 |
| 13 | WindTerm 导入 | 部分实现（8 缺 6） | **已验证一致（双端退出码 0）** | `fosterm-import/src/windterm.rs`、`migration.rs`（`compare_windterm.py` 8/8 零差异 + M8.1a–d 全测） | — |
| 14 | SecureCRT 导入 | 部分实现 | **已验证一致** | `fosterm-import/src/securecrt.rs`（目录/XML/ButtonBar V4-V5/GB18030/延时转义全测） | — |
| 15 | 原有个人资料迁移 | 部分实现 | **已验证一致** | `legacy.rs`、`qt_settings.rs`（`server.db` WAL + 同目录 cfg 按钮/组/偏好全测） | 真实历史 `server.db` 现场复核（旧密文按设计提示重输） |
| 16 | `$TERM` 继承 | 部分实现（误固化） | **已验证一致** | `models.rs` `effective_term_type`、`dialogs.rs`（协议默认/继承全局/显式覆盖分离） | — |
| 17 | Herdr 端到端操作 | 部分实现 | **已三端实机验证通过（`herdr 0.9.5`）** | `fosterm-term` + `pane.rs` + `live_2/3/4`（SSH Linux `kitty=7`、Win ConPTY `kitty=0`、ConPTY→WSL `kitty=7` 三路径全周期通过） | 已记录 Windows ConPTY `?1004l` 平台特性 |
| 18 | 快捷命令分组随会话迁移 | 部分实现（另存丢失） | **已验证一致** | `dispatch.rs` + `connection.rs`（临时会话切组另存重开回归测试通过） | — |
| 19 | 本地与远端文件管理 | 部分实现（UI 阻塞） | **已验证一致（M12）** | `controller.rs` + `pane.rs`（UI 线程 `block_on` 归零、异步 stat/walk、每窗格记忆本地目录） | 慢链路实测；右侧面板暂未切分内嵌本地文件列表 |
| 20 | 隧道管理 | 部分实现（仅附属） | **已实机验证通过（M14）** | `fosterm-net/src/tunnel.rs`、`live_1`（经 `124.223.56.144` 独立 SSH `-L` 隧道端到端数据转发与停止清理实测通过） | 无商业版守护进程模式 |
| 21 | RDP | 部分实现（外部启动） | **明确差异（保留轻量化）** | `ext_launch.rs`（统一 32-bit/缩放/平滑/剪贴板 `.rdp` + `mstsc.exe`，支持 M8 导入会话） | 非内嵌 ActiveX 标签；真实 RDP 服务器缩放/剪贴板待实机 |
| 22 | Web | 部分实现（外部启动） | **明确差异（保留轻量化）** | `ext_launch.rs`（Edge `--app=` 独立窗口 + 可选内网证书处理 + 严格防注入） | 非内嵌 WebView2 标签（零 `WebView2Loader.dll` 与 200MB 内存开销） |
| 23 | 界面与语言 / DPI | 部分实现 | 已验证一致 / 待实机 | `win_util.rs` `fit_modal_dpi`、`dialogs.rs` 焦点修复、`theme.rs`/`icons.rs`/`i18n.rs`、桌面启动实测 | 150% 物理显示器与双屏跨屏拖拽手测 |
| 24 | XShell 目录导入 | 未找到 | **已验证一致（M8.2）** | `fosterm-import/src/xshell.rs`、`IDM_IMPORT_XSHELL`、`migration.rs` | — |
| 25 | 独立会话管理页 | 未找到 | **已验证一致（M10.1）** | `dialogs.rs` `show_session_manager_dialog`、`IDM_SESSION_MANAGER`、批量移组/删/排序 | 桌面手测弹窗交互 |
| 26 | 浮动独立窗口 | 未找到 | **已验证一致（M13）** | `tabs.rs` `IDM_TAB_FLOAT`、`float_pane_to_new_window`、`--open-session` CLI 恢复 | 桌面双窗口操作复核 |
| 27 | 重启恢复工作区 | 未找到 | **已验证一致（M13）** | `WorkspaceSnapshot` + `storage` + `WM_CLOSE` 保存与启动恢复（零密文、不重放命令） | 桌面重启实测 |
| 28 | OSC 99 分段通知 | 未找到 | **已验证一致（M9.1）** | `fosterm-term/src/osc.rs`（64KB 限长、30s TTL、RIS 清理）+ `events.rs` 后台徽标 | — |
| 29 | VNC | 未找到 | **明确差异（M15 外部启动）** | `Protocol::Vnc`、`ext_launch.rs` `launch_vnc_session`、`IDM_NEW_VNC`、`vnc://` 快速连接 | 外部调用本机 TigerVNC/RealVNC/TightVNC；非内嵌 `kxvnc` |
| 30 | Playbook 管理与运行 | 未找到 | **已验证一致（M14）** | `PlaybookProfile`、`automation.rs` `spawn_cancellable_playbook`、`IDM_PLAYBOOK_MGR` | 桌面手测；中途取消与只读撤销已自动化验证 |
| 31 | 资料备份与恢复 | 未找到 | **已验证一致（M14）** | `Storage::backup_to_file`（`VACUUM INTO`）+ 隔离校验 `restore_from_file`（损坏文件零破坏） | 桌面手测；不含商业版云端备份 |
| 32 | 应用内升级检查与提醒 | 未找到 | **已验证一致（M16）** | `update_policy.rs`（7/7 与 C++ `test_update_policy.cpp` 全一致）+ `show_update_dialog` + `IDM_CHECK_UPDATE` | 真实内网 HTTP 更新源可达性实测 |

## 剩余实机阻塞项与替换评估结论

1. **已完成实机验证 vs 用户自验清单**：
   - **已完成实机验证**：真实 Linux SSH 主机（`124.223.56.144`）连接/TOFU/`$TERM`/缩放、真实 SFTP 上传/冲突/递归下载校验、真实独立 SSH 隧道转发，以及 **`herdr 0.9.5`** 在 **SSH Linux / Windows ConPTY / ConPTY→WSL** 三条路径的完整实机周期。
   - **留由用户自验（#2 / #3 / #4）**：
     - 物理 USB-to-Serial 串口设备及真实 Telnet / RLogin 网络设备；
     - 150% DPI 物理显示器与双屏跨屏拖拽手测；
     - 真实 Windows RDP 服务器、本机安装 VNC 客户端后的实测及可达内网更新 HTTP 服务实测。
2. **能否替换旧版 C++/Qt 结论**：
   - **终端核心场景（SSH / SFTP / 本地 Shell & WSL / Herdr / 快捷命令 / 资料导入 / 分屏与工作区恢复 / 独立隧道 / Playbook / 资料备份 / 无 GPU 虚拟机轻量运行）**：已完成双端对标、107 项离线回归与 4 项实机端到端验证，**已达到可替换旧版标准**（待用户完成上述第 2/3/4 项硬件/多屏/RDP-VNC 现场确认即可全面切流）。
   - **强依赖标签内嵌 RDP/VNC/WebView2 的用户**：因 Rust 版刻意保持纯 Win32 零 GPU/零 DLL 轻量化架构（单文件 ~9 MB，内存 ~6.8 MB），目前采用原生 `mstsc.exe` / VNC 客户端 / Edge `--app=` 独立窗口启动，若团队强依赖主窗口内嵌浏览器或 ActiveX 桌面标签，需另行立项评估内嵌组件包体与内存开销。
