//! Quick command escape and delay-step parser.
//!
//! Supports:
//! - Standard line-oriented commands with `@delay <seconds>` directives
//! - Basic escape sequences (`\r`, `\n`, `\t`, `\\`)
//! - SecureCRT button-bar escape sequences (`\r`, `\n`, `\t`, `\p` = 1s pause,
//!   `\b`, `\e`, `\v`, `\\`, octal `\nnn`) without double-CR regressions.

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
    if escape_mode == EscapeMode::SecureCrt {
        return parse_securecrt_steps(raw, auto_enter);
    }

    let normalized = raw.replace("\r\n", "\n").replace('\r', "\n");
    let lines: Vec<&str> = normalized.split('\n').collect();

    // Determine which lines are actual command lines vs `@delay` directives vs trailing empty line.
    let mut effective_end = lines.len();
    while effective_end > 1 && lines[effective_end - 1].is_empty() {
        effective_end -= 1;
    }

    let mut steps: Vec<QuickCommandStep> = Vec::new();
    let mut pending_delay_ms: u64 = 0;

    // Collect indices of non-directive lines to know which one is the last command line.
    let mut cmd_indices = Vec::new();
    for (idx, line) in lines[..effective_end].iter().enumerate() {
        if parse_delay_directive(line).is_none() {
            cmd_indices.push(idx);
        }
    }
    let last_cmd_idx = cmd_indices.last().copied();

    for (idx, line) in lines[..effective_end].iter().enumerate() {
        if let Some(delay_ms) = parse_delay_directive(line) {
            pending_delay_ms = pending_delay_ms.saturating_add(delay_ms);
            continue;
        }

        let mut bytes = if escape_mode == EscapeMode::Standard {
            decode_standard_escapes(line)
        } else {
            line.as_bytes().to_vec()
        };

        let is_last_cmd = Some(idx) == last_cmd_idx;
        let has_more_cmd_lines = cmd_indices.iter().any(|&ci| ci > idx);
        let already_ends_with_cr = bytes.ends_with(b"\r") || bytes.ends_with(b"\n");

        if has_more_cmd_lines {
            // Multi-line command: separate consecutive command lines with CR unless already terminated.
            if !already_ends_with_cr {
                bytes.push(b'\r');
            }
        } else if is_last_cmd && auto_enter && !already_ends_with_cr {
            bytes.push(b'\r');
        }

        if !bytes.is_empty() || pending_delay_ms > 0 {
            if !bytes.is_empty() {
                steps.push(QuickCommandStep {
                    delay_ms: pending_delay_ms,
                    payload: bytes,
                });
                pending_delay_ms = 0;
            }
        }
    }

    if pending_delay_ms > 0 && !steps.is_empty() {
        steps.push(QuickCommandStep {
            delay_ms: pending_delay_ms,
            payload: Vec::new(),
        });
    }

    steps
}

fn parse_delay_directive(line: &str) -> Option<u64> {
    let trimmed = line.trim();
    let rest = trimmed
        .strip_prefix("@delay ")
        .or_else(|| trimmed.strip_prefix("@DELAY "))?;
    let secs: f64 = rest.trim().parse().ok()?;
    if secs.is_finite() && secs >= 0.0 {
        Some((secs * 1000.0).round() as u64)
    } else {
        None
    }
}

fn decode_standard_escapes(input: &str) -> Vec<u8> {
    let mut out = Vec::with_capacity(input.len());
    let mut chars = input.chars().peekable();
    while let Some(c) = chars.next() {
        if c == '\\' {
            match chars.peek().copied() {
                Some('r') => {
                    chars.next();
                    out.push(b'\r');
                }
                Some('n') => {
                    chars.next();
                    out.push(b'\n');
                }
                Some('t') => {
                    chars.next();
                    out.push(b'\t');
                }
                Some('\\') => {
                    chars.next();
                    out.push(b'\\');
                }
                _ => out.push(b'\\'),
            }
        } else {
            let mut buf = [0u8; 4];
            out.extend_from_slice(c.encode_utf8(&mut buf).as_bytes());
        }
    }
    out
}

