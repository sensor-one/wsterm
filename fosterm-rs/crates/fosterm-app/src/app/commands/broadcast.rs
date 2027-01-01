//! Multi-target command input & broadcast dispatch engine (Task 3.4).
//!
//! Safety guarantees:
//! - Locks exact `(PaneId, ConnectionEpoch, alive_token, transport, encoding)` targets BEFORE sending.
//! - Excludes disconnected, read-only, and (by default) TUI/Herdr panes so broadcast never
//!   corrupts interactive applications.
//! - Encodes every line per-target using each pane's own `TextEncoding` (UTF-8 vs GBK).
//! - Supports Hex byte mode, escape sequence parsing, and cancellable paced line-by-line dispatch.

use crate::pane::{ConnectionEpoch, PaneId, TerminalPane};
use crate::tab_strip::TabStatus;
use fosterm_core::{parse_quick_command_steps, EscapeMode};
use fosterm_net::TransportHandle;
use fosterm_term::{encode_text_for_encoding, TextEncoding};
use std::sync::atomic::AtomicBool;
use std::sync::Arc;

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum BroadcastScope {
    FocusedPane,
    CurrentTabPanes,
    AllConnectedExcludeTui,
    AllConnectedIncludeTui,
}

impl BroadcastScope {
    pub fn from_index(idx: usize) -> Self {
        match idx {
            1 => Self::CurrentTabPanes,
            2 => Self::AllConnectedExcludeTui,
            3 => Self::AllConnectedIncludeTui,
            _ => Self::FocusedPane,
        }
    }
}

#[derive(Clone)]
pub struct LockedBroadcastTarget {
    #[allow(dead_code)]
    pub pane_id: PaneId,
    #[allow(dead_code)]
    pub epoch: ConnectionEpoch,
    pub write_token: Arc<AtomicBool>,
    pub transport: TransportHandle,
    pub encoding: TextEncoding,
    pub title: String,
}

#[derive(Default)]
pub struct TargetSelectionSummary {
    pub targets: Vec<LockedBroadcastTarget>,
    pub skipped_tui: usize,
    pub skipped_readonly: usize,
    pub skipped_disconnected: usize,
}

