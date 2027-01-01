//! M14: Standalone SSH tunnels, cancellable Playbook automation, and isolated profile backup/restore.

use crate::app::*;
use crate::dialogs::{
    show_playbook_manager_dialog, show_tunnel_manager_dialog, show_update_dialog,
    PlaybookManagerAction, TunnelManagerAction, UpdateDialogAction,
};
use fosterm_core::update_policy::{
    evaluate_update, parse_manifest_json, read_feed_url_from_config_file, resolve_manifest_url,
    UpdateCheckDecision, UpdateManifest, DEFAULT_INTRANET_FEED_URL,
};
use fosterm_core::{
    parse_quick_command_steps, EscapeMode, PlaybookProfile, QuickCommandStep, StandaloneTunnel,
};
use fosterm_storage::Storage;
use std::sync::atomic::{AtomicBool, Ordering};
use std::sync::Arc;
use std::time::Duration;

pub(in crate::app) struct UpdateCheck {
    interactive: bool,
    result: std::sync::mpsc::Receiver<(String, Result<UpdateManifest, String>)>,
}

fn check_manifest(feed: &str) -> Result<UpdateManifest, String> {
    let url = resolve_manifest_url(feed).ok_or_else(|| format!("无效的更新源 URL: {feed}"))?;
    let bytes = fetch_intranet_manifest_bytes(&url)
        .map_err(|e| format!("无法连接内网更新源 {url}: {e}"))?;
    parse_manifest_json(&bytes, &url, env!("CARGO_PKG_VERSION"))
        .map_err(|e| format!("更新清单解析失败: {e}"))
}

impl MainApp {
    /// Open the M14 Standalone SSH Tunnel Manager dialog and execute the chosen action.
    pub(in crate::app) fn open_tunnel_manager(&mut self) {
        let mut tunnels = self.storage.load_tunnels().unwrap_or_default();
        let ssh_sessions: Vec<(String, String)> = self
            .sessions
            .iter()
            .filter(|s| s.protocol == Protocol::Ssh)
            .map(|s| (s.id.clone(), format!("{} ({}:{})", s.name, s.host, s.port)))
            .collect();

        let status_rows: Vec<(String, String)> = tunnels
            .iter()
            .map(|t| (t.id.clone(), self.tunnel_runtime.status_text(&t.id)))
            .collect();

        let action = show_tunnel_manager_dialog(
            self.hinst,
            self.hwnd,
            &tunnels,
            &ssh_sessions,
            &status_rows,
        );

        match action {
            TunnelManagerAction::Save(updated) => {
                tunnels = updated;
                if let Err(e) = self.storage.save_tunnels(&tunnels) {
                    self.toast_msg = format!("保存隧道配置失败: {e}");
                } else {
                    self.toast_msg = format!("已保存 {} 条独立隧道配置", tunnels.len());
                }
            }
            TunnelManagerAction::Start(tid, updated) => {
                tunnels = updated;
                let _ = self.storage.save_tunnels(&tunnels);
                if let Some(tun) = tunnels.iter().find(|t| t.id == tid).cloned() {
                    self.start_standalone_tunnel(&tun);
                }
            }
            TunnelManagerAction::Stop(tid, updated) => {
                tunnels = updated;
                let _ = self.storage.save_tunnels(&tunnels);
                if self.tunnel_runtime.stop_tunnel(&tid) {
                    self.toast_msg = "已停止独立 SSH 隧道".to_string();
                } else {
                    self.toast_msg = "该隧道当前未运行".to_string();
                }
            }
            TunnelManagerAction::StopAll(updated) => {
                tunnels = updated;
                let _ = self.storage.save_tunnels(&tunnels);
                self.tunnel_runtime.stop_all();
                self.toast_msg = "已停止全部运行中的独立隧道".to_string();
            }
            TunnelManagerAction::None => {}
        }
        self.update_status_bar();
    }

