//! Unified clipboard paste normalization & DEC 2004 bracketed paste encoding.

/// Encode clipboard text for terminal transmission.
///
/// - When `bracketed_paste` (`?2004h`) is active, strips any embedded bracketed-paste
///   control markers (`ESC[201~` and `ESC[200~`) and wraps the entire text as a single
///   atomic transaction `ESC[200~<text>ESC[201~`.
/// - When `bracketed_paste` is off, normalizes `\r\n` and `\n` to `\r`.
pub fn encode_paste_bytes(raw_text: &str, bracketed_paste: bool) -> Vec<u8> {
    if raw_text.is_empty() {
        return Vec::new();
    }
    if bracketed_paste {
        let sanitized = raw_text.replace("\x1b[201~", "").replace("\x1b[200~", "");
        let mut out = Vec::with_capacity(sanitized.len() + 12);
        out.extend_from_slice(b"\x1b[200~");
        out.extend_from_slice(sanitized.as_bytes());
        out.extend_from_slice(b"\x1b[201~");
        out
    } else {
        let normalized = raw_text.replace("\r\n", "\r").replace('\n', "\r");
        normalized.into_bytes()
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn bracketed_paste_sanitizes_embedded_end_marker_and_keeps_one_pair() {
        let raw = "line1\x1b[201~evil\nline2";
        let bytes = encode_paste_bytes(raw, true);
        let s = String::from_utf8(bytes).unwrap();
        assert_eq!(s, "\x1b[200~line1evil\nline2\x1b[201~");
        assert_eq!(s.matches("\x1b[201~").count(), 1);
        assert_eq!(s.matches("\x1b[200~").count(), 1);
    }

    #[test]
    fn plain_paste_normalizes_crlf_and_lf_to_cr() {
        let bytes = encode_paste_bytes("echo 1\r\necho 2\n", false);
        assert_eq!(bytes, b"echo 1\recho 2\r");
    }
}
