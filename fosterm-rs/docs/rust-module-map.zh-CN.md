# Rust 桌面端模块与状态归属

主窗口在 crates/fosterm-app/src/app.rs 中持有 Win32 控件和应用状态。子模块通过 MainApp 的分块实现访问这些状态，控件始终由 UI 线程操作。与 Win32 无关的会话规则、传输协议、持久化、旧库解析继续由对应的独立 crate 负责。

| 目录 | 主要职责 | 修改时需要保持的约束 |
| --- | --- | --- |
| app/workspace | tabs、split、lifecycle | 标签只引用 PaneId，移动窗格不重建连接 |
| app/input | router、permissions、shortcuts | 来源窗格决定输入目标，用户写入携带可撤销授权，终端协议应答单独处理 |
| app/session | connection、reconnect、events、migration | 连接前验证整条跳板路径，重连更换代次和终端解析器，迁移按批提交 |
| app/transfer | controller、queue、conflict | 队列属于窗格，冲突确认属于具体任务，只有确认后才允许替换 |
| app/commands | dispatch、quick_command、broadcast | 延迟输入绑定发送时的目标和授权，切换焦点不会更换接收者 |
| app/layout.rs | 主窗口布局、缩放、绘制 | 每个 Canvas 根据实际尺寸调整 PTY |

## 关键路径

- 输入从 main.rs 的快捷键过滤进入 term_canvas.rs，再由 input/router.rs 以 PaneId 分派。fosterm-net/src/commands.rs 在取出数据时再次检查写入授权。
- 网络线程通过 TransportEvent 通知 session/events.rs。终端渲染和协议处理位于 fosterm-term，单窗格持有的资源位于 pane.rs。
- 文件操作由 transfer/controller.rs 规划，复用 fosterm-core 的 sftp_policy。队列处理完成事件，fosterm-net/src/sftp.rs 独占创建临时文件并提交。
- 修改后在 fosterm-rs 运行 cargo test --workspace 和 cargo build --release -p fosterm-app。实机测试仍需覆盖 Herdr、分屏及中断传输。