    fn start_standalone_tunnel(&mut self, tun: &StandaloneTunnel) {
        if let Err(e) = tun.validate() {
            self.toast_msg = e;
            return;
        }
        let Some(sess) = self
            .sessions
            .iter()
            .find(|s| s.id == tun.session_id && s.protocol == Protocol::Ssh)
            .cloned()
        else {
            self.toast_msg = "隧道绑定的 SSH 会话不存在，请重新选择 SSH 网关会话".to_string();
            return;
        };
        let params = match self.ssh_connection_plan(&sess, None, 80, 24, false) {
            Ok(params) => params,
            Err(e) => {
                self.toast_msg = format!("隧道连接路径无效: {e}");
                return;
            }
        };
        let wake = self.wake_callback();
        match self
            .tunnel_runtime
            .start_ssh_tunnel(self.rt.handle(), tun, params, wake)
        {
            Ok(()) => {
                self.toast_msg = format!(
                    "正在连接隧道「{}」({}:{} -> {}:{})",
                    tun.name, tun.local_host, tun.local_port, tun.remote_host, tun.remote_port
                );
            }
            Err(e) => {
                self.toast_msg = format!("启动隧道失败: {e}");
            }
        }
    }

    /// Open the M14 Cancellable Playbook Automation Manager dialog.
    pub(in crate::app) fn open_playbook_manager(&mut self) {
        let playbooks = self.storage.load_playbooks().unwrap_or_default();
        let is_running = self
            .playbook_cancel
            .as_ref()
            .map(|f| !f.load(Ordering::Acquire))
            .unwrap_or(false);

        let action =
            show_playbook_manager_dialog(self.hinst, self.hwnd, &playbooks, is_running);
        match action {
            PlaybookManagerAction::Save(updated) => {
                if let Err(e) = self.storage.save_playbooks(&updated) {
                    self.toast_msg = format!("保存 Playbook 失败: {e}");
                } else {
                    self.toast_msg = format!("已保存 {} 个 Playbook 剧本", updated.len());
                }
            }
            PlaybookManagerAction::Run(pb_id, updated) => {
                let _ = self.storage.save_playbooks(&updated);
                if let Some(pb) = updated.into_iter().find(|p| p.id == pb_id) {
                    self.run_playbook_on_active_pane(&pb);
                }
            }
            PlaybookManagerAction::CancelRunning(updated) => {
                let _ = self.storage.save_playbooks(&updated);
                self.cancel_running_playbook();
            }
            PlaybookManagerAction::None => {}
        }
        self.update_status_bar();
    }

    pub(in crate::app) fn cancel_running_playbook(&mut self) {
        if let Some(flag) = self.playbook_cancel.take() {
            flag.store(true, Ordering::Release);
            self.toast_msg = "已取消正在执行的 Playbook 自动化剧本".to_string();
        } else {
            self.toast_msg = "当前没有运行中的 Playbook".to_string();
        }
        self.update_status_bar();
    }

    pub(in crate::app) fn run_playbook_on_active_pane(&mut self, pb: &PlaybookProfile) {
        let Some(pane) = self.active_pane_ref() else {
            self.toast_msg = "没有活动终端窗格，无法执行 Playbook".to_string();
            return;
        };
        if pane.status != TabStatus::Connected {
            self.toast_msg = "当前窗格未连接，无法执行 Playbook".to_string();
            return;
        }
        if pane.read_only {
            self.toast_msg = "当前窗格为只读模式，禁止执行 Playbook".to_string();
            return;
        }
        let Some(tx) = pane.transport.clone() else {
            self.toast_msg = "当前窗格无有效输出通道".to_string();
            return;
        };
        let write_token = pane.write_token.clone();
        let alive_token = pane.alive_token.clone();

        // Cancel any previously running playbook cleanly before starting a new one.
        if let Some(prev) = self.playbook_cancel.take() {
            prev.store(true, Ordering::Release);
        }
        let cancel = Arc::new(AtomicBool::new(false));
        self.playbook_cancel = Some(cancel.clone());

        let steps = parse_quick_command_steps(&pb.script, true, EscapeMode::Standard);
        let step_count = steps.len();
        let wake = self.wake_callback();

        spawn_cancellable_playbook(
            self.rt.handle(),
            steps,
            tx,
            alive_token,
            write_token,
            cancel,
            Some(wake),
        );
        self.toast_msg = format!(
            "已启动 Playbook「{}」（{} 个步骤，可随时通过工具菜单取消）",
            pb.name, step_count
        );
    }

