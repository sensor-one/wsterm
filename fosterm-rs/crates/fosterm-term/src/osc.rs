//! Streaming OSC parser for OSC 7 (CWD) and desktop notifications (OSC 9, OSC 99 multipart, OSC 777).
//!
//! Aligned with C++ `kxterm/qvteimpl.cpp::handleOscNotification`:
//! - Works across arbitrary 1-byte chunk boundaries with both BEL (`0x07`) and ST (`ESC \`) terminators
//! - Enforces 64 KB per-OSC payload cap (`MAX_OSC_PAYLOAD_BYTES`)
//! - Enforces 64 KB cumulative `title + body` cap on multipart OSC 99 (`MAX_OSC99_TOTAL_CHARS`)
//! - Expires stale incomplete OSC 99 fragments after 30s (`OSC99_PENDING_TTL`)
//! - Clears pending OSC 99 fragments cleanly on terminal reset (`RIS` / reconnect)

use fosterm_core::{SshPathResolver, SshPathState};
use std::time::{Duration, Instant};

pub const MAX_OSC_PAYLOAD_BYTES: usize = 64 * 1024;
pub const MAX_OSC99_TOTAL_CHARS: usize = 64 * 1024;
pub const OSC99_PENDING_TTL: Duration = Duration::from_secs(30);

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct DesktopNotification {
    pub title: String,
    pub body: String,
}

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
enum OscState {
    Ground,
    SawEsc,
    Code,
    Payload,
    PayloadEsc,
}

#[derive(Debug, Default)]
struct Osc99Pending {
    id: String,
    title: String,
    body: String,
    started_at: Option<Instant>,
}

impl Osc99Pending {
    fn clear(&mut self) {
        self.id.clear();
        self.title.clear();
        self.body.clear();
        self.started_at = None;
    }
}

/// Bounded streaming parser sniffing OSC 7, OSC 9, OSC 99, and OSC 777 without interfering
/// with `alacritty_terminal`'s own VTE state machine.
pub struct OscStreamParser {
    state: OscState,
    code_buf: Vec<u8>,
    payload_buf: Vec<u8>,
    osc99: Osc99Pending,
    pending_notifications: Vec<DesktopNotification>,
}

impl Default for OscStreamParser {
    fn default() -> Self {
        Self {
            state: OscState::Ground,
            code_buf: Vec::with_capacity(8),
            payload_buf: Vec::new(),
            osc99: Osc99Pending::default(),
            pending_notifications: Vec::new(),
        }
    }
}

impl OscStreamParser {
    pub fn reset_pending(&mut self) {
        self.state = OscState::Ground;
        self.code_buf.clear();
        self.payload_buf.clear();
        self.osc99.clear();
    }

    pub fn has_pending_osc99(&self) -> bool {
        self.osc99.started_at.is_some()
    }

    pub fn drain_notifications(&mut self) -> Vec<DesktopNotification> {
        std::mem::take(&mut self.pending_notifications)
    }

    pub fn feed(&mut self, bytes: &[u8], path_state: &mut SshPathState, now: Instant) {
        for &b in bytes {
            match self.state {
                OscState::Ground => {
                    if b == 0x1b {
                        self.state = OscState::SawEsc;
                    }
                }
                OscState::SawEsc => {
                    if b == b']' {
                        self.code_buf.clear();
                        self.payload_buf.clear();
                        self.state = OscState::Code;
                    } else if b == 0x1b {
                        self.state = OscState::SawEsc;
                    } else {
                        self.state = OscState::Ground;
                    }
                }
                OscState::Code => {
                    if b.is_ascii_digit() && self.code_buf.len() < 4 {
                        self.code_buf.push(b);
                    } else if b == b';' && !self.code_buf.is_empty() {
                        self.payload_buf.clear();
                        self.state = OscState::Payload;
                    } else if b == 0x1b {
                        self.state = OscState::SawEsc;
                    } else {
                        self.state = OscState::Ground;
                    }
                }
                OscState::Payload => {
                    if b == 0x07 {
                        self.finish_osc(path_state, now);
                        self.state = OscState::Ground;
                    } else if b == 0x1b {
                        self.state = OscState::PayloadEsc;
                    } else if self.payload_buf.len() < MAX_OSC_PAYLOAD_BYTES {
                        self.payload_buf.push(b);
                    }
                }
                OscState::PayloadEsc => {
                    if b == b'\\' {
                        self.finish_osc(path_state, now);
                        self.state = OscState::Ground;
                    } else if b == b']' {
                        // Abandoned previous OSC; start new OSC cleanly
                        self.code_buf.clear();
                        self.payload_buf.clear();
                        self.state = OscState::Code;
                    } else {
                        self.state = OscState::Ground;
                    }
                }
            }
        }
    }

    fn finish_osc(&mut self, path_state: &mut SshPathState, now: Instant) {
        let code_str = std::str::from_utf8(&self.code_buf).unwrap_or("");
        let Ok(osc_num) = code_str.parse::<u32>() else {
            self.code_buf.clear();
            self.payload_buf.clear();
            return;
        };
        let payload = String::from_utf8_lossy(&self.payload_buf).into_owned();
        self.code_buf.clear();
        self.payload_buf.clear();

        match osc_num {
            7 => {
                SshPathResolver::apply_osc7(path_state, &payload);
            }
            9 | 99 | 777 => {
                self.handle_notification(osc_num, &payload, now);
            }
            _ => {}
        }
    }

