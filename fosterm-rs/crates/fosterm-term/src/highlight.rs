//! Semantic output syntax highlighter for primary-screen terminal output
//! (IPv4, full & compressed IPv6, MAC addresses, log levels).

use regex::Regex;

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum HighlightKind {
    Error,
    Warn,
    Success,
    IpAddress,
    MacAddress,
}

impl HighlightKind {
    pub fn rgb(&self) -> [u8; 3] {
        match self {
            HighlightKind::Error => [244, 71, 71],
            HighlightKind::Warn => [229, 192, 123],
            HighlightKind::Success => [78, 201, 176],
            HighlightKind::IpAddress => [86, 156, 214],
            HighlightKind::MacAddress => [197, 134, 192],
        }
    }
}

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub struct HighlightSpan {
    pub char_start: usize,
    pub char_end: usize,
    pub kind: HighlightKind,
}

pub struct OutputHighlighter {
    rules: Vec<(Regex, HighlightKind)>,
}

impl Default for OutputHighlighter {
    fn default() -> Self {
        Self::new()
    }
}

impl OutputHighlighter {
    pub fn new() -> Self {
        let rules = vec![
            (
                Regex::new(r"\b(?:ERROR|FATAL|CRITICAL|FAILED|FAILURE|PANIC|EXCEPTION)\b")
                    .expect("error regex"),
                HighlightKind::Error,
            ),
            (
                Regex::new(r"\b(?:WARN|WARNING|DEPRECATED|TIMEOUT)\b").expect("warn regex"),
                HighlightKind::Warn,
            ),
            (
                Regex::new(r"\b(?:OK|SUCCESS|SUCCEEDED|CONNECTED|ONLINE|ACTIVE|PASSED)\b")
                    .expect("success regex"),
                HighlightKind::Success,
            ),
            (
                // MAC address supporting both `:` and `-` separators, including pure hex-letter MACs like `aa-bb-cc-dd-ee-ff`.
                Regex::new(r"(?i)\b(?:[0-9a-f]{2}[:-]){5}[0-9a-f]{2}\b").expect("mac regex"),
                HighlightKind::MacAddress,
            ),
            (
                // IPv4 with optional CIDR prefix.
                Regex::new(
                    r"\b(?:(?:25[0-5]|2[0-4]\d|1\d\d|[1-9]?\d)\.){3}(?:25[0-5]|2[0-4]\d|1\d\d|[1-9]?\d)(?:/(?:3[0-2]|[12]?\d))?\b",
                )
                .expect("ipv4 regex"),
                HighlightKind::IpAddress,
            ),
            (
                // Full 8-group IPv6 or compressed IPv6 (including `::` and `2001:db8::1`).
                Regex::new(
                    r"(?i)(?:(?:\b[0-9a-f]{1,4}:){7}[0-9a-f]{1,4}\b|\b(?:[0-9a-f]{1,4}:){1,7}:(?:[0-9a-f]{1,4}(?::[0-9a-f]{1,4})*)?\b|::(?:[0-9a-f]{1,4}(?::[0-9a-f]{1,4})*)?)",
                )
                .expect("ipv6 regex"),
                HighlightKind::IpAddress,
            ),
        ];
        Self { rules }
    }

    pub fn find_spans(&self, line: &str) -> Vec<HighlightSpan> {
        if line.trim().is_empty() {
            return Vec::new();
        }
        // Build byte-offset -> char-index lookup once per line.
        let mut byte_to_char = vec![0usize; line.len() + 1];
        for (ch_idx, (byte_idx, ch)) in line.char_indices().enumerate() {
            for b in byte_idx..(byte_idx + ch.len_utf8()) {
                byte_to_char[b] = ch_idx;
            }
            byte_to_char[byte_idx + ch.len_utf8()] = ch_idx + 1;
        }

        let mut spans = Vec::new();
        for (re, kind) in &self.rules {
            for m in re.find_iter(line) {
                let s = byte_to_char[m.start()];
                let e = byte_to_char[m.end()];
                if e > s {
                    spans.push(HighlightSpan {
                        char_start: s,
                        char_end: e,
                        kind: *kind,
                    });
                }
            }
        }
        spans
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn highlights_full_ipv6_compressed_ipv6_and_dash_mac() {
        let hl = OutputHighlighter::new();
        let s1 = hl.find_spans("addr 2001:0db8:0000:0000:0000:ff00:0042:8329 ok");
        assert!(s1.iter().any(|x| x.kind == HighlightKind::IpAddress));

        let s2 = hl.find_spans("any :: listen");
        assert!(s2.iter().any(|x| x.kind == HighlightKind::IpAddress));

        let s3 = hl.find_spans("mac aa-bb-cc-dd-ee-ff");
        assert!(s3.iter().any(|x| x.kind == HighlightKind::MacAddress));
    }
}