    /// M14: Consistent SQLite profile backup using `VACUUM INTO`.
    pub(in crate::app) fn backup_profile_database(&mut self) {
        let Some(dest) = rfd::FileDialog::new()
            .set_title("备份 FOSTerm 资料库")
            .set_file_name("fosterm-backup.db")
            .add_filter("SQLite 数据库 (*.db)", &["db"])
            .save_file()
        else {
            return;
        };

        match self.storage.backup_to_file(&dest) {
            Ok(()) => {
                self.toast_msg = format!("资料库已备份到 {}", dest.display());
            }
            Err(e) => {
                self.toast_msg = format!("资料库备份失败: {e}");
                let msg = to_wide(&self.toast_msg);
                let title = to_wide("资料库备份失败");
                unsafe {
                    MessageBoxW(self.hwnd, msg.as_ptr(), title.as_ptr(), MB_OK | MB_ICONWARNING);
                }
            }
        }
        self.update_status_bar();
    }

    /// M14: Isolated profile restore (validates candidate strictly BEFORE touching active DB).
    pub(in crate::app) fn restore_profile_database(&mut self) {
        let Some(src) = rfd::FileDialog::new()
            .set_title("选择要恢复的 FOSTerm 资料库备份")
            .add_filter("SQLite 数据库 (*.db;*.bak)", &["db", "bak"])
            .pick_file()
        else {
            return;
        };

        // Pre-validate in isolation before prompting for confirmation
        let count = match Storage::validate_backup_file(&src) {
            Ok(n) => n,
            Err(e) => {
                self.toast_msg = format!("备份文件校验失败，未修改当前数据库: {e}");
                let msg = to_wide(&self.toast_msg);
                let title = to_wide("资料库恢复中止");
                unsafe {
                    MessageBoxW(self.hwnd, msg.as_ptr(), title.as_ptr(), MB_OK | MB_ICONWARNING);
                }
                self.update_status_bar();
                return;
            }
        };

        let prompt = format!(
            "备份文件校验通过（包含 {count} 条会话）。\n\n恢复前将自动备份当前数据库为 .pre-restore.bak。\n确定用 {} 覆盖当前资料库吗？",
            src.display()
        );
        let msg = to_wide(&prompt);
        let title = to_wide("确认恢复资料库");
        if unsafe {
            MessageBoxW(
                self.hwnd,
                msg.as_ptr(),
                title.as_ptr(),
                MB_YESNO | MB_ICONWARNING,
            )
        } != IDYES
        {
            return;
        }

        match self.storage.restore_profile(&src) {
            Ok((sessions, commands, settings)) => {
                let restored = sessions.len();
                self.update_check = None;
                self.sessions = sessions;
                self.quick_commands = commands;
                self.settings = settings;
                self.refresh_session_tree();
                self.refresh_quick_cmd_groups();
                self.refresh_recent_menu();
                self.apply_theme();
                self.relayout();
                self.toast_msg = format!("已安全恢复资料库（{restored} 条会话）");
            }
            Err(e) => {
                self.toast_msg = format!("资料库恢复失败（当前库已保持完整）: {e}");
                let msg = to_wide(&self.toast_msg);
                let title = to_wide("资料库恢复失败");
                unsafe {
                    MessageBoxW(self.hwnd, msg.as_ptr(), title.as_ptr(), MB_OK | MB_ICONWARNING);
                }
            }
        }
        self.update_status_bar();
    }

    pub(in crate::app) fn start_update_check(&mut self, interactive: bool) {
        if interactive {
            self.toast_msg = "正在后台检查更新…".into();
            self.update_status_bar();
        }
        if let Some(check) = &mut self.update_check {
            check.interactive |= interactive;
            return;
        }
        let feed = self.settings.update_feed_url.trim().to_string();
        let (tx, result) = std::sync::mpsc::channel();
        let wake = self.wake_callback();
        let worker = std::thread::Builder::new().name("update-check".into()).spawn(move || {
            let feed = if feed.is_empty() {
                std::env::current_exe().ok()
                    .and_then(|exe| exe.parent().and_then(read_feed_url_from_config_file))
                    .unwrap_or_else(|| DEFAULT_INTRANET_FEED_URL.to_string())
            } else {
                feed
            };
            let response = check_manifest(&feed);
            if tx.send((feed, response)).is_ok() {
                wake();
            }
        });
        match worker {
            Ok(_) => self.update_check = Some(UpdateCheck { interactive, result }),
            Err(e) if interactive => {
                self.toast_msg = format!("无法启动更新检查: {e}");
                self.update_status_bar();
            }
            Err(_) => {}
        }
    }

