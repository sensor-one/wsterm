//! Local shell transport via `portable-pty` (Windows ConPTY / Unix PTY).

use crate::{
    TransportCommand, TransportEvent, TransportHandle, TRANSPORT_CMD_CAPACITY,
    TRANSPORT_EVENT_CAPACITY,
};
use fosterm_core::LocalShellConfig;
use portable_pty::{native_pty_system, CommandBuilder, PtySize};
use std::io::{Read, Write};
use std::sync::Arc;
use tokio::sync::mpsc;

pub fn spawn_local_shell(
    cfg: LocalShellConfig,
    term_type: String,
    cols: u16,
    rows: u16,
    on_wake: Arc<dyn Fn() + Send + Sync>,
) -> anyhow::Result<(TransportHandle, mpsc::Receiver<TransportEvent>)> {
    let pty_system = native_pty_system();
    let pair = pty_system.openpty(PtySize {
        rows: rows.max(1),
        cols: cols.max(2),
        pixel_width: 0,
        pixel_height: 0,
    })?;

    let mut cmd = CommandBuilder::new(&cfg.program);
    for arg in &cfg.args {
        cmd.arg(arg);
    }
    if let Some(dir) = &cfg.working_dir {
        if !dir.trim().is_empty() {
            cmd.cwd(dir);
        }
    }
    cmd.env("TERM", &term_type);

    let mut child = pair.slave.spawn_command(cmd)?;
    drop(pair.slave);

    let mut reader = pair.master.try_clone_reader()?;
    let mut writer = pair.master.take_writer()?;
    let master = pair.master;

    let (ev_tx, ev_rx) = mpsc::channel(TRANSPORT_EVENT_CAPACITY);
    let (cmd_tx, mut cmd_rx) = mpsc::channel(TRANSPORT_CMD_CAPACITY);

    let _ = ev_tx.try_send(TransportEvent::Connected);
    on_wake();

    // Blocking reader thread for PTY stdout/stderr (blocking_send enforces natural backpressure).
    let ev_tx_read = ev_tx.clone();
    let wake_read = on_wake.clone();
    std::thread::Builder::new()
        .name("fosterm-pty-read".into())
        .spawn(move || {
            let mut buf = [0u8; 8192];
            loop {
                match reader.read(&mut buf) {
                    Ok(0) => break,
                    Ok(n) => {
                        if ev_tx_read
                            .blocking_send(TransportEvent::Output(buf[..n].to_vec()))
                            .is_err()
                        {
                            break;
                        }
                        wake_read();
                    }
                    Err(_) => break,
                }
            }
            let _ = child.wait();
            let _ = ev_tx_read
                .blocking_send(TransportEvent::Disconnected("Local shell exited".into()));
            wake_read();
        })?;

    // Blocking writer/control thread for PTY stdin & resize.
    std::thread::Builder::new()
        .name("fosterm-pty-write".into())
        .spawn(move || {
            while let Some(cmd) = cmd_rx.blocking_recv() {
                match cmd {
                    TransportCommand::SendBytes(data) => {
                        if writer.write_all(&data).is_err() {
                            break;
                        }
                        let _ = writer.flush();
                    }
                    TransportCommand::Resize { cols, rows } => {
                        let _ = master.resize(PtySize {
                            rows: rows.max(1),
                            cols: cols.max(2),
                            pixel_width: 0,
                            pixel_height: 0,
                        });
                    }
                    TransportCommand::OpenSftp => {}
                    TransportCommand::Close => break,
                }
            }
        })?;

    Ok((TransportHandle { cmd_tx }, ev_rx))
}
