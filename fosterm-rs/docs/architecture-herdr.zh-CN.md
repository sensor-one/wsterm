# FOSTerm Rust 版架构规划与 Herdr 兼容设计

状态：设计定稿并进入分阶段落地。基线为 `sensor-one/fosterm_rust` 分支 8120922 之后的纯 Win32 原生重写工作区。本文档完全独立于历史 C++ 代码库，不引用任何旧项目路径。

## 1. 产品边界

保留 Rust + Win32 原生桌面外壳（零 GPU / OpenGL / Direct3D 依赖）。菜单、会话树、外层标签与分屏、快捷命令栏、SFTP 面板由 FOSTerm 管理。Herdr 在一个终端窗格中运行，自己管理内部的工作区、标签、分屏、弹窗及代理。FOSTerm 只处理外层终端协议，不解析内部面板布局，不在本地模拟 Herdr 的前缀键状态机。

首轮覆盖 SSH 到 Linux 运行 Herdr、Windows 本地 ConPTY 启动原生 Herdr，以及通过本地 shell 进入 WSL 的路径。三条路径分别验收。同一套输入架构也服务 tmux、vim、htop 和普通 shell。Herdr 的图像剪贴板桥接、管理 API、自动创建工作区属于独立功能，首轮只验证终端交互与文本剪贴板。

**三个必须成立的约束**

1. 一次操作只有一个接收方。右键不能同时触发本地菜单、粘贴和远端菜单，滚轮不能同时移动两层历史。
2. 事件在产生时确定目标。切换、拖动、关闭、重连和延迟回调都不能把输入送到另一条连接。
3. 终端能力按窗格协商。鼠标跟踪、备用屏、焦点、括号粘贴、备用滚轮和增强键盘彼此独立。进程名、窗口标题、命令行和 TERM 字符串都不足以判断当前输入模式。

## 2. 当前工作区基线与实施差距

| 方面 | 目标行为基线 | Win32 初版工作区缺口 |
|---|---|---|
| 鼠标 | 支持 1000/1002/1003 跟踪、1006 SGR（及传统编码回退）、1007 备用滚轮、Shift 强制本地操作与手势归属 | `term_canvas.rs` 仅实现本地左键划选、右键直接粘贴、滚轮滚本地历史，缺少远端上报与手势归属 |
| 右键偏好 | 区分普通终端和 TUI 鼠标模式，支持全局默认 + 会话级继承/覆盖及“Herdr 优先”预设 | 需在 `fosterm-core` 增加 `InputSettings` 与 `SessionInputOverrides`，支持平滑反序列化迁移 |
| 键盘与剪贴板 | 覆盖传统 VT/xterm、Kitty 增强键盘、`modifyOtherKeys`、焦点 1004、括号粘贴 2004、OSC 52（允许写、禁读）与 RIS 重置 | `term_canvas.rs` 仅编码基础按键，`WM_CHAR` 逐单元处理 UTF-16；`TermEventProxy` 未接管 OSC 52 / 颜色 / 尺寸事件 |
| 终端内核 | 基于 `alacritty_terminal 0.26` + `vte 0.15`；通过薄 `Handler` 代理修正上游 Kitty 栈与 `CSI =` / `CSI ?` 同步问题、补齐 `modifyOtherKeys` 与 DEC 2026 状态 | 当前直接使用 `Term` 默认配置，`kitty_keyboard` 未启用，`vte` 同步输出超时未由事件循环驱动 `stop_sync()` |
| 会话路由与背压 | 每个窗格拥有独立 `PaneId`、`ConnectionEpoch`、`ViewGeneration`、有界事件队列与合并唤醒 | 当前多标签共用 `CanvasState` 引擎裸指针与待发字节缓冲，`fosterm-net` 使用无界通道且每次读包无条件 `PostMessageW` |
| 辅助功能 | 备用屏或 TUI 接管时禁用命令历史采集、自动补全、提示符猜测与输出高亮 | 已在备用屏跳过输出高亮与部分路径猜测；还需禁止 TUI 输入写入历史，并让延迟快捷命令绑定 `(PaneId, ConnectionEpoch)` |

## 3. 模块划分

沿用现有纯 Rust 7-crate 工作区，无需引入第二套 GUI 框架或重写终端模拟器。

~~~text
                      Win32 主窗口、菜单、标签、分屏、SFTP
                                   │ 焦点与用户动作
                                   ▼
   Win32 消息 → 平台适配器 → 窗格控制器 → 输入路由 → 本地动作或终端编码
                                │      ▲                     │
                     渲染快照    │      │ 模式与协议回包       │
   GDI 画布 ←───────────────────┤      │                     │
                                ▼      │                     ▼
                 FostermAnsiHandler + Term           每条连接的有界有序队列
                                ▲                            │
                                └── SSH / ConPTY / 串口 ─────┘