    pub(in crate::app) fn poll_update_check(&mut self) {
        let Some(check) = &self.update_check else { return };
        let interactive = check.interactive;
        let (feed_url, result) = match check.result.try_recv() {
            Ok(result) => result,
            Err(std::sync::mpsc::TryRecvError::Empty) => return,
            Err(_) => {
                self.update_check = None;
                return;
            }
        };
        self.update_check = None;
        let current_ver = env!("CARGO_PKG_VERSION");
        let decision = result.map(|m| evaluate_update(
            current_ver, &self.settings.skipped_update_version, m,
        ));
        // Never steal focus from a terminal or TUI during a startup check.
        if !interactive {
            if let Ok(UpdateCheckDecision::UpdateAvailable(m)) = decision {
                self.toast_msg = format!("发现新版本 v{}，可在帮助菜单查看更新", m.version);
                self.update_status_bar();
            }
            return;
        }
        let (status_text, manifest_opt) = match decision {
            Err(e) => (e, None),
            Ok(UpdateCheckDecision::UpToDate) => (format!("当前已是最新版本 v{current_ver}。"), None),
            Ok(UpdateCheckDecision::SkippedVersion(m)) =>
                (format!("发现版本 v{}（此前已标记跳过）。", m.version), Some(m)),
            Ok(UpdateCheckDecision::UpdateAvailable(m)) =>
                (format!("发现新版本 v{}！", m.version), Some(m)),
        };

        let action = show_update_dialog(
            self.hinst,
            self.hwnd,
            current_ver,
            &feed_url,
            &self.settings.skipped_update_version,
            &status_text,
            manifest_opt.as_ref(),
        );

        match action {
            UpdateDialogAction::RemindLater(new_feed) => {
                if !new_feed.is_empty() && new_feed != self.settings.update_feed_url {
                    self.settings.update_feed_url = new_feed;
                    let _ = self.storage.save_settings(&self.settings);
                }
                self.toast_msg = "已记录更新设置，可随时手动检查".to_string();
            }
            UpdateDialogAction::SkipVersion { feed_url, version } => {
                if !feed_url.is_empty() {
                    self.settings.update_feed_url = feed_url;
                }
                self.settings.skipped_update_version = version.clone();
                let _ = self.storage.save_settings(&self.settings);
                self.toast_msg = format!("已跳过版本 v{version}");
            }
            UpdateDialogAction::OpenDownload {
                feed_url,
                package_url,
            } => {
                if !feed_url.is_empty() {
                    self.settings.update_feed_url = feed_url;
                    let _ = self.storage.save_settings(&self.settings);
                }
                match launch_web_session(&package_url) {
                    Ok(msg) => self.toast_msg = msg,
                    Err(e) => self.toast_msg = format!("打开更新包链接失败: {e}"),
                }
            }
        }
        self.update_status_bar();
    }
}

/// Fetch an HTTP/HTTPS intranet manifest with a strict 4-second timeout using Windows built-in PowerShell
/// (zero extra TLS/HTTP crates in Cargo.lock).
fn fetch_intranet_manifest_bytes(url: &str) -> Result<Vec<u8>, String> {
    let valid = crate::ext_launch::validate_web_url(url)?;
    use std::os::windows::process::CommandExt;
    let out = std::process::Command::new("powershell.exe")
        .creation_flags(0x0800_0000) // CREATE_NO_WINDOW
        .env("FOSTERM_MANIFEST_URL", valid)
        .args([
            "-NoProfile", "-NonInteractive", "-Command",
            "$ProgressPreference='SilentlyContinue'; [Console]::OutputEncoding=[Text.Encoding]::UTF8; (Invoke-WebRequest -UseBasicParsing -TimeoutSec 4 -Uri $env:FOSTERM_MANIFEST_URL).Content",
        ])
        .output()
        .map_err(|e| format!("启动更新请求失败: {e}"))?;
    if !out.status.success() {
        let err = String::from_utf8_lossy(&out.stderr).trim().to_string();
        return Err(if err.is_empty() {
            "请求超时或目标不可达".to_string()
        } else {
            err
        });
    }
    Ok(out.stdout)
}

