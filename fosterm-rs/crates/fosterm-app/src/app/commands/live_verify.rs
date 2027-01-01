//! Live real-device verification harness for M9.2/M9.3 (Herdr on SSH Linux, Windows ConPTY,
//! and ConPTY -> WSL), M12 (real SFTP over SSH), and M14 (real standalone SSH tunnel).
//!
//! All tests are `#[ignore]` by default and configured exclusively via environment variables
//! so normal offline `cargo test --workspace --locked --offline` remains 100% deterministic
//! and never touches external hosts or personal credentials.

use fosterm_core::input_settings::InputSettings;
use fosterm_core::{AuthMethod, LocalShellConfig, StandaloneTunnel};
use fosterm_net::local_pty::spawn_local_shell;
use fosterm_net::sftp::{TransferControl, TransferResume};
use fosterm_net::ssh::{spawn_ssh, SshConnectParams};
use fosterm_net::tunnel::StandaloneTunnelRuntime;
use fosterm_net::{HostKeyDecision, TransportEvent, TransportHandle};
use fosterm_term::{
    GridCell, InputModifiers, KeyCode, KeyDecision, KeyEvent, KeyEventKind, MouseAction,
    MouseButton, MouseDecision, MouseEvent, MouseTrackingMode, PaneInputState, TerminalEngine,
};
use std::path::PathBuf;
use std::sync::Arc;
use std::time::{Duration, Instant};
use tokio::io::{AsyncReadExt, AsyncWriteExt};
use tokio::net::TcpStream;
use tokio::sync::mpsc;
use uuid::Uuid;

fn noop_wake() -> Arc<dyn Fn() + Send + Sync> {
    Arc::new(|| {})
}

fn live_ssh_env() -> Option<(String, u16, String, PathBuf)> {
    let host = std::env::var("FOSTERM_LIVE_HOST").ok()?;
    if host.trim().is_empty() {
        return None;
    }
    let port = std::env::var("FOSTERM_LIVE_PORT")
        .ok()
        .and_then(|s| s.parse().ok())
        .unwrap_or(22);
    let user = std::env::var("FOSTERM_LIVE_USER").unwrap_or_else(|_| "ubuntu".to_string());
    let key = std::env::var("FOSTERM_LIVE_KEY")
        .map(PathBuf::from)
        .unwrap_or_else(|_| {
            let home = std::env::var("USERPROFILE")
                .or_else(|_| std::env::var("HOME"))
                .unwrap_or_else(|_| ".".to_string());
            PathBuf::from(home).join(".ssh").join("id_ed25519")
        });
    Some((host, port, user, key))
}

fn render_screen_text(engine: &TerminalEngine) -> String {
    let snap = engine.snapshot(false);
    let mut out = String::new();
    for row in &snap.cells {
        let mut line = String::new();
        for cell in row {
            if !cell.wide_spacer {
                line.push(cell.c);
            }
        }
        out.push_str(line.trim_end());
        out.push('\n');
    }
    out
}

async fn pump_until<F>(
    ev_rx: &mut mpsc::Receiver<TransportEvent>,
    tx: &TransportHandle,
    engine: &mut TerminalEngine,
    raw_log: &mut Vec<u8>,
    timeout: Duration,
    mut pred: F,
) -> bool
where
    F: FnMut(&TerminalEngine, &[u8]) -> bool,
{
    let deadline = Instant::now() + timeout;
    loop {
        if pred(engine, raw_log) {
            return true;
        }
        let now = Instant::now();
        if now >= deadline {
            return false;
        }
        let remain = (deadline - now).min(Duration::from_millis(120));
        match tokio::time::timeout(remain, ev_rx.recv()).await {
            Ok(Some(TransportEvent::Output(bytes))) => {
                raw_log.extend_from_slice(&bytes);
                let res = engine.feed_with_events(&bytes);
                for resp in res.pty_writes {
                    let _ = tx.send_bytes(resp);
                }
            }
            Ok(Some(TransportEvent::HostKeyVerify(ch))) => {
                let _ = ch.respond.send(HostKeyDecision::TrustOnce);
            }
            Ok(Some(TransportEvent::Disconnected(reason))) => {
                eprintln!("[live] disconnected during pump: {reason}");
                return pred(engine, raw_log);
            }
            Ok(Some(_)) => {}
            Ok(None) => return pred(engine, raw_log),
            Err(_) => {}
        }
    }
}