~~~

| 位置 | 责任 | 不应持有 |
|---|---|---|
| `fosterm-core` | 全局和会话输入配置（`input_settings.rs`）、右键策略、快捷键预设、继承合并规则、快捷命令定义 | HWND、协议解析器、运行中按键状态 |
| `fosterm-term` | 通过薄 `vte::ansi::Handler` 代理驱动 `alacritty_terminal::Term`，提供模式快照、键鼠编码、焦点、括号粘贴、OSC 52/颜色/尺寸回包、DEC 2026 超时接口 | Win32 消息值、系统剪贴板句柄、数据库 |
| `fosterm-app` 平台适配器 | 归一化 Win32 键鼠/滚轮/`WM_SYSKEYDOWN`/UTF-16 代理对/IME/剪贴板/捕获/计时器与合并唤醒 | Herdr 内部命令、终端转义序列拼接 |
| `fosterm-app` 窗格控制器 (`pane.rs`) | 管理 `PaneId`、`ConnectionEpoch`、`ViewGeneration`，串行驱动状态机、校验目标与取消异步任务 | 对活动标签下标的长期引用、裸引擎指针 |
| `fosterm-app` 渲染画布 (`term_canvas.rs`) | 以同一套 ClearType 网格度量绘制双缓冲文本、选区、光标并定位 IME | 网络发送、跨标签状态缓冲、快捷键策略 |
| `fosterm-net` | 有界通道背压（不丢字节、不打满消息队列）、顺序发送 `SendBytes`/`Resize`/`Close` 与断线事件 | GUI 焦点、快捷键规则 |
| `fosterm-storage / import / vault` | 持久化设置与会话偏好、兼容历史配置迁移、DPAPI 加密凭据 | 按键流、剪贴板正文 |

目录结构增量：

~~~text
fosterm-core/src/input_settings.rs       右键策略、Herdr 优先预设、会话继承合并规则
fosterm-term/src/input/mod.rs            平台无关输入事件、模式快照、窗格输入状态机
fosterm-term/src/input/mouse.rs          1000/1002/1003/1006/1007 状态机与编码、三种右键策略
fosterm-term/src/input/keyboard.rs       传统键盘、Kitty 增强键盘、modifyOtherKeys、1004 焦点
fosterm-term/src/input/paste.rs          括号粘贴净化与换行规范化
fosterm-app/src/pane.rs                  PaneId / ConnectionEpoch / ViewGeneration 控制器
fosterm-app/src/term_canvas.rs           纯绘制 + Win32 事件回调，不再持有可变引擎裸指针
~~~

### 窗格身份与生命周期

- **SessionId**：标识持久化的连接配置；多标签可共享同一配置，临时连接可为 `None`。
- **PaneId**：单调递增，标识一次打开的外层终端窗格。标签排序、侧栏互换保留该 ID。Herdr 内部分屏不创建 `PaneId`。
- **ConnectionEpoch**：每次新建或重连递增。所有延迟步骤（快捷命令延时、双击粘贴定时器、异步回包）绑定 `(PaneId, ConnectionEpoch)`，校验失败立即丢弃，绝不回退到“当前活动标签”。
- **ViewGeneration**：每次画布切换绑定窗格时递增。切标签时先对原窗格完成失焦/补发未释放鼠标按键并取消旧手势与定时器，再绑定新窗格。

主窗口收到后台网络通知时，通过 `AtomicBool` 合并的 `WM_APP_NET_WAKE` 唤醒拉取事件；有界通道在高吞吐输出下自动提供背压，既不丢字节也不会触发 Windows 10,000 条消息队列上限。关闭顺序严格为：停止接受输入 → 取消待定定时器与手势 → 解除画布绑定 → 关闭传输 → 释放引擎。

## 4. 输入仲裁

1. 先检查窗口焦点与只读状态；焦点在 SFTP、搜索框、会话树或模态框时由控件自身处理。
2. 已开始的手势与按键沿用按下时的归属；IME 组合期间优先处理候选，提交文本只进入一次。
3. 处理显式保留的本地手势（如 `Shift` 覆盖、保留复制/粘贴快捷键）；终端聚焦时外层菜单助记键（`WM_SYSKEYDOWN`）不得默认抢占 `Alt+<key>`。
4. 依据当前窗格协商的能力快照进行编码；自动回包走原连接，独立于键盘焦点。

### 鼠标矩阵

