//! Quick command escape and delay-step parser.
//!
//! Aligned with C++ `CrtButtonBarParser::buildCommandSteps`:
//! - Standalone delay directives: `@delay <n>[s|ms]`, `@sleep <n>`, `@wait(<n>)`
//! - Inline delay prefixes: `@delay(<n>[s|ms]) cmd`, `@sleep(<n>) cmd`, `@wait(<n>) cmd`
//! - Standard escapes (`EscapeMode::Standard`): `\\`, `\r`, `\r\n`, `\n`, `\t`, `\e`, `\xHH`
//!   (leaves Windows paths like `C:\projects\bin` and `\123` untouched)
//! - SecureCRT escapes (`EscapeMode::SecureCrt`): all standard escapes PLUS `\p` (1s pause),
//!   `\b` (`0x08`), and octal `\nnn` (1..3 octal digits) without double-CR regressions.

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum EscapeMode {
    None,
    Standard,
    SecureCrt,
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct QuickCommandStep {
    /// Delay in milliseconds to wait BEFORE sending `payload`.
    pub delay_ms: u64,
    /// Raw bytes to send to the terminal transport.
    pub payload: Vec<u8>,
}

/// Parse a quick command string into ordered `(delay_ms, payload)` execution steps.
pub fn parse_quick_command_steps(
    raw: &str,
    auto_enter: bool,
    escape_mode: EscapeMode,
) -> Vec<QuickCommandStep> {
    let parse_escapes = escape_mode != EscapeMode::None;
    let crt_escapes = escape_mode == EscapeMode::SecureCrt;

    let normalized = raw.replace("\r\n", "\n").replace('\r', "\n");
    let lines: Vec<&str> = normalized.split('\n').collect();

    struct PendingCmdLine<'a> {
        delay_ms: u64,
        text: &'a str,
    }

    let mut cmd_lines: Vec<PendingCmdLine<'_>> = Vec::new();
    let mut pending_delay_ms: u64 = 0;

    for &raw_line in &lines {
        if let Some(ms) = match_standalone_delay_line(raw_line) {
            pending_delay_ms = pending_delay_ms.saturating_add(ms);
            continue;
        }
        if let Some((ms, rem)) = match_inline_delay_prefix(raw_line) {
            pending_delay_ms = pending_delay_ms.saturating_add(ms);
            cmd_lines.push(PendingCmdLine {
                delay_ms: pending_delay_ms,
                text: rem,
            });
            pending_delay_ms = 0;
            continue;
        }
        cmd_lines.push(PendingCmdLine {
            delay_ms: pending_delay_ms,
            text: raw_line,
        });
        pending_delay_ms = 0;
    }

    // When command ends with a trailing newline ("pwd\n") and auto_enter is on,
    // do not append a second redundant Enter.
    if auto_enter
        && cmd_lines.len() > 1
        && cmd_lines.last().map(|l| l.text.is_empty() && l.delay_ms == 0).unwrap_or(false)
    {
        cmd_lines.pop();
    }

    let mut steps: Vec<QuickCommandStep> = Vec::new();
    let mut append_step = |delay_ms: u64, payload: Vec<u8>| {
        if payload.is_empty() {
            return;
        }
        if delay_ms == 0 {
            if let Some(last) = steps.last_mut() {
                last.payload.extend_from_slice(&payload);
                return;
            }
        }
        steps.push(QuickCommandStep { delay_ms, payload });
    };

    let mut carry_delay_ms: u64 = 0;
    let total = cmd_lines.len();
    for (idx, pl) in cmd_lines.iter().enumerate() {
        let is_last = idx + 1 == total;
        let need_cr = !is_last || auto_enter;
        carry_delay_ms = carry_delay_ms.saturating_add(pl.delay_ms);

        let parsed = parse_line_segments(pl.text, parse_escapes, crt_escapes);
        if parsed.segments.is_empty() {
            carry_delay_ms = carry_delay_ms.saturating_add(parsed.trailing_delay_ms);
            if need_cr {
                append_step(carry_delay_ms, vec![b'\r']);
                carry_delay_ms = 0;
            }
            continue;
        }

        let seg_count = parsed.segments.len();
        for (s_idx, seg) in parsed.segments.into_iter().enumerate() {
            let is_last_seg = s_idx + 1 == seg_count;
            let d = if s_idx == 0 {
                let combined = carry_delay_ms.saturating_add(seg.delay_ms);
                carry_delay_ms = 0;
                combined
            } else {
                seg.delay_ms
            };
            let mut payload = seg.payload;
            if is_last_seg
                && parsed.trailing_delay_ms == 0
                && need_cr
                && !payload.ends_with(b"\r")
            {
                payload.push(b'\r');
            }
            append_step(d, payload);
        }

        if parsed.trailing_delay_ms > 0 {
            carry_delay_ms = carry_delay_ms.saturating_add(parsed.trailing_delay_ms);
            if need_cr {
                append_step(carry_delay_ms, vec![b'\r']);
                carry_delay_ms = 0;
            }
        }
    }

    steps
}