async fn connect_live_ssh(
    rt: &tokio::runtime::Handle,
    host: &str,
    port: u16,
    user: &str,
    key: &PathBuf,
    cols: u16,
    rows: u16,
) -> (TransportHandle, mpsc::Receiver<TransportEvent>, String) {
    let params = SshConnectParams {
        host: host.to_string(),
        port,
        username: user.to_string(),
        auth_method: AuthMethod::PrivateKey,
        password: None,
        private_key_path: Some(key.to_string_lossy().to_string()),
        passphrase: None,
        term_type: "xterm-256color".to_string(),
        cols,
        rows,
        keepalive_secs: 20,
        expected_host_fingerprint: None,
        auto_open_sftp: false,
        jump_host: None,
        local_forwards: Vec::new(),
    };
    let (tx, mut ev_rx) = spawn_ssh(rt, params, noop_wake());
    let mut server_fp = String::new();
    let deadline = Instant::now() + Duration::from_secs(20);
    loop {
        assert!(Instant::now() < deadline, "SSH connect timed out");
        match tokio::time::timeout(Duration::from_secs(5), ev_rx.recv()).await {
            Ok(Some(TransportEvent::HostKeyVerify(ch))) => {
                server_fp = ch.fingerprint.clone();
                eprintln!(
                    "[live] TOFU host key received: {} ({})",
                    ch.key_type, ch.fingerprint
                );
                let _ = ch.respond.send(HostKeyDecision::TrustOnce);
            }
            Ok(Some(TransportEvent::Connected)) => {
                eprintln!("[live] SSH Connected to {user}@{host}:{port}");
                break;
            }
            Ok(Some(TransportEvent::Status(s))) => eprintln!("[live] status: {s}"),
            Ok(Some(TransportEvent::Disconnected(r))) => {
                panic!("SSH disconnected before ready: {r}");
            }
            Ok(Some(_)) => {}
            Ok(None) => panic!("SSH event channel closed"),
            Err(_) => {}
        }
    }
    (tx, ev_rx, server_fp)
}