| 场景 | FOSTerm 处理 | 内部应用收到 |
|---|---|---|
| 未启用鼠标跟踪（主屏） | 本地划选复制、本地回滚历史、普通右键粘贴/菜单 | 不发鼠标序列 |
| 未启用鼠标跟踪（备用屏 + `1007` 备用滚轮开启） | 滚轮按格转方向键（`APP_CURSOR` 开时发 `\x1bOA`/`\x1bOB`，否则 `\x1b[A`/`\x1b[B`）；点击仍本地处理 | 上/下方向键 |
| 仅启用 1006，未启用 1000/1002/1003 | 视作未启用跟踪，全部本地处理 | 不发鼠标序列 |
| 1000 点击模式 | 普通左键按下先进入待定态，移动超过拖动阈值转本地划选，否则释放时补发点击对（注：若应用需按下即响应，应使用 1002/1003） | 一对点击或无事件 |
| 1002 拖动模式 | 立即发按下，捕获指针；拖动跨入新单元格时逐格上报带按钮移动（`+32`），释放发松开 | 按下、逐格移动、释放 |
| 1003 全移动模式 | 同 1002，并允许无按键悬停移动（`+35`），同一单元格重复移动去重合并 | 对应按键与悬停事件 |
| 已跟踪时转动滚轮 | 屏幕坐标转客户区网格坐标，按窗格累积 120 单位滚轮余量，禁止本地重复滚动 | 每格上滚 64 或下滚 65 |
| `Shift` + 左拖 / 右键 / 滚轮 | 强制本地划选复制 / 本地菜单 / 本地滚动 | 无 |

以 1006 SGR 为主，保留传统 X10/UTF-8 编码回退；坐标 1-based。按下后提前松开 `Shift`/`Alt` 不改变已开始的动作。捕获丢失、切标签或失焦时，若原目标仍有效且仍处于鼠标跟踪模式，补齐释放事件再清理本地状态；同时抑制系统 `WM_CONTEXTMENU`，杜绝右键释放后再次弹出本地菜单。

### 三种 TUI 右键策略

| 配置值 | 右键 | 中键 | 备注 |
|---|---|---|---|
| `paste_middle_menu` | 立即粘贴 | 模拟应用右键（button=2） | 全局默认；`Alt + 右键` 同样模拟应用右键并剥离 Alt 位（+8） |
| `app_passthrough` | 透传给应用（button=2） | 立即粘贴 | “Herdr 优先”预设默认项，直接呼出内部右键菜单 |
| `single_paste_double_app` | 单击延迟 ~220 ms 粘贴；双击取消粘贴并发送一次应用右键 | 透传应用中键（button=1） | 定时器绑定 `(PaneId, ConnectionEpoch, timer_seq)` |

每个会话可选“继承全局”或覆盖上述策略；提供“Herdr 优先”预设（`app_passthrough` + `Ctrl+V` 交应用 + `Ctrl+Shift+C/V` 与 `Ctrl/Shift+Insert` 本地复制粘贴）。

### 键盘、输入法、增强协议与焦点

- **Herdr 前缀与传统按键**：默认前缀 `Ctrl+B`（`0x02`）按协议直接透传，不在本地做二次按键状态机。`Ctrl+C` 默认 `0x03`，`Ctrl+J`（`0x0A`）与 `Enter`（`0x0D`）严格区分。覆盖 `Alt` 组合、`Ctrl+[`、`Shift+Tab`、方向键、编辑键及 F1–F12。
- **Win32 输入管线**：正确区分 `WM_KEYDOWN`/`WM_KEYUP`/`WM_SYSKEYDOWN`/`WM_SYSKEYUP`/`WM_CHAR`，完整组装 UTF-16 代理对（支持 Emoji / 扩展汉字），并拦截 `Alt+<key>` 防止触发菜单栏蜂鸣或抢焦点。
- **Kitty 键盘协议与 `modifyOtherKeys`（基于薄 `Handler` 代理）**：
  - 针对 `alacritty_terminal 0.26` 上游 `Term::set_keyboard_mode`（`CSI =`）不更新 `keyboard_mode_stack` 栈顶及满栈误删 `title_stack` 的缺陷，由 `fosterm-term` 中的 `FostermAnsiHandler` 独立维护主屏/备用屏双 Kitty 栈与 `modifyOtherKeys` 状态，保证 `push (> )`、`set (=)`、`query (?)`、`pop (<)`、备用屏切换与 `RIS (ESC c)` 100% 一致；
  - `Kitty` 启用时优先按 Kitty CSI-u 编码（支持按下/重复/释放与本地已消费快捷键配对防孤立释放）；Kitty 为 0 且 `modifyOtherKeys > 0` 时按 `ESC[27;<mod>;<code>~` 编码，二者严格互斥，绝不双发。
- **焦点上报（1004）**：仅在 `FOCUS_IN_OUT` 开启时发送去重后的 `ESC[I` / `ESC[O]`；复用同一 HWND 切标签时，逻辑上先对旧窗格失焦、再对新窗格获焦。