/// Filter and lock valid broadcast targets according to `scope` and safety rules.
pub fn select_broadcast_targets(
    scope: BroadcastScope,
    focused_pane: Option<PaneId>,
    current_tab_panes: &[PaneId],
    all_panes: &[TerminalPane],
) -> TargetSelectionSummary {
    let mut out = TargetSelectionSummary::default();
    let include_tui = matches!(
        scope,
        BroadcastScope::FocusedPane | BroadcastScope::AllConnectedIncludeTui
    );

    let candidate_ids: Vec<PaneId> = match scope {
        BroadcastScope::FocusedPane => focused_pane.into_iter().collect(),
        BroadcastScope::CurrentTabPanes => current_tab_panes.to_vec(),
        BroadcastScope::AllConnectedExcludeTui | BroadcastScope::AllConnectedIncludeTui => {
            all_panes.iter().map(|p| p.pane_id).collect()
        }
    };

    for pid in candidate_ids {
        let Some(pane) = all_panes.iter().find(|p| p.pane_id == pid) else {
            continue;
        };
        if pane.status != TabStatus::Connected || pane.transport.is_none() {
            out.skipped_disconnected += 1;
            continue;
        }
        if pane.read_only {
            out.skipped_readonly += 1;
            continue;
        }
        if !include_tui && pane.engine.mode_snapshot().is_tui_active() {
            out.skipped_tui += 1;
            continue;
        }
        if let Some(tr) = pane.transport.clone() {
            out.targets.push(LockedBroadcastTarget {
                pane_id: pane.pane_id,
                epoch: pane.epoch,
                write_token: pane.write_token.clone(),
                transport: tr,
                encoding: pane.encoding(),
                title: pane.title.clone(),
            });
        }
    }

    out
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub enum BroadcastStepPayload {
    RawBytes(Vec<u8>),
    Text(String),
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct BroadcastStep {
    pub delay_ms: u64,
    pub payload: BroadcastStepPayload,
}

impl BroadcastStepPayload {
    pub fn encode_for(&self, encoding: TextEncoding) -> Vec<u8> {
        match self {
            BroadcastStepPayload::RawBytes(b) => b.clone(),
            BroadcastStepPayload::Text(s) => encode_text_for_encoding(s, encoding),
        }
    }
}

/// Parse a Hex byte string (e.g., `"01 0A ff"` or `"0x0d, 0x0a"`) into raw bytes.
pub fn parse_hex_payload(raw: &str) -> Result<Vec<u8>, String> {
    let cleaned = raw
        .replace(',', " ")
        .replace(';', " ")
        .replace("0x", " ")
        .replace("0X", " ");
    let mut out = Vec::new();
    for tok in cleaned.split_whitespace() {
        if tok.len() % 2 != 0 {
            return Err(format!("Hex 字节长度必须为偶数: '{tok}'"));
        }
        let mut i = 0;
        while i < tok.len() {
            let pair = &tok[i..i + 2];
            let byte = u8::from_str_radix(pair, 16)
                .map_err(|_| format!("无效的十六进制字节: '{pair}'"))?;
            out.push(byte);
            i += 2;
        }
    }
    if out.is_empty() {
        return Err("请输入有效的十六进制字节（如 0D 0A 或 48 65 6C 6C 6F）".to_string());
    }
    Ok(out)
}

/// Build ordered broadcast execution steps from the command input box.
pub fn build_broadcast_steps(
    raw_text: &str,
    hex_mode: bool,
    parse_escapes: bool,
    line_delay_ms: u64,
) -> Result<Vec<BroadcastStep>, String> {
    if raw_text.trim().is_empty() {
        return Err("发送内容为空".to_string());
    }
    if hex_mode {
        let bytes = parse_hex_payload(raw_text)?;
        return Ok(vec![BroadcastStep {
            delay_ms: 0,
            payload: BroadcastStepPayload::RawBytes(bytes),
        }]);
    }

    if parse_escapes {
        let parsed = parse_quick_command_steps(raw_text, true, EscapeMode::Standard);
        let mut steps = Vec::new();
        for (i, st) in parsed.into_iter().enumerate() {
            let extra = if i > 0 { line_delay_ms } else { 0 };
            let text = String::from_utf8_lossy(&st.payload).into_owned();
            steps.push(BroadcastStep {
                delay_ms: st.delay_ms.saturating_add(extra),
                payload: BroadcastStepPayload::Text(text),
            });
        }
        return Ok(steps);
    }

    // Standard line-by-line text mode: preserves exact Unicode until per-target charset encoding.
    let norm = raw_text.replace("\r\n", "\n").replace('\r', "\n");
    let lines: Vec<&str> = norm.split('\n').collect();
    let mut steps = Vec::new();
    for (i, line) in lines.iter().enumerate() {
        if i == lines.len() - 1 && line.is_empty() && lines.len() > 1 {
            break;
        }
        steps.push(BroadcastStep {
            delay_ms: if i > 0 { line_delay_ms } else { 0 },
            payload: BroadcastStepPayload::Text(format!("{line}\r")),
        });
    }
    Ok(steps)
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::pane::{PaneSelection, TabSftpState};
    use fosterm_core::{Protocol, SessionConfig, SessionInputOverrides};
    use fosterm_term::{PaneInputState, StreamDecoder, TerminalEngine};

    fn mock_pane(
        id: u64,
        connected: bool,
        read_only: bool,
        tui: bool,
        enc: TextEncoding,
    ) -> TerminalPane {
        let (tx, _rx) = TransportHandle::channel();
        let mut engine = TerminalEngine::new(80, 24, 100);
        if tui {
            engine.feed(b"\x1b[?1049h\x1b[?1002h");
        }
        TerminalPane {
            pane_id: PaneId(id),
            epoch: ConnectionEpoch(1),
            canvas_hwnd: std::ptr::null_mut(),
            alive_token: Arc::new(AtomicBool::new(connected)),
            write_token: Arc::new(AtomicBool::new(connected && !read_only)),
            session_id: None,
            launch_config: SessionConfig::new_local(format!("p{id}")),
            title: format!("p{id}"),
            protocol: Protocol::Ssh,
            term_type: "xterm-256color".into(),
            status: if connected { TabStatus::Connected } else { TabStatus::Disconnected },
            status_text: String::new(),
            engine,
            decoder: StreamDecoder::new(enc),
            input: PaneInputState::new(),
            input_overrides: SessionInputOverrides::default(),
            selection: PaneSelection::default(),
            read_only,
            logger: None,
            paced_paste_cancel: None,
            search_matches: Vec::new(),
            active_match: None,
            transport: if connected { Some(tx) } else { None },
            event_rx: None,
            sftp: TabSftpState::new(),
            sftp_only_tab: false,
            quick_cmd_group: None,
            last_pty_size: (80, 24),
        }
    }

    #[test]
    fn broadcast_filters_disconnected_readonly_and_tui_by_default() {
        let panes = vec![
            mock_pane(1, true, false, false, TextEncoding::Utf8),
            mock_pane(2, true, false, true, TextEncoding::Utf8),  // Herdr / TUI
            mock_pane(3, true, true, false, TextEncoding::Utf8),  // Read-Only
            mock_pane(4, false, false, false, TextEncoding::Utf8), // Disconnected
            mock_pane(5, true, false, false, TextEncoding::Gbk),  // GBK device
        ];

        let sel = select_broadcast_targets(
            BroadcastScope::AllConnectedExcludeTui,
            Some(PaneId(1)),
            &[PaneId(1)],
            &panes,
        );
        assert_eq!(sel.targets.len(), 2);
        assert_eq!(sel.targets[0].pane_id, PaneId(1));
        assert_eq!(sel.targets[1].pane_id, PaneId(5));
        assert_eq!(sel.skipped_tui, 1);
        assert_eq!(sel.skipped_readonly, 1);
        assert_eq!(sel.skipped_disconnected, 1);

        // Opting into TUI includes pane 2, still excludes read-only & disconnected.
        let sel_inc = select_broadcast_targets(
            BroadcastScope::AllConnectedIncludeTui,
            Some(PaneId(1)),
            &[PaneId(1)],
            &panes,
        );
        assert_eq!(sel_inc.targets.len(), 3);
    }

    #[test]
    fn hex_parsing_and_per_target_gbk_vs_utf8_encoding() {
        assert_eq!(parse_hex_payload("0x0D, 0A 4142").unwrap(), vec![0x0d, 0x0a, 0x41, 0x42]);
        assert!(parse_hex_payload("ZZ").is_err());

        let steps = build_broadcast_steps("中文", false, false, 0).unwrap();
        assert_eq!(steps.len(), 1);
        let utf8 = steps[0].payload.encode_for(TextEncoding::Utf8);
        let gbk = steps[0].payload.encode_for(TextEncoding::Gbk);
        assert_eq!(utf8, "中文\r".as_bytes());
        assert_eq!(gbk, vec![0xD6, 0xD0, 0xCE, 0xC4, 0x0D]);
    }
}

use crate::app::*;

impl MainApp {
    pub(in crate::app) fn layout_broadcast_bar(&self, w: i32, top: i32, bar_h: i32, dpi: u32) {
        let show = self.show_broadcast_bar && bar_h > 0;
        let sw = if show { SW_SHOW } else { SW_HIDE };
        for &h in &[
            self.bc_scope_combo,
            self.bc_count_lbl,
            self.bc_delay_lbl,
            self.bc_delay_edit,
            self.bc_hex_chk,
            self.bc_esc_chk,
            self.bc_send_btn,
            self.bc_stop_btn,
            self.bc_input_edit,
        ] {
            unsafe { ShowWindow(h, sw) };
        }
        if !show {
            return;
        }
        let s = |v| scale_px(v, dpi);
        let pad = s(6);
        let y1 = top + s(4);
        let bh = s(22);
        unsafe {
            let mut x = pad;
            let scope_w = s(172);
            MoveWindow(self.bc_scope_combo, x, y1, scope_w, s(160), 1);
            x += scope_w + s(6);
            let cnt_w = s(156);
            MoveWindow(self.bc_count_lbl, x, y1 + s(3), cnt_w, bh, 1);
            x += cnt_w + s(6);
            MoveWindow(self.bc_delay_lbl, x, y1 + s(3), s(68), bh, 1);
            x += s(70);
            MoveWindow(self.bc_delay_edit, x, y1, s(46), bh, 1);
            x += s(52);
            MoveWindow(self.bc_hex_chk, x, y1, s(46), bh, 1);
            x += s(50);
            MoveWindow(self.bc_esc_chk, x, y1, s(50), bh, 1);

            let stop_w = s(48);
            let send_w = s(74);
            MoveWindow(self.bc_stop_btn, w - pad - stop_w, y1, stop_w, bh, 1);
            MoveWindow(self.bc_send_btn, w - pad - stop_w - s(4) - send_w, y1, send_w, bh, 1);

            let y2 = y1 + bh + s(4);
            let input_h = (bar_h - bh - s(12)).max(s(40));
            MoveWindow(self.bc_input_edit, pad, y2, (w - pad * 2).max(120), input_h, 1);
        }
    }

    pub(in crate::app) fn toggle_broadcast_bar(&mut self, show: bool) {
        self.show_broadcast_bar = show;
        self.sync_menu_checks();
        self.sync_action_states();
        self.update_broadcast_target_label();
        self.relayout();
        if show {
            unsafe { SetFocus(self.bc_input_edit) };
        } else {
            self.focus_active_canvas();
        }
    }

    fn current_broadcast_scope(&self) -> BroadcastScope {
        let idx = unsafe { SendMessageW(self.bc_scope_combo, CB_GETCURSEL, 0, 0) };
        BroadcastScope::from_index(idx.max(0) as usize)
    }

    pub(in crate::app) fn update_broadcast_target_label(&self) {
        if self.bc_count_lbl.is_null() {
            return;
        }
        let scope = self.current_broadcast_scope();
        let tab_panes = self
            .workspaces
            .get(self.active_tab)
            .map(|w| w.pane_ids())
            .unwrap_or_default();
        let summary = select_broadcast_targets(scope, self.active_pane_id(), &tab_panes, &self.panes);
        let mut lbl = format!("有效目标: {} 个", summary.targets.len());
        let mut notes = Vec::new();
        if summary.skipped_tui > 0 {
            notes.push(format!("TUI:{}", summary.skipped_tui));
        }
        if summary.skipped_readonly > 0 {
            notes.push(format!("只读:{}", summary.skipped_readonly));
        }
        if summary.skipped_disconnected > 0 {
            notes.push(format!("断开:{}", summary.skipped_disconnected));
        }
        if !notes.is_empty() {
            lbl.push_str(&format!(" (跳过 {})", notes.join(" ")));
        }
        set_window_text(self.bc_count_lbl, &lbl);
    }

    pub(in crate::app) fn stop_broadcast(&mut self) {
        if let Some(cancel) = self.broadcast_cancel.take() {
            cancel.store(true, Ordering::Release);
            self.toast_msg = "已停止正在进行的广播发送".to_string();
            self.update_status_bar();
        }
    }

    pub(in crate::app) fn send_broadcast_command(&mut self) {
        let raw = get_window_text(self.bc_input_edit);
        let scope = self.current_broadcast_scope();
        let tab_panes = self
            .workspaces
            .get(self.active_tab)
            .map(|w| w.pane_ids())
            .unwrap_or_default();
        let summary = select_broadcast_targets(scope, self.active_pane_id(), &tab_panes, &self.panes);
        self.update_broadcast_target_label();

        if summary.targets.is_empty() {
            // Preserve input text & do NOT record history when there are zero valid receivers!
            self.toast_msg = format!(
                "广播未发送：无有效目标（跳过 断开:{} 只读:{} TUI:{}）",
                summary.skipped_disconnected, summary.skipped_readonly, summary.skipped_tui
            );
            self.update_status_bar();
            return;
        }

        let hex_mode =
            unsafe { SendMessageW(self.bc_hex_chk, BM_GETCHECK, 0, 0) == BST_CHECKED as isize };
        let parse_esc =
            unsafe { SendMessageW(self.bc_esc_chk, BM_GETCHECK, 0, 0) == BST_CHECKED as isize };
        let delay_ms = get_window_text(self.bc_delay_edit)
            .trim()
            .parse::<u64>()
            .unwrap_or(0)
            .min(10_000);

        let steps = match build_broadcast_steps(&raw, hex_mode, parse_esc, delay_ms) {
            Ok(s) => s,
            Err(e) => {
                self.toast_msg = format!("命令格式错误: {e}");
                self.update_status_bar();
                return;
            }
        };

        // Record each original line into command history only after target lock & validation succeed.
        if !hex_mode && self.settings.autocomplete_enabled {
            let norm = raw.replace("\r\n", "\n").replace('\r', "\n");
            for line in norm.split('\n') {
                let t = line.trim();
                if !t.is_empty() {
                    let _ = self.storage.record_command_history(t);
                }
            }
        }

        self.stop_broadcast();
        let cancel = Arc::new(AtomicBool::new(false));
        self.broadcast_cancel = Some(cancel.clone());
        let target_count = summary.targets.len();
        let target_names: String = summary
            .targets
            .iter()
            .take(3)
            .map(|t| t.title.as_str())
            .collect::<Vec<_>>()
            .join(", ");
        let suffix = if target_count > 3 { " 等" } else { "" };
        let targets = summary.targets;

        set_window_text(self.bc_input_edit, "");
        self.toast_msg = format!(
            "已向 {target_count} 个目标 [{target_names}{suffix}] 提交 {} 步命令（跳过 断开:{} 只读:{} TUI:{}）",
            steps.len(),
            summary.skipped_disconnected,
            summary.skipped_readonly,
            summary.skipped_tui
        );
        self.update_status_bar();

        self.rt.spawn(async move {
            for step in steps {
                if cancel.load(Ordering::Acquire) {
                    break;
                }
                if step.delay_ms > 0 {
                    tokio::time::sleep(std::time::Duration::from_millis(step.delay_ms)).await;
                }
                if cancel.load(Ordering::Acquire) {
                    break;
                }
                for target in &targets {
                    // Connection-epoch guard: if target closed or reconnected mid-sequence, stop sending to it!
                    if !target.write_token.load(Ordering::Acquire) {
                        continue;
                    }
                    let encoded = step.payload.encode_for(target.encoding);
                    if !encoded.is_empty() {
                        let _ = target.transport.send_guarded(encoded, &target.write_token).await;
                    }
                }
            }
        });
    }
}