#[test]
#[ignore]
fn live_1_ssh_shell_term_resize_sftp_and_tunnel() {
    let (host, port, user, key) = live_ssh_env().expect("set FOSTERM_LIVE_HOST to run the live SSH test");
    let rt = tokio::runtime::Runtime::new().unwrap();
    rt.block_on(async {
        let (tx, mut ev_rx, server_fp) =
            connect_live_ssh(rt.handle(), &host, port, &user, &key, 100, 30).await;
        assert!(!server_fp.is_empty(), "must receive real server host fingerprint");

        let mut engine = TerminalEngine::new(100, 30, 2000);
        let mut raw = Vec::new();
        let _ = pump_until(
            &mut ev_rx,
            &tx,
            &mut engine,
            &mut raw,
            Duration::from_secs(4),
            |_, r| String::from_utf8_lossy(r).contains('$') || String::from_utf8_lossy(r).contains('#'),
        )
        .await;

        // 1. Verify $TERM, UTF-8 Chinese/Emoji, and PTY resize (110x34)
        engine.resize(110, 34);
        assert!(tx.resize(110, 34));
        tokio::time::sleep(Duration::from_millis(250)).await;
        tx.send_bytes(b"printf 'TERM=%s SIZE=%s UTF8=\xE4\xB8\xAD\xE6\x96\x87\xF0\x9F\x9A\x80 DONE_OK\\n' \"$TERM\" \"$(stty size)\"\n".to_vec());
        let ok_shell = pump_until(
            &mut ev_rx,
            &tx,
            &mut engine,
            &mut raw,
            Duration::from_secs(6),
            |eng, _| {
                let txt = render_screen_text(eng);
                txt.contains("TERM=xterm-256color") && txt.contains("SIZE=34 110")
            },
        )
        .await;
        let screen = render_screen_text(&engine);
        assert!(ok_shell, "expected TERM=xterm-256color & SIZE=34 110 in screen:\n{screen}");
        assert!(screen.contains("中文"), "expected Chinese UTF-8 in:\n{screen}");
        eprintln!("[live] SSH shell + $TERM + PTY resize (34x110) + UTF-8 verified!");

        // 2. Real SFTP over SSH: mkdir_p, upload nested + Chinese + 256KB binary, stat, no-overwrite guard, walk, download byte-for-byte
        assert!(tx.request_sftp());
        let mut sftp_client = None;
        let sftp_deadline = Instant::now() + Duration::from_secs(15);
        while Instant::now() < sftp_deadline {
            match tokio::time::timeout(Duration::from_secs(2), ev_rx.recv()).await {
                Ok(Some(TransportEvent::SftpReady(c))) => {
                    sftp_client = Some(c);
                    break;
                }
                Ok(Some(TransportEvent::Output(b))) => {
                    let _ = engine.feed_with_events(&b);
                }
                Ok(Some(TransportEvent::Disconnected(r))) => panic!("SSH disconnected waiting for SFTP: {r}"),
                _ => {}
            }
        }
        let sftp = sftp_client.expect("SftpReady must arrive on real SSH server");

        let tag = Uuid::new_v4().simple().to_string();
        let remote_root = format!("/tmp/fosterm_live_sftp_{tag}");
        let remote_sub = format!("{remote_root}/nested");
        let local_tmp = std::env::temp_dir().join(format!("fosterm_live_sftp_{tag}"));
        std::fs::create_dir_all(&local_tmp).unwrap();

        let bin_payload: Vec<u8> = (0..(256 * 1024)).map(|i| ((i * 31 + 7) % 251) as u8).collect();
        let local_bin = local_tmp.join("payload_256k.bin");
        let local_cn = local_tmp.join("测试文档.txt");
        let local_other = local_tmp.join("other.bin");
        std::fs::write(&local_bin, &bin_payload).unwrap();
        std::fs::write(&local_cn, "FOSTerm 实机 SFTP 中文测试 2027\n").unwrap();
        std::fs::write(&local_other, b"DIFFERENT_CONTENT_MUST_NOT_OVERWRITE").unwrap();

        sftp.mkdir_p(&remote_sub).await.unwrap();
        let remote_bin = format!("{remote_root}/payload_256k.bin");
        let remote_cn = format!("{remote_sub}/测试文档.txt");

        let ctrl = TransferControl::new();
        let (prog_tx, _prog_rx) = mpsc::unbounded_channel();
        let mut resume = TransferResume::default();
        sftp.upload_file("t1".into(), &mut resume, &local_bin, &remote_bin, true, ctrl.clone(), prog_tx.clone(), noop_wake())
            .await
            .unwrap();
        let mut resume2 = TransferResume::default();
        sftp.upload_file("t2".into(), &mut resume2, &local_cn, &remote_cn, true, ctrl.clone(), prog_tx.clone(), noop_wake())
            .await
            .unwrap();

        // Off-UI conflict stat must detect payload_256k.bin with exact 256KB size
        let existing = sftp
            .stat_existing_in_dir(&remote_root, &["payload_256k.bin".to_string(), "missing.bin".to_string()])
            .await
            .unwrap();
        assert_eq!(existing.get("payload_256k.bin").map(|e| e.size), Some(256 * 1024));
        assert!(!existing.contains_key("missing.bin"));

        // Overwrite=false MUST fail and keep original 256KB bytes untouched!
        let mut resume3 = TransferResume::default();
        assert!(
            sftp.upload_file("t3".into(), &mut resume3, &local_other, &remote_bin, false, ctrl.clone(), prog_tx.clone(), noop_wake())
                .await
                .is_err(),
            "overwrite=false must reject existing remote file"
        );

        // Recursive remote walk must find both nested files
        let walked = sftp.walk_remote_dir(&remote_root).await.unwrap();
        assert_eq!(walked.len(), 2, "expected 2 files in walk: {walked:?}");

        // Download back and verify byte-for-byte integrity
        let dl_bin = local_tmp.join("dl_payload_256k.bin");
        let dl_cn = local_tmp.join("dl_cn.txt");
        let mut dl_res1 = TransferResume::default();
        sftp.download_file("d1".into(), &mut dl_res1, &remote_bin, &dl_bin, true, ctrl.clone(), prog_tx.clone(), noop_wake())
            .await
            .unwrap();
        let mut dl_res2 = TransferResume::default();
        sftp.download_file("d2".into(), &mut dl_res2, &remote_cn, &dl_cn, true, ctrl.clone(), prog_tx.clone(), noop_wake())
            .await
            .unwrap();
        assert_eq!(std::fs::read(&dl_bin).unwrap(), bin_payload);
        assert_eq!(
            std::fs::read_to_string(&dl_cn).unwrap(),
            "FOSTerm 实机 SFTP 中文测试 2027\n"
        );

        sftp.remove_dir_recursive(&remote_root).await.unwrap();
        let _ = std::fs::remove_dir_all(&local_tmp);
        eprintln!("[live] Real Linux SFTP upload/stat/no-overwrite/walk/download (256KB + Chinese) verified byte-for-byte!");

        // 3. Real Standalone SSH Tunnel through 124.223.56.144
        let remote_echo_port: u16 = 38917;
        let py_cmd = format!(
            "python3 -c \"import socket; s=socket.socket(); s.setsockopt(socket.SOL_SOCKET,socket.SO_REUSEADDR,1); s.bind(('127.0.0.1',{remote_echo_port})); s.listen(2); c,_=s.accept(); d=c.recv(64); c.sendall(b'ECHO:'+d); c.close(); s.close()\" >/dev/null 2>&1 & echo ECHO_SERVER_PID=$!\n"
        );
        tx.send_bytes(py_cmd.into_bytes());
        let ok_echo_srv = pump_until(
            &mut ev_rx,
            &tx,
            &mut engine,
            &mut raw,
            Duration::from_secs(5),
            |eng, _| render_screen_text(eng).contains("ECHO_SERVER_PID="),
        )
        .await;
        assert!(ok_echo_srv, "remote echo server failed to start");

        let probe = tokio::net::TcpListener::bind("127.0.0.1:0").await.unwrap();
        let local_tun_port = probe.local_addr().unwrap().port();
        drop(probe);

        let tun = StandaloneTunnel::new(
            "Live-SSH-Echo",
            "live-sess",
            local_tun_port,
            "127.0.0.1",
            remote_echo_port,
        );
        let tun_ssh_params = SshConnectParams {
            host: host.clone(),
            port,
            username: user.clone(),
            auth_method: AuthMethod::PrivateKey,
            password: None,
            private_key_path: Some(key.to_string_lossy().to_string()),
            passphrase: None,
            term_type: "xterm-256color".to_string(),
            cols: 80,
            rows: 24,
            keepalive_secs: 20,
            expected_host_fingerprint: Some(server_fp),
            auto_open_sftp: false,
            jump_host: None,
            local_forwards: vec![tun.to_rule()],
        };
        let mut tun_rt = StandaloneTunnelRuntime::new();
        tun_rt
            .start_ssh_tunnel(rt.handle(), &tun, tun_ssh_params, noop_wake())
            .unwrap();

        // Wait until tunnel listener comes up
        let mut connected_stream = None;
        for _ in 0..40 {
            if let Ok(stream) = TcpStream::connect(("127.0.0.1", local_tun_port)).await {
                connected_stream = Some(stream);
                break;
            }
            tokio::time::sleep(Duration::from_millis(200)).await;
        }
        let mut stream = connected_stream.expect("standalone SSH tunnel did not start listening");
        stream.write_all(b"FOSTerm-Live-Tunnel").await.unwrap();
        let mut reply = vec![0u8; 24];
        stream.read_exact(&mut reply).await.unwrap();
        assert_eq!(&reply, b"ECHO:FOSTerm-Live-Tunnel");
        drop(stream);
        assert!(tun_rt.stop_tunnel(&tun.id));
        eprintln!("[live] Real Standalone SSH Tunnel (127.0.0.1:{local_tun_port} -> {host} -> 127.0.0.1:{remote_echo_port}) verified!");

        tx.close();
    });
}

