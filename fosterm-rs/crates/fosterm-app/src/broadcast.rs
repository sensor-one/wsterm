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