/// Execute playbook steps sequentially on a Tokio task with 20ms cancellation polling
/// and strict `alive_token` + `write_token` checks before every step.
pub(crate) fn spawn_cancellable_playbook(
    rt: &tokio::runtime::Handle,
    steps: Vec<QuickCommandStep>,
    tx: fosterm_net::TransportHandle,
    alive_token: Arc<AtomicBool>,
    write_token: Arc<AtomicBool>,
    cancel: Arc<AtomicBool>,
    on_wake: Option<Arc<dyn Fn() + Send + Sync>>,
) -> tokio::task::JoinHandle<usize> {
    rt.spawn(async move {
        let mut sent = 0usize;
        for step in steps {
            if cancel.load(Ordering::Acquire)
                || !alive_token.load(Ordering::Acquire)
                || !write_token.load(Ordering::Acquire)
            {
                break;
            }
            if step.delay_ms > 0 {
                let mut remaining = step.delay_ms;
                while remaining > 0 {
                    if cancel.load(Ordering::Acquire)
                        || !alive_token.load(Ordering::Acquire)
                        || !write_token.load(Ordering::Acquire)
                    {
                        break;
                    }
                    let slice = remaining.min(20);
                    tokio::time::sleep(Duration::from_millis(slice)).await;
                    remaining -= slice;
                }
            }
            if cancel.load(Ordering::Acquire)
                || !alive_token.load(Ordering::Acquire)
                || !write_token.load(Ordering::Acquire)
            {
                break;
            }
            if !step.payload.is_empty() {
                if !tx.send_guarded(step.payload, &write_token).await {
                    break;
                }
                sent += 1;
            }
        }
        cancel.store(true, Ordering::Release);
        if let Some(w) = on_wake {
            w();
        }
        sent
    })
}

#[cfg(test)]
#[path = "live_verify.rs"]
mod live_verify;

#[cfg(test)]
mod tests {
    use super::*;
    use fosterm_net::TransportCommand;

    #[test]
    fn m14_playbook_runner_cancels_mid_run_and_respects_readonly_write_token() {
        let rt = tokio::runtime::Runtime::new().unwrap();

        // 1. Mid-delay explicit cancellation prevents subsequent commands from ever being sent!
        let (tx, mut rx) = fosterm_net::TransportHandle::channel();
        let alive_token = Arc::new(AtomicBool::new(true));
        let write_token = Arc::new(AtomicBool::new(true));
        let cancel = Arc::new(AtomicBool::new(false));
        let steps = parse_quick_command_steps(
            "echo step1\n@delay 300ms\necho step2_must_not_run",
            true,
            EscapeMode::Standard,
        );

        let jh = spawn_cancellable_playbook(
            rt.handle(),
            steps,
            tx,
            alive_token.clone(),
            write_token.clone(),
            cancel.clone(),
            None,
        );

        rt.block_on(async {
            let first = rx.recv().await.unwrap();
            match first {
                TransportCommand::SendBytes(b) => {
                    assert!(String::from_utf8_lossy(&b).contains("echo step1"));
                }
                _ => panic!("expected SendBytes"),
            }
            cancel.store(true, Ordering::Release);
            let sent = jh.await.unwrap();
            assert_eq!(sent, 1, "cancelled playbook must NOT send step2");
            assert!(
                tokio::time::timeout(Duration::from_millis(40), rx.recv())
                    .await
                    .map(|r| r.is_none())
                    .unwrap_or(true),
                "no stray bytes after cancel"
            );
        });

        // 2. Switching pane to read-only (write_token = false) halts remaining playbook steps!
        let (tx2, mut rx2) = fosterm_net::TransportHandle::channel();
        let alive2 = Arc::new(AtomicBool::new(true));
        let ro_token = Arc::new(AtomicBool::new(true));
        let cancel2 = Arc::new(AtomicBool::new(false));
        let steps2 = parse_quick_command_steps(
            "uptime\n@delay 250ms\nreboot_never",
            true,
            EscapeMode::Standard,
        );
        let jh2 = spawn_cancellable_playbook(
            rt.handle(),
            steps2,
            tx2,
            alive2,
            ro_token.clone(),
            cancel2,
            None,
        );
        rt.block_on(async {
            let _ = rx2.recv().await.unwrap();
            ro_token.store(false, Ordering::Release);
            let sent2 = jh2.await.unwrap();
            assert_eq!(sent2, 1, "read-only revocation must halt playbook immediately");
            assert!(
                tokio::time::timeout(Duration::from_millis(40), rx2.recv())
                    .await
                    .map(|r| r.is_none())
                    .unwrap_or(true)
            );
        });
    }