/// Shared Herdr v0.9.5 live protocol verification driver used across all 3 paths
/// (SSH Linux, Windows ConPTY, ConPTY -> WSL).
// Compare the actual rendered grid, not cursor-blink, clock or prompt changes.
fn vertical_dividers(engine: &TerminalEngine) -> Vec<usize> {
    let snap = engine.snapshot(false);
    (1..engine.cols().saturating_sub(1)).filter(|&col| {
        snap.cells.iter().filter(|row| {
            row.get(col).is_some_and(|cell| matches!(cell.c, '│' | '┃' | '║' | '▏' | '▕' | '|' | '┆' | '┊'))
        }).count() >= (engine.rows() / 3).max(3)
    }).collect()
}

#[test]
fn split_probe_requires_an_additional_vertical_divider() {
    let mut term = TerminalEngine::new(80, 24, 100);
    term.feed(b"clock 12:34");
    assert!(vertical_dividers(&term).is_empty());
    for i in 1..20 {
        term.feed(format!("\x1b[{i};40H│").as_bytes());
    }
    assert_eq!(vertical_dividers(&term), vec![39]);
}

async fn run_herdr_protocol_verification(
    label: &str,
    tx: &TransportHandle,
    ev_rx: &mut mpsc::Receiver<TransportEvent>,
    launch_cmd: &str,
    post_marker: &str,
    cleanup_cmd: &str,
    initial_cols: usize,
    initial_rows: usize,
) {
    let mut engine = TerminalEngine::new(initial_cols, initial_rows, 2000);
    let mut input = PaneInputState::new();
    let settings = InputSettings::herdr_priority();
    let mut raw = Vec::new();

    // Drain initial shell prompt
    tokio::time::sleep(Duration::from_millis(700)).await;
    let _ = pump_until(ev_rx, tx, &mut engine, &mut raw, Duration::from_secs(2), |_, _| false).await;

    // Launch real Herdr v0.9.5
    raw.clear();
    tx.send_bytes(launch_cmd.as_bytes().to_vec());

    let entered_tui = pump_until(
        ev_rx,
        tx,
        &mut engine,
        &mut raw,
        Duration::from_secs(12),
        |eng, _| eng.mode_snapshot().is_tui_active(),
    )
    .await;

    // Give Herdr a moment to finish drawing its UI & setting all terminal modes
    let _ = pump_until(ev_rx, tx, &mut engine, &mut raw, Duration::from_millis(1200), |_, _| false).await;
    let modes = engine.mode_snapshot();
    eprintln!(
        "[{label}] Herdr v0.9.5 mode_snapshot: tui={} alt_screen={} mouse={:?} enc={:?} kitty={} modOtherKeys={} bp={} focus={} sync={}",
        modes.is_tui_active(),
        modes.alt_screen,
        modes.mouse_tracking,
        modes.mouse_encoding,
        modes.kitty_flags,
        modes.modify_other_keys,
        modes.bracketed_paste,
        modes.focus_in_out,
        modes.sync_active
    );
    assert!(
        entered_tui && modes.is_tui_active(),
        "[{label}] Herdr did not enter TUI alt-screen! Raw tail: {:?}",
        String::from_utf8_lossy(&raw[raw.len().saturating_sub(400)..])
    );

    // Test 1: Mouse SGR right-click in Herdr-priority preset -> App passthrough; Shift+LeftClick -> Local selection override
    if !matches!(modes.mouse_tracking, MouseTrackingMode::None) {
        let cell = GridCell { col: 10, row: 5 };
        let rc = input.mouse.handle_event(
            MouseEvent {
                action: MouseAction::Down(MouseButton::Right),
                cell,
                modifiers: InputModifiers::none(),
            },
            &modes,
            &settings,
        );
        assert!(
            matches!(rc, MouseDecision::SendBytes(_)),
            "[{label}] Herdr-first right click must pass through to app: {rc:?}"
        );
        let shift_lc = input.mouse.handle_event(
            MouseEvent {
                action: MouseAction::Down(MouseButton::Left),
                cell,
                modifiers: InputModifiers { shift: true, ctrl: false, alt: false },
            },
            &modes,
            &settings,
        );
        assert_eq!(
            shift_lc,
            MouseDecision::LocalStartSelection(cell),
            "[{label}] Shift+Click must override mouse tracking for local selection"
        );
    }

    // Test 2: Send real prefix Ctrl+B + 'v' (vertical split) through PaneInputState & verify zero history leak
    let before = vertical_dividers(&engine);
    let (dec_prefix, hist_p) = input.handle_key(
        KeyEvent {
            code: KeyCode::Char('b'),
            modifiers: InputModifiers { ctrl: true, shift: false, alt: false },
            kind: KeyEventKind::Press,
            text: None,
        },
        &modes,
        &settings,
        false,
    );
    assert_eq!(hist_p, None, "[{label}] Herdr prefix must never enter command history");
    let KeyDecision::SendBytes(b) = dec_prefix else {
        panic!("[{label}] Herdr prefix key was consumed locally");
    };
    assert!(!b.is_empty() && tx.send_bytes(b));
    tokio::time::sleep(Duration::from_millis(200)).await;
    let (dec_v, hist_v) = input.handle_key(
        KeyEvent {
            code: KeyCode::Char('v'),
            modifiers: InputModifiers::none(),
            kind: KeyEventKind::Press,
            text: Some('v'),
        },
        &modes,
        &settings,
        false,
    );
    assert_eq!(hist_v, None);
    let KeyDecision::SendBytes(b) = dec_v else {
        panic!("[{label}] Herdr v key was consumed locally");
    };
    assert!(!b.is_empty() && tx.send_bytes(b));
    let split = pump_until(ev_rx, tx, &mut engine, &mut raw, Duration::from_secs(5), |eng, _| {
        eng.mode_snapshot().is_tui_active() && vertical_dividers(eng).len() > before.len()
    }).await;
    assert!(split, "[{label}] Ctrl+B v did not produce a new visible pane divider");

    // Test 3: Live resize while Herdr is running
    engine.resize(88, 26);
    assert!(tx.resize(88, 26));
    let _ = pump_until(ev_rx, tx, &mut engine, &mut raw, Duration::from_millis(800), |_, _| false).await;

    // Test 4: Detach cleanly via Ctrl+B + 'q' through PaneInputState
    let modes_before_quit = engine.mode_snapshot();
    let (KeyDecision::SendBytes(b), None) = input.handle_key(
        KeyEvent {
            code: KeyCode::Char('b'),
            modifiers: InputModifiers { ctrl: true, shift: false, alt: false },
            kind: KeyEventKind::Press,
            text: None,
        },
        &modes_before_quit,
        &settings,
        false,
    ) else {
        panic!("[{label}] detach key lost or written to history");
    };
    assert!(!b.is_empty() && tx.send_bytes(b));
    tokio::time::sleep(Duration::from_millis(200)).await;
    let (KeyDecision::SendBytes(b), None) = input.handle_key(
        KeyEvent {
            code: KeyCode::Char('q'),
            modifiers: InputModifiers::none(),
            kind: KeyEventKind::Press,
            text: Some('q'),
        },
        &modes_before_quit,
        &settings,
        false,
    ) else {
        panic!("[{label}] detach key lost or written to history");
    };
    assert!(!b.is_empty() && tx.send_bytes(b));

    let exited_tui = pump_until(
        ev_rx,
        tx,
        &mut engine,
        &mut raw,
        Duration::from_secs(8),
        |eng, _| !eng.mode_snapshot().is_tui_active(),
    )
    .await;
    let after = engine.mode_snapshot();
    eprintln!(
        "[{label}] After Herdr detach: tui={} alt_screen={} mouse={:?} kitty={} bp={} focus={}",
        after.is_tui_active(),
        after.alt_screen,
        after.mouse_tracking,
        after.kitty_flags,
        after.bracketed_paste,
        after.focus_in_out
    );
    assert!(exited_tui && !after.is_tui_active(), "[{label}] Herdr did not exit cleanly on Ctrl+B q");
    assert_eq!(after.kitty_flags, 0, "[{label}] residual Kitty flags after Herdr exit");
    assert_eq!(after.mouse_tracking, MouseTrackingMode::None, "[{label}] residual mouse tracking after Herdr exit");

    // Test 5: Normal shell completely recovered after Herdr exit (wait briefly for shell prompt return)
    let _ = pump_until(ev_rx, tx, &mut engine, &mut raw, Duration::from_millis(800), |_, _| false).await;
    tx.send_bytes(format!("echo {post_marker}\r").into_bytes());
    let shell_ok = pump_until(
        ev_rx,
        tx,
        &mut engine,
        &mut raw,
        Duration::from_secs(6),
        |eng, _| render_screen_text(eng).contains(post_marker),
    )
    .await;
    let screen_after = render_screen_text(&engine);
    assert!(
        shell_ok,
        "[{label}] post-Herdr normal shell did not echo {post_marker}. Screen:\n{screen_after}"
    );

    // Stop test Herdr server cleanly
    tx.send_bytes(cleanup_cmd.as_bytes().to_vec());
    let _ = pump_until(ev_rx, tx, &mut engine, &mut raw, Duration::from_secs(2), |_, _| false).await;
    eprintln!("[{label}] Herdr v0.9.5 full live cycle PASSED!");
}

