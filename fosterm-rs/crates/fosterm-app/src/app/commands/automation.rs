//! M14: Standalone SSH tunnels, cancellable Playbook automation, and isolated profile backup/restore.

use crate::app::*;
use crate::dialogs::{
    show_playbook_manager_dialog, show_tunnel_manager_dialog, PlaybookManagerAction,
    TunnelManagerAction,
};
use fosterm_core::{
    parse_quick_command_steps, EscapeMode, PlaybookProfile, QuickCommandStep, StandaloneTunnel,
};
use fosterm_net::ssh::SshConnectParams;
use fosterm_storage::Storage;
use std::sync::atomic::{AtomicBool, Ordering};
use std::sync::Arc;
use std::time::Duration;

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
        let password = sess
            .encrypted_password
            .as_deref()
            .and_then(|e| unprotect_secret(e).ok());
        let passphrase = sess
            .encrypted_passphrase
            .as_deref()
            .and_then(|e| unprotect_secret(e).ok());
        let known_fp = self
            .storage
            .get_known_host(&sess.host, sess.port)
            .ok()
            .flatten()
            .map(|r| r.fingerprint);

        let params = SshConnectParams {
            host: sess.host.clone(),
            port: sess.port,
            username: sess.username.clone(),
            auth_method: sess.auth_method,
            password,
            private_key_path: sess.private_key_path.clone(),
            passphrase,
            term_type: sess.effective_term_type(&self.settings.default_term_type),
            cols: 80,
            rows: 24,
            keepalive_secs: 20,
            expected_host_fingerprint: known_fp,
            auto_open_sftp: false,
            jump_host: None,
            local_forwards: vec![tun.to_rule()],
        };
        let wake = self.wake_callback();
        match self
            .tunnel_runtime
            .start_ssh_tunnel(self.rt.handle(), tun, params, wake)
        {
            Ok(()) => {
                self.toast_msg = format!(
                    "已启动隧道「{}」({}:{} -> {}:{})",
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

        match self.storage.restore_from_file(&src) {
            Ok(restored) => {
                self.sessions = self.storage.list_sessions().unwrap_or_default();
                self.quick_commands = self.storage.list_quick_commands().unwrap_or_default();
                self.settings = self.storage.load_settings().unwrap_or_default();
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
}
