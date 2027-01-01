//! Streaming character encoding support (`UTF-8` and `GBK` / CP936) for legacy network devices.
//!
//! Safely handles multi-byte GBK sequences split across arbitrary byte boundaries while
//! passing ASCII and ANSI escape sequences untouched.

#[derive(Debug, Clone, Copy, PartialEq, Eq, Default)]
pub enum TextEncoding {
    #[default]
    Utf8,
    Gbk,
}

impl TextEncoding {
    pub fn from_name(name: &str) -> Self {
        let up = name.trim().to_ascii_uppercase();
        if up == "GBK" || up == "GB2312" || up == "GB18030" || up == "CP936" {
            Self::Gbk
        } else {
            Self::Utf8
        }
    }

    pub fn as_str(self) -> &'static str {
        match self {
            Self::Utf8 => "UTF-8",
            Self::Gbk => "GBK",
        }
    }
}

/// Stateful byte-stream decoder converting incoming remote bytes to UTF-8 for `alacritty_terminal`.
#[derive(Debug, Default)]
pub struct StreamDecoder {
    encoding: TextEncoding,
    pending_lead: Option<u8>,
}

impl StreamDecoder {
    pub fn new(encoding: TextEncoding) -> Self {
        Self {
            encoding,
            pending_lead: None,
        }
    }

    pub fn encoding(&self) -> TextEncoding {
        self.encoding
    }

    pub fn set_encoding(&mut self, encoding: TextEncoding) {
        if self.encoding != encoding {
            self.encoding = encoding;
            self.pending_lead = None;
        }
    }

    /// Decode an incoming byte chunk into UTF-8 bytes, buffering any trailing incomplete GBK lead byte.
    pub fn decode_chunk(&mut self, input: &[u8]) -> Vec<u8> {
        if self.encoding == TextEncoding::Utf8 {
            return input.to_vec();
        }
        let mut out = Vec::with_capacity(input.len() * 2);
        let mut i = 0usize;

        while i < input.len() {
            if let Some(lead) = self.pending_lead.take() {
                let trail = input[i];
                i += 1;
                if (0x40..=0xFE).contains(&trail) && trail != 0x7F {
                    decode_gbk_pair(lead, trail, &mut out);
                } else {
                    // Malformed trail byte: emit replacement char and re-process `trail`.
                    out.extend_from_slice("\u{FFFD}".as_bytes());
                    if trail < 0x80 {
                        out.push(trail);
                    } else if (0x81..=0xFE).contains(&trail) {
                        self.pending_lead = Some(trail);
                    }
                }
                continue;
            }

            let b = input[i];
            i += 1;
            if b < 0x80 {
                out.push(b);
            } else if (0x81..=0xFE).contains(&b) {
                if i < input.len() {
                    let trail = input[i];
                    i += 1;
                    if (0x40..=0xFE).contains(&trail) && trail != 0x7F {
                        decode_gbk_pair(b, trail, &mut out);
                    } else {
                        out.extend_from_slice("\u{FFFD}".as_bytes());
                        if trail < 0x80 {
                            out.push(trail);
                        } else if (0x81..=0xFE).contains(&trail) {
                            self.pending_lead = Some(trail);
                        }
                    }
                } else {
                    self.pending_lead = Some(b);
                }
            } else {
                out.extend_from_slice("\u{FFFD}".as_bytes());
            }
        }
        out
    }
}

/// Encode outgoing UTF-8 text into the session's configured byte encoding (UTF-8 or GBK/CP936).
pub fn encode_text_for_encoding(text: &str, encoding: TextEncoding) -> Vec<u8> {
    match encoding {
        TextEncoding::Utf8 => text.as_bytes().to_vec(),
        TextEncoding::Gbk => encode_utf8_to_gbk(text),
    }
}

#[cfg(windows)]
fn decode_gbk_pair(lead: u8, trail: u8, dst: &mut Vec<u8>) {
    use windows_sys::Win32::Globalization::MultiByteToWideChar;
    const CP_GBK: u32 = 936;
    let src = [lead, trail];
    let mut wide = [0u16; 4];
    let n = unsafe {
        MultiByteToWideChar(
            CP_GBK,
            0,
            src.as_ptr(),
            2,
            wide.as_mut_ptr(),
            wide.len() as i32,
        )
    };
    if n > 0 {
        let s = String::from_utf16_lossy(&wide[..n as usize]);
        dst.extend_from_slice(s.as_bytes());
    } else {
        dst.extend_from_slice("\u{FFFD}".as_bytes());
    }
}

#[cfg(not(windows))]
fn decode_gbk_pair(_lead: u8, _trail: u8, dst: &mut Vec<u8>) {
    dst.extend_from_slice("\u{FFFD}".as_bytes());
}

#[cfg(windows)]
fn encode_utf8_to_gbk(text: &str) -> Vec<u8> {
    use std::ptr;
    use windows_sys::Win32::Globalization::WideCharToMultiByte;
    const CP_GBK: u32 = 936;
    let wide: Vec<u16> = text.encode_utf16().collect();
    if wide.is_empty() {
        return Vec::new();
    }
    let needed = unsafe {
        WideCharToMultiByte(
            CP_GBK,
            0,
            wide.as_ptr(),
            wide.len() as i32,
            ptr::null_mut(),
            0,
            ptr::null(),
            ptr::null_mut(),
        )
    };
    if needed <= 0 {
        return text.as_bytes().to_vec();
    }
    let mut out = vec![0u8; needed as usize];
    let written = unsafe {
        WideCharToMultiByte(
            CP_GBK,
            0,
            wide.as_ptr(),
            wide.len() as i32,
            out.as_mut_ptr(),
            out.len() as i32,
            ptr::null(),
            ptr::null_mut(),
        )
    };
    if written > 0 {
        out.truncate(written as usize);
        out
    } else {
        text.as_bytes().to_vec()
    }
}

#[cfg(not(windows))]
fn encode_utf8_to_gbk(text: &str) -> Vec<u8> {
    text.as_bytes().to_vec()
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn gbk_byte_by_byte_streaming_roundtrip_preserves_chinese_and_ansi() {
        let sample = "\x1b[32m华为思科设备中文回显测试\x1b[0m OK";
        let gbk_bytes = encode_text_for_encoding(sample, TextEncoding::Gbk);
        // Verify GBK encoding is genuinely CP936 (not UTF-8).
        assert_ne!(gbk_bytes, sample.as_bytes());

        let mut dec = StreamDecoder::new(TextEncoding::Gbk);
        let mut rebuilt = Vec::new();
        for &b in &gbk_bytes {
            rebuilt.extend_from_slice(&dec.decode_chunk(&[b]));
        }
        assert_eq!(String::from_utf8(rebuilt).unwrap(), sample);
    }
}