#[test]
#[ignore]
fn live_2_ssh_linux_herdr_full_protocol_audit() {
    let (host, port, user, key) = live_ssh_env().expect("set FOSTERM_LIVE_HOST to run the live SSH test");
    let rt = tokio::runtime::Runtime::new().unwrap();
    rt.block_on(async {
        let (tx, mut ev_rx, _) =
            connect_live_ssh(rt.handle(), &host, port, &user, &key, 100, 32).await;
        let sess_name = format!("fosterm-ssh-{}", &Uuid::new_v4().simple().to_string()[..8]);
        eprintln!("isolated Herdr session {sess_name}");
        let cfg_path = format!("/tmp/{sess_name}.toml");
        let launch = format!(
            "printf 'onboarding = false\\n' > {cfg_path} && HERDR_CONFIG_PATH={cfg_path} ~/.local/bin/herdr --session {sess_name}\n"
        );
        let cleanup = format!(
            "HERDR_CONFIG_PATH={cfg_path} ~/.local/bin/herdr --session {sess_name} server stop >/dev/null 2>&1; rm -f {cfg_path}\n"
        );
        run_herdr_protocol_verification(
            "SSH-Linux",
            &tx,
            &mut ev_rx,
            &launch,
            "POST_HERDR_SSH_OK",
            &cleanup,
            100,
            32,
        )
        .await;
        tx.close();
    });
}