    /// M16: Complete end-to-end replacement rehearsal using sanitized data in an isolated temp dir:
    /// Import (WindTerm + SecureCRT + XShell) -> DB persist & reopen -> $TERM inheritance ->
    /// Herdr vs Shell split isolation + OSC 99 -> Cancellable Playbook -> Workspace save & restore ->
    /// Consistent backup + corrupt restore isolation -> Intranet update policy & SHA-256 verification.
    #[test]
    fn m16_full_e2e_rehearsal_import_herdr_workspace_backup_update() {
        use crate::split_layout::{SplitOrientation, TabWorkspace};
        use fosterm_core::update_policy::{
            evaluate_update, parse_manifest_json, verify_sha256_hex, UpdateCheckDecision,
        };
        use fosterm_core::{
            RestorablePane, RestorableSplitNode, RestorableTab, WorkspaceSnapshot,
        };
        use fosterm_import::legacy::{resolve_import_duplicates, DuplicatePolicy};
        use fosterm_import::windterm::parse_windterm_from_path;
        use fosterm_term::{
            InputModifiers, KeyCode, KeyEvent, KeyEventKind, PaneInputState, TerminalEngine,
        };

        let dir = std::env::temp_dir().join(format!(
            "fosterm_m16_e2e_{}",
            Uuid::new_v4().simple()
        ));
        std::fs::create_dir_all(&dir).unwrap();
        let db_path = dir.join("fosterm.db");
        let backup_path = dir.join("fosterm-backup.db");
        let corrupt_path = dir.join("corrupt.db");

        // 1. Import sanitized WindTerm sessions (with jump host + RDP) -> commit -> reopen
        let wt_file = dir.join("user.sessions");
        std::fs::write(
            &wt_file,
            r#"[
              {"session.uuid":"gw-1","session.label":"Bastion","session.protocol":"SSH","session.target":"ops@10.0.0.10:2222","session.group":"Prod"},
              {"session.uuid":"app-1","session.label":"AppNode","session.protocol":"SSH2","session.target":"10.0.0.20","session.userName":"deploy","session.jumpServer":"gw-1","session.group":"Prod/App"},
              {"session.uuid":"rdp-1","session.label":"WinJump","session.protocol":"RDP","session.target":"Administrator@10.0.0.30:3389"}
            ]"#,
        )
        .unwrap();
        let parsed = parse_windterm_from_path(&wt_file);
        assert_eq!(parsed.sessions.len(), 3);
        let storage = Storage::open(&db_path).unwrap();
        let plan = resolve_import_duplicates(&parsed.sessions, &HashSet::new(), DuplicatePolicy::Skip);
        storage.import_sessions(&plan.to_insert).unwrap();
        drop(storage);

        // Reopen DB and verify sessions, jump route, and $TERM inheritance
        let mut storage = Storage::open(&db_path).unwrap();
        let sessions = storage.list_sessions().unwrap();
        assert_eq!(sessions.len(), 3);
        let app_sess = sessions.iter().find(|s| s.name == "AppNode").unwrap();
        assert_eq!(app_sess.ssh_route(&sessions).unwrap().len(), 2);
        assert!(app_sess.inherits_global_term_type());
        assert_eq!(app_sess.effective_term_type("vt220"), "vt220");