## 5. 输出、同步帧、剪贴板与运行时

- **同步输出（DEC 2026）**：`vte 0.15` 收到 `\x1b[?2026h` 后会缓存后续字节并记录 150ms 截止时间，但不会自行在超时后解除阻塞。`fosterm-term` 暴露 `sync_deadline()` 与 `flush_sync_if_expired(now)`，由 `fosterm-app` 的 Win32 `SetTimer`（以及测试中的可控时钟）在超时后强制调用 `parser.stop_sync()` 提交画面，彻底杜绝缺失 `\x1b[?2026l` 导致的假死。同时通过薄 `Handler` 代理准确响应 DECRQM `?2026$p`。
- **OSC 52 与动态查询**：接管 `alacritty_terminal` 的 `ClipboardStore`（允许写入系统剪贴板，带大小上限与会话开关）、显式拒绝 `ClipboardLoad`（禁止远端读取本地剪贴板）、响应 `ColorRequest`（OSC 4/10/11/12）与 `TextAreaSizeRequest`。
- **跨包流式 OSC 7**：使用有界状态机逐字节解析 `\x1b]7;...\x07` / `\x1b\\`，修复原先在分包边界截断 4 字节头导致丢路径的问题。
- **TUI 辅助功能隔离**：当 `alt_screen` 或鼠标跟踪开启时，停止命令历史采集与提示符猜测，关闭语义输出高亮；快捷命令异步延时每步校验 `(PaneId, ConnectionEpoch)`。

## 6. 实施阶段与自动化验收矩阵

| 阶段 | 交付内容 | 退出条件 |
|---|---|---|
| P0 基线与归属 | `PaneId`/`ConnectionEpoch`/`ViewGeneration`、去裸指针、有界背压通道与合并唤醒 | 切换/关闭/重连/重排标签后，待发输入与延迟任务绝不串连接 |
| P1 鼠标与右键策略 | 1000/1002/1003/1006/1007 完整状态机、三种右键模式、Shift 覆盖、失焦补释放、设置面板 | 单测覆盖全部组合，无幽灵粘贴、无卡键、无系统右键菜单重叠 |
| P2 键盘、剪贴板与隔离 | `FostermAnsiHandler` 修复 Kitty 栈与 `modifyOtherKeys`、UTF-16 代理对、1004 焦点、2004 括号粘贴、OSC 52 写允许/读拒绝、TUI 历史隔离 | 全套协议单测字节级通过，与现代 TUI / Herdr 协议规范 100% 对齐 |
| P3 同步输出与稳定性 | DEC 2026 超时 `stop_sync` 定时器驱动、跨包 OSC 7、DPI/布局重算与零警告 Release 冒烟 | 丢失 `?2026l` 仍按超时恢复显示；Release 单文件保持零 GPU DLL、极低内存 |

### 自动化验证清单（ESC = `0x1B`）

1. `1000 + 1006`，默认 `paste_middle_menu`，第 10 列第 5 行中键 → 仅发 `ESC[<2;10;5M` 和 `ESC[<2;10;5m`，无粘贴；`Alt + 右键` 先松 `Alt` 结果一致。
2. `1002 + 1006`，左键在 `(10,5)` 按下、单次移动至 `(13,5)`、释放 → `ESC[<0;10;5M`、`ESC[<32;13;5M`、`ESC[<0;13;5m`；若连续经过 `(11,5)`、`(12,5)`、`(13,5)` 则逐格上报；`Shift` 拖动只本地选择。
3. 仅 `1006`、仅备用屏、1000、1003、关闭跟踪、备用屏+`1007` 滚轮分别单测；不得把编码开关或备用屏当作鼠标跟踪依据。
4. `single_paste_double_app`：单击 220ms 后仅粘贴一次；双击取消粘贴并仅发一对右键；切标签/重连后旧定时器完全失效。
5. `1004` 焦点去重、Kitty `push`/`set`/`query`/`pop`/备用屏切换/`RIS` 一致性、`flags=1` 下 `Ctrl+C` → `ESC[99;5u`、`flags=3` 下按下+释放配对、`pop` 后恢复 `0x03`、`modifyOtherKeys` 与 Kitty 互斥。
6. `2004` 括号粘贴净化嵌入式 `ESC[201~`、OSC 52 写成功且 `?` 读请求被阻断、DEC 2026 正常结束与丢失结束符超时解除、逐字节流式 UTF-8 与 OSC 7 分包一致。
7. 双窗格共享同一 `SessionId`：A 在 TUI/Herdr、B 在普通 shell，状态、焦点、鼠标与历史完全隔离。