#[test]
#[ignore]
fn live_3_windows_conpty_herdr_verification() {
    let herdr_exe = std::env::var("FOSTERM_LIVE_WIN_HERDR")
        .expect("set FOSTERM_LIVE_WIN_HERDR to run the live ConPTY test");
    let rt = tokio::runtime::Runtime::new().unwrap();
    rt.block_on(async {
        let cfg = LocalShellConfig {
            program: "cmd.exe".to_string(),
            args: Vec::new(),
            working_dir: None,
        };
        let (tx, mut ev_rx) =
            spawn_local_shell(cfg, "xterm-256color".to_string(), 100, 32, noop_wake()).unwrap();
        let sess_name = format!("fosterm-win-{}", &Uuid::new_v4().simple().to_string()[..8]);
        let cfg_file = std::env::temp_dir().join(format!("{sess_name}.toml"));
        std::fs::write(&cfg_file, "onboarding = false\r\n").unwrap();
        let launch = format!(
            "set HERDR_CONFIG_PATH={}&& \"{}\" --session {}\r\n",
            cfg_file.display(),
            herdr_exe,
            sess_name
        );
        let cleanup = format!(
            "\"{}\" --session {} server stop >NUL 2>&1\r\n",
            herdr_exe, sess_name
        );
        run_herdr_protocol_verification(
            "Win-ConPTY",
            &tx,
            &mut ev_rx,
            &launch,
            "POST_HERDR_WIN_OK",
            &cleanup,
            100,
            32,
        )
        .await;
        tx.close();
        let _ = std::fs::remove_file(&cfg_file);
    });
}