fn parse_delay_token_ms(num_str: &str, unit_str: &str) -> Option<u64> {
    let val: f64 = num_str.trim().parse().ok()?;
    if !val.is_finite() || val <= 0.0 {
        return Some(0);
    }
    if unit_str.eq_ignore_ascii_case("ms") {
        Some(val.round() as u64)
    } else if unit_str.is_empty() || unit_str.eq_ignore_ascii_case("s") {
        Some((val * 1000.0).round() as u64)
    } else {
        None
    }
}

fn strip_delay_keyword(s: &str) -> Option<&str> {
    let trimmed = s.trim_start();
    let after_at = trimmed.strip_prefix('@')?;
    for kw in ["delay", "sleep", "wait"] {
        if after_at.len() >= kw.len() && after_at[..kw.len()].eq_ignore_ascii_case(kw) {
            let rest = &after_at[kw.len()..];
            if rest.is_empty()
                || rest.starts_with('(')
                || rest.starts_with(char::is_whitespace)
            {
                return Some(rest);
            }
        }
    }
    None
}

fn parse_num_and_unit(s: &str) -> Option<u64> {
    let s = s.trim();
    if s.is_empty() {
        return None;
    }
    let bytes = s.as_bytes();
    let mut i = 0;
    let mut seen_digit = false;
    let mut seen_dot = false;
    while i < bytes.len() {
        let b = bytes[i];
        if b.is_ascii_digit() {
            seen_digit = true;
            i += 1;
        } else if b == b'.' && !seen_dot {
            seen_dot = true;
            i += 1;
        } else {
            break;
        }
    }
    if !seen_digit {
        return None;
    }
    let num_part = &s[..i];
    let unit_part = s[i..].trim();
    parse_delay_token_ms(num_part, unit_part)
}

fn match_standalone_delay_line(line: &str) -> Option<u64> {
    let rest = strip_delay_keyword(line)?.trim();
    if let Some(inner) = rest.strip_prefix('(') {
        let (inside, after) = inner.split_once(')')?;
        if !after.trim().is_empty() {
            return None;
        }
        parse_num_and_unit(inside)
    } else {
        parse_num_and_unit(rest)
    }
}

fn match_inline_delay_prefix(line: &str) -> Option<(u64, &str)> {
    let rest = strip_delay_keyword(line)?.trim_start();
    let inner = rest.strip_prefix('(')?;
    let (inside, after) = inner.split_once(')')?;
    let ms = parse_num_and_unit(inside)?;
    Some((ms, after.trim_start()))
}

struct EscapedLineSegments {
    segments: Vec<QuickCommandStep>,
    trailing_delay_ms: u64,
}