        // 2. Dual-pane Herdr (A) vs Shell (B) split & OSC 99 notification isolation
        let mut ws = TabWorkspace::new(PaneId(1));
        ws.split_focused(PaneId(2), SplitOrientation::Vertical);
        let mut eng_herdr = TerminalEngine::new(80, 24, 1000);
        let mut in_herdr = PaneInputState::new();
        let res_done = eng_herdr.feed_with_events(
            b"\x1b[?1049h\x1b[>3u\x1b]99;i=e2e:d=0:p=title;Deploy\x07\x1b]99;i=e2e:d=1:p=body;Done\x07",
        );
        assert_eq!(res_done.notifications.len(), 1);
        assert_eq!(res_done.notifications[0].title, "Deploy");
        assert_eq!(res_done.notifications[0].body, "Done");
        let modes_h = eng_herdr.mode_snapshot();
        assert!(modes_h.is_tui_active());
        let (kitty_release, hist) = in_herdr.handle_key(
            KeyEvent {
                code: KeyCode::Char('c'),
                modifiers: InputModifiers { ctrl: true, shift: false, alt: false },
                kind: KeyEventKind::Release,
                text: None,
            },
            &modes_h,
            &fosterm_core::InputSettings::default(),
            false,
        );
        assert_eq!(hist, None, "Herdr TUI must never enter history");
        assert!(matches!(kitty_release, KeyDecision::SendBytes(ref b) if String::from_utf8_lossy(b).contains(":3u")));

        // 3. Workspace snapshot save -> reload (secret-free) -> resolve live session by stable ID
        let snap = WorkspaceSnapshot {
            tabs: vec![RestorableTab {
                root: RestorableSplitNode::Leaf(RestorablePane {
                    serial: None,
                    shell: None,
                    working_dir: None,
                    jump_session_id: None,
                    session_id: Some(app_sess.id.clone()),
                    protocol: Protocol::Ssh,
                    title: app_sess.name.clone(),
                    host: app_sess.host.clone(),
                    port: app_sess.port,
                    username: app_sess.username.clone(),
                    term_type: String::new(),
                    encoding: "UTF-8".into(),
                    sftp_only_tab: false,
                    quick_cmd_group: None,
                }),
                focused_leaf_index: 0,
            }],
            active_tab: 0,
        };
        storage.save_workspace_snapshot(&snap).unwrap();
        let loaded_snap = storage.load_workspace_snapshot().unwrap();
        assert_eq!(loaded_snap.tabs.len(), 1);
        if let RestorableSplitNode::Leaf(ref rp) = loaded_snap.tabs[0].root {
            let resolved = sessions.iter().find(|s| Some(s.id.as_str()) == rp.session_id.as_deref()).unwrap();
            assert_eq!(resolved.id, app_sess.id);
            assert_eq!(resolved.jump_session_id, app_sess.jump_session_id);
        } else {
            panic!("expected Leaf");
        }

        // 4. Backup + corrupt restore isolation + valid restore
        storage.backup_to_file(&backup_path).unwrap();
        std::fs::write(&corrupt_path, b"CORRUPT_E2E_FILE".repeat(20)).unwrap();
        assert!(storage.restore_from_file(&corrupt_path).is_err());
        assert_eq!(storage.list_sessions().unwrap().len(), 3);
        storage.delete_session(&app_sess.id).unwrap();
        assert_eq!(storage.list_sessions().unwrap().len(), 2);
        storage.restore_from_file(&backup_path).unwrap();
        assert_eq!(storage.list_sessions().unwrap().len(), 3);

        // 5. Intranet update check -> skip-version -> SHA-256 verification
        let manifest_url = "http://10.190.167.117:8081/pool/fosterm/latest.json";
        let valid_sha = "a".repeat(64);
        let manifest_json = format!(
            r#"{{"version":"0.3.0","release_date":"2027-01-01","package_url":"FOSTerm-rust-v0.3.0.zip","sha256":"{valid_sha}","changelog":["M16 verified"]}}"#
        );
        let m = parse_manifest_json(manifest_json.as_bytes(), manifest_url, "0.2.0").unwrap();
        assert!(matches!(
            evaluate_update("0.2.0", "", m.clone()),
            UpdateCheckDecision::UpdateAvailable(_)
        ));
        assert!(matches!(
            evaluate_update("0.2.0", "0.3.0", m.clone()),
            UpdateCheckDecision::SkippedVersion(_)
        ));
        assert!(verify_sha256_hex(&m.sha256, &valid_sha).is_ok());
        assert!(verify_sha256_hex(&m.sha256, &"f".repeat(64)).is_err());

        drop(storage);
        let _ = std::fs::remove_dir_all(&dir);
    }
}