#[test]
#[ignore]
fn live_4_conpty_to_wsl_herdr_verification() {
    let distro = std::env::var("FOSTERM_LIVE_WSL_DISTRO").unwrap_or_else(|_| "Ubuntu-24.04".into());
    let rt = tokio::runtime::Runtime::new().unwrap();
    rt.block_on(async {
        let cfg = LocalShellConfig {
            program: "wsl.exe".to_string(),
            args: vec!["-d".to_string(), distro.clone()],
            working_dir: None,
        };
        let (tx, mut ev_rx) =
            spawn_local_shell(cfg, "xterm-256color".to_string(), 100, 32, noop_wake()).unwrap();
        let sess_name = format!("fosterm-wsl-{}", &Uuid::new_v4().simple().to_string()[..8]);
        eprintln!("isolated Herdr session {sess_name}");
        let cfg_path = format!("/tmp/{sess_name}.toml");
        let launch = format!(
            "printf 'onboarding = false\\n' > {cfg_path} && HERDR_CONFIG_PATH={cfg_path} ~/.local/bin/herdr --session {sess_name}\n"
        );
        let cleanup = format!(
            "HERDR_CONFIG_PATH={cfg_path} ~/.local/bin/herdr --session {sess_name} server stop >/dev/null 2>&1; rm -f {cfg_path}\n"
        );
        run_herdr_protocol_verification(
            "ConPTY-WSL",
            &tx,
            &mut ev_rx,
            &launch,
            "POST_HERDR_WSL_OK",
            &cleanup,
            100,
            32,
        )
        .await;
        tx.close();
    });
}