    fn handle_notification(&mut self, osc: u32, payload: &str, now: Instant) {
        let mut title = String::new();
        let mut body = String::new();

        match osc {
            9 => {
                if payload.is_empty()
                    || payload == "4"
                    || payload.starts_with("4;")
                    || payload == "9"
                    || payload.starts_with("9;")
                {
                    return;
                }
                body = payload.trim().to_string();
            }
            99 => {
                let Some((meta, raw_text)) = payload.split_once(';') else {
                    return;
                };
                let text = raw_text.trim();
                let mut done = true;
                let mut is_body = false;
                let mut id = String::new();

                for kv in meta.split(':').filter(|s| !s.is_empty()) {
                    if let Some((k, v)) = kv.split_once('=') {
                        match k {
                            "d" => done = v != "0",
                            "p" => is_body = v == "body",
                            "i" => id = v.to_string(),
                            _ => {}
                        }
                    }
                }

                if let Some(started) = self.osc99.started_at {
                    if now.saturating_duration_since(started) > OSC99_PENDING_TTL {
                        self.osc99.clear();
                    }
                }
                if id != self.osc99.id || self.osc99.started_at.is_none() {
                    self.osc99.clear();
                    self.osc99.id = id;
                    self.osc99.started_at = Some(now);
                }

                if !text.is_empty() {
                    let cur_total =
                        self.osc99.title.chars().count() + self.osc99.body.chars().count();
                    let remain = MAX_OSC99_TOTAL_CHARS.saturating_sub(cur_total);
                    if remain > 0 {
                        let dst = if is_body {
                            &mut self.osc99.body
                        } else {
                            &mut self.osc99.title
                        };
                        if !dst.is_empty() && remain > 1 {
                            dst.push(' ');
                            dst.extend(text.chars().take(remain - 1));
                        } else if dst.is_empty() {
                            dst.extend(text.chars().take(remain));
                        }
                    }
                }

                if !done {
                    return;
                }
                title = std::mem::take(&mut self.osc99.title);
                body = std::mem::take(&mut self.osc99.body);
                self.osc99.clear();
            }
            777 => {
                let Some(rest) = payload.strip_prefix("notify;") else {
                    return;
                };
                if let Some((t, b)) = rest.split_once(';') {
                    title = t.trim().to_string();
                    body = b.trim().to_string();
                } else {
                    title = rest.trim().to_string();
                }
            }
            _ => return,
        }

        if title.is_empty() && !body.is_empty() {
            if let Some((t, b)) = body.split_once(": ") {
                if !t.is_empty() && !b.is_empty() {
                    title = t.trim().to_string();
                    body = b.trim().to_string();
                }
            }
        }
        if title.is_empty() && body.is_empty() {
            return;
        }
        self.pending_notifications
            .push(DesktopNotification { title, body });
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn osc99_multipart_64kb_cap_ttl_and_reset_cleanup() {
        let mut p = OscStreamParser::default();
        let mut path = SshPathState::default();
        let t0 = Instant::now();

        // Regression #8 from test_audit_fixes.cpp: 20 x 8KB chunks + final d=1
        p.feed(b"\x1b]99;i=flood:d=0:p=title;BigTitle\x07", &mut path, t0);
        let chunk8k = "A".repeat(8192);
        for _ in 0..20 {
            let seq = format!("\x1b]99;i=flood:d=0:p=body;{chunk8k}\x07");
            p.feed(seq.as_bytes(), &mut path, t0);
        }
        p.feed(b"\x1b]99;i=flood:d=1:p=body;TAIL\x07", &mut path, t0);

        let notifs = p.drain_notifications();
        assert_eq!(notifs.len(), 1);
        assert_eq!(notifs[0].title, "BigTitle");
        assert!(
            notifs[0].title.chars().count() + notifs[0].body.chars().count()
                <= MAX_OSC99_TOTAL_CHARS,
            "cumulative title+body strictly capped at 64 KB"
        );
        assert!(!p.has_pending_osc99());

        // TTL expiry discards stale incomplete fragment
        p.feed(b"\x1b]99;i=stale:d=0:p=title;OldTitle\x07", &mut path, t0);
        assert!(p.has_pending_osc99());
        let t_later = t0 + Duration::from_secs(31);
        p.feed(b"\x1b]99;i=stale:d=1:p=body;FreshBody\x07", &mut path, t_later);
        let notifs2 = p.drain_notifications();
        assert_eq!(notifs2.len(), 1);
        assert_eq!(notifs2[0].title, "", "expired title discarded");
        assert_eq!(notifs2[0].body, "FreshBody");

        // Reset cleanup discards pending fragment
        p.feed(b"\x1b]99;i=r:d=0:p=title;Pending\x07", &mut path, t0);
        assert!(p.has_pending_osc99());
        p.reset_pending();
        assert!(!p.has_pending_osc99());

        // OSC 777 & OSC 9 (ignoring ConPTY progress 4;... and 9;...)
        p.feed(b"\x1b]777;notify;Build Done;All green\x1b\\", &mut path, t0);
        p.feed(b"\x1b]9;4;1;50\x07\x1b]9;9;C:\\Users\x07\x1b]9;Alert: Ready\x07", &mut path, t0);
        let notifs3 = p.drain_notifications();
        assert_eq!(notifs3.len(), 2);
        assert_eq!(notifs3[0], DesktopNotification { title: "Build Done".into(), body: "All green".into() });
        assert_eq!(notifs3[1], DesktopNotification { title: "Alert".into(), body: "Ready".into() });
    }
}