fn parse_securecrt_steps(raw: &str, auto_enter: bool) -> Vec<QuickCommandStep> {
    let mut steps: Vec<QuickCommandStep> = Vec::new();
    let mut current: Vec<u8> = Vec::new();
    let mut pending_delay_ms: u64 = 0;
    let mut ended_with_explicit_enter = false;

    let chars: Vec<char> = raw.chars().collect();
    let mut i = 0;
    while i < chars.len() {
        let c = chars[i];
        if c == '\\' && i + 1 < chars.len() {
            let next = chars[i + 1];
            match next {
                'p' => {
                    // Flush bytes accumulated before the pause.
                    if !current.is_empty() {
                        steps.push(QuickCommandStep {
                            delay_ms: pending_delay_ms,
                            payload: std::mem::take(&mut current),
                        });
                        pending_delay_ms = 0;
                    }
                    pending_delay_ms = pending_delay_ms.saturating_add(1000);
                    ended_with_explicit_enter = false;
                    i += 2;
                    continue;
                }
                'r' | 'n' => {
                    current.push(b'\r');
                    ended_with_explicit_enter = true;
                    i += 2;
                    continue;
                }
                't' => {
                    current.push(b'\t');
                    ended_with_explicit_enter = false;
                    i += 2;
                    continue;
                }
                'b' => {
                    current.push(0x08);
                    ended_with_explicit_enter = false;
                    i += 2;
                    continue;
                }
                'e' => {
                    current.push(0x1b);
                    ended_with_explicit_enter = false;
                    i += 2;
                    continue;
                }
                'v' => {
                    // SecureCRT `\v` is paste-clipboard placeholder; leave literal if unused.
                    i += 2;
                    continue;
                }
                '\\' => {
                    current.push(b'\\');
                    ended_with_explicit_enter = false;
                    i += 2;
                    continue;
                }
                d if ('0'..='7').contains(&d) => {
                    // Up to 3 octal digits.
                    let mut val: u32 = 0;
                    let mut count = 0;
                    let mut j = i + 1;
                    while j < chars.len() && count < 3 && ('0'..='7').contains(&chars[j]) {
                        val = val * 8 + (chars[j] as u32 - '0' as u32);
                        j += 1;
                        count += 1;
                    }
                    current.push((val & 0xFF) as u8);
                    ended_with_explicit_enter = (val & 0xFF) == b'\r' as u32;
                    i = j;
                    continue;
                }
                _ => {
                    // Preserve unknown escape verbatim.
                    current.push(b'\\');
                    let mut buf = [0u8; 4];
                    current.extend_from_slice(next.encode_utf8(&mut buf).as_bytes());
                    ended_with_explicit_enter = false;
                    i += 2;
                    continue;
                }
            }
        }

        if c == '\r' || c == '\n' {
            if c == '\r' && i + 1 < chars.len() && chars[i + 1] == '\n' {
                i += 1;
            }
            current.push(b'\r');
            ended_with_explicit_enter = true;
            i += 1;
            continue;
        }

        let mut buf = [0u8; 4];
        current.extend_from_slice(c.encode_utf8(&mut buf).as_bytes());
        ended_with_explicit_enter = false;
        i += 1;
    }

    if auto_enter && !ended_with_explicit_enter && (!current.is_empty() || pending_delay_ms > 0) {
        current.push(b'\r');
    }

    if !current.is_empty() {
        steps.push(QuickCommandStep {
            delay_ms: pending_delay_ms,
            payload: current,
        });
    }

    steps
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
    }

    #[test]
    fn standard_delay_directive_respects_auto_enter_off() {
        let steps = parse_quick_command_steps("pwd\n@delay 2", false, EscapeMode::Standard);
        assert_eq!(steps[0].payload, b"pwd".to_vec());
        assert_eq!(steps[1].delay_ms, 2000);
        assert!(steps[1].payload.is_empty());
    }

    #[test]
    fn standard_mode_does_not_corrupt_windows_paths() {
        let steps = parse_quick_command_steps(r"type C:\projects\bin", false, EscapeMode::Standard);
        assert_eq!(steps[0].payload, br"type C:\projects\bin".to_vec());
    }
}