fn parse_line_segments(line: &str, parse_escapes: bool, crt_escapes: bool) -> EscapedLineSegments {
    let mut res = EscapedLineSegments {
        segments: Vec::new(),
        trailing_delay_ms: 0,
    };
    if !parse_escapes {
        if !line.is_empty() {
            res.segments.push(QuickCommandStep {
                delay_ms: 0,
                payload: line.as_bytes().to_vec(),
            });
        }
        return res;
    }

    let utf8 = line.as_bytes();
    let n = utf8.len();
    let mut cur: Vec<u8> = Vec::with_capacity(n);
    let mut pending_delay_ms: u64 = 0;
    let mut i = 0;

    while i < n {
        let c = utf8[i];
        if c == b'\\' && i + 1 < n {
            let next = utf8[i + 1];
            match next {
                b'\\' => {
                    cur.push(b'\\');
                    i += 2;
                    continue;
                }
                b'p' if crt_escapes => {
                    if !cur.is_empty() {
                        res.segments.push(QuickCommandStep {
                            delay_ms: pending_delay_ms,
                            payload: std::mem::take(&mut cur),
                        });
                        pending_delay_ms = 0;
                    }
                    pending_delay_ms = pending_delay_ms.saturating_add(1000);
                    i += 2;
                    continue;
                }
                b'r' => {
                    if i + 3 < n && utf8[i + 2] == b'\\' && utf8[i + 3] == b'n' {
                        i += 4;
                    } else {
                        i += 2;
                    }
                    cur.push(b'\r');
                    continue;
                }
                b'n' => {
                    cur.push(b'\r');
                    i += 2;
                    continue;
                }
                b't' => {
                    cur.push(b'\t');
                    i += 2;
                    continue;
                }
                b'e' => {
                    cur.push(0x1b);
                    i += 2;
                    continue;
                }
                b'b' if crt_escapes => {
                    cur.push(0x08);
                    i += 2;
                    continue;
                }
                b'x' if i + 3 < n => {
                    let h1 = utf8[i + 2];
                    let h2 = utf8[i + 3];
                    if h1.is_ascii_hexdigit() && h2.is_ascii_hexdigit() {
                        if let Ok(hex_str) = std::str::from_utf8(&utf8[i + 2..i + 4]) {
                            if let Ok(val) = u8::from_str_radix(hex_str, 16) {
                                cur.push(val);
                                i += 4;
                                continue;
                            }
                        }
                    }
                }
                d if crt_escapes && (b'0'..=b'7').contains(&d) => {
                    let mut len = 1usize;
                    if i + 2 < n && (b'0'..=b'7').contains(&utf8[i + 2]) {
                        len = 2;
                        if i + 3 < n && (b'0'..=b'7').contains(&utf8[i + 3]) {
                            len = 3;
                        }
                    }
                    if let Ok(oct_str) = std::str::from_utf8(&utf8[i + 1..i + 1 + len]) {
                        if let Ok(val) = u32::from_str_radix(oct_str, 8) {
                            if val <= 255 {
                                cur.push(val as u8);
                                i += 1 + len;
                                continue;
                            }
                        }
                    }
                }
                _ => {}
            }
        }
        cur.push(c);
        i += 1;
    }

    if !cur.is_empty() {
        res.segments.push(QuickCommandStep {
            delay_ms: pending_delay_ms,
            payload: cur,
        });
        pending_delay_ms = 0;
    }
    res.trailing_delay_ms = pending_delay_ms;
    res
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn securecrt_pause_before_cr_does_not_double_cr() {
        let steps = parse_quick_command_steps(r"y\p\r", true, EscapeMode::SecureCrt);
        assert_eq!(steps.len(), 2);
        assert_eq!(steps[0], QuickCommandStep { delay_ms: 0, payload: b"y".to_vec() });
        assert_eq!(steps[1], QuickCommandStep { delay_ms: 1000, payload: b"\r".to_vec() });

        let steps2 = parse_quick_command_steps(r"y\p\p\r", true, EscapeMode::SecureCrt);
        assert_eq!(steps2.len(), 2);
        assert_eq!(steps2[1], QuickCommandStep { delay_ms: 2000, payload: b"\r".to_vec() });

        let steps3 = parse_quick_command_steps(r"y\p\r\r", true, EscapeMode::SecureCrt);
        assert_eq!(steps3[1].payload, b"\r\r".to_vec());

        // Converted SecureCRT inline pause with auto_enter=true -> exact single CR
        let steps4 = parse_quick_command_steps(r"y\p", true, EscapeMode::SecureCrt);
        assert_eq!(steps4.len(), 2);
        assert_eq!(steps4[0], QuickCommandStep { delay_ms: 0, payload: b"y".to_vec() });
        assert_eq!(steps4[1], QuickCommandStep { delay_ms: 1000, payload: b"\r".to_vec() });
    }

    #[test]
    fn standard_delay_directive_respects_auto_enter_off() {
        let steps = parse_quick_command_steps("pwd\n@delay 2", false, EscapeMode::Standard);
        assert_eq!(steps.len(), 1);
        assert_eq!(steps[0].delay_ms, 0);
        assert_eq!(steps[0].payload, b"pwd".to_vec());

        // Trailing newline with auto_enter=true does NOT double CR
        let s_nl = parse_quick_command_steps("pwd\n", true, EscapeMode::Standard);
        assert_eq!(s_nl.len(), 1);
        assert_eq!(s_nl[0].payload, b"pwd\r".to_vec());

        // Inline delay prefix & ms unit
        let s_inline = parse_quick_command_steps("a\n@delay(500ms) b", true, EscapeMode::Standard);
        assert_eq!(s_inline.len(), 2);
        assert_eq!(s_inline[0], QuickCommandStep { delay_ms: 0, payload: b"a\r".to_vec() });
        assert_eq!(s_inline[1], QuickCommandStep { delay_ms: 500, payload: b"b\r".to_vec() });
    }

    #[test]
    fn standard_mode_does_not_corrupt_windows_paths() {
        let steps = parse_quick_command_steps(r"type C:\projects\bin", true, EscapeMode::Standard);
        assert_eq!(steps.len(), 1);
        assert_eq!(steps[0].payload, b"type C:\\projects\\bin\r".to_vec());

        let oct = parse_quick_command_steps(r"show \123", true, EscapeMode::Standard);
        assert_eq!(oct.len(), 1);
        assert_eq!(oct[0].payload, b"show \\123\r".to_vec());
    }

    #[test]
    fn securecrt_delay_lines_and_hex_escapes() {
        let steps = parse_quick_command_steps(
            "conf t\n@delay 2\ninterface g0/0\n@delay 1\nsh run",
            true,
            EscapeMode::SecureCrt,
        );
        assert_eq!(steps.len(), 3);
        assert_eq!(steps[0], QuickCommandStep { delay_ms: 0, payload: b"conf t\r".to_vec() });
        assert_eq!(steps[1], QuickCommandStep { delay_ms: 2000, payload: b"interface g0/0\r".to_vec() });
        assert_eq!(steps[2], QuickCommandStep { delay_ms: 1000, payload: b"sh run\r".to_vec() });

        let ctrl_c = parse_quick_command_steps(r"\x03", false, EscapeMode::SecureCrt);
        assert_eq!(ctrl_c.len(), 1);
        assert_eq!(ctrl_c[0].payload, vec![0x03]);
    }
}
