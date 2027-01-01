//! SecureCRT session importer (`.ini` directory + `<VanDyke>` `.xml` export)
//! and SecureCRT ButtonBar (`ButtonBarV4.ini` / `ButtonBarV5.ini`) importer.
//!
//! Aligned with C++ `SecureCRTSessionParser` and `CrtButtonBarParser`:
//! - Protocols: SSH / SSH2 / SSH1 (with `[SSH2] Port` > `[SSH1] Port` > `Port` priority),
//!   Telnet / Telnet/SSL, RLogin, RDP, Serial (baud/data/parity/stop/RTS-CTS/XON-XOFF)
//! - Multi-level nested folder groups, filename dots preserved, duplicate leaf disambiguation
//! - Multi-line `Description` (`Z:"Description"` / `<multisz name="Description">`),
//!   `Character Encoding`, and `Emulation` -> `$TERM` (case preserved for custom names)
//! - Never imports encrypted `Password` / `Password V2`
//! - ButtonBarV4/V5 `Z:"Group"=hex` + indented `SEND`/`SEND_STRING` CSV with `\,`/`\\` unescaping,
//!   `\r`/`\n`/`\p`/`\e`/`\b`/`\003` conversion to `@delay` & escapes, hex colors, and
//!   UTF-8 BOM / UTF-16 BOM / GB18030 auto-decoding.

use crate::legacy::{LegacyImportPreview, UnsupportedLegacyItem};
use crate::ImportError;
use fosterm_core::{
    map_external_term_type, Protocol, QuickCommand, SerialFlowControl, SerialParity, SessionConfig,
};
use std::collections::{HashMap, HashSet};
use std::path::{Path, PathBuf};

#[derive(Debug, Clone, Default)]
pub struct SecureCrtParseResult {
    pub sessions: Vec<SessionConfig>,
    pub skipped_items: Vec<UnsupportedLegacyItem>,
    pub files_scanned: usize,
    pub skipped_local_or_unsupported: usize,
    pub skipped_invalid: usize,
    pub warnings: Vec<String>,
}

impl SecureCrtParseResult {
    pub fn to_import_preview(&self, source_label: impl Into<String>) -> LegacyImportPreview {
        LegacyImportPreview {
            sessions: self.sessions.clone(),
            parsed_count: self.sessions.len(),
            unsupported_items: Vec::new(),
            skipped_items: self.skipped_items.clone(),
            credentials_needing_reentry: Vec::new(),
            source_label: source_label.into(),
            warnings: self.warnings.clone(),
        }
    }
}

#[derive(Debug, Clone, Default)]
pub struct CrtButtonBarParseResult {
    pub buttons: Vec<QuickCommand>,
    pub groups: Vec<String>,
    pub skipped_non_send: usize,
    pub skipped_empty: usize,
    pub warnings: Vec<String>,
}

/// Decode raw INI / `.xsh` / `.ini` bytes supporting UTF-8 BOM, UTF-16LE/BE BOM,
/// strict UTF-8, and Windows GB18030/GBK fallback.
pub fn decode_legacy_text_bytes(raw: &[u8]) -> String {
    if raw.is_empty() {
        return String::new();
    }
    if raw.len() >= 3 && raw[0] == 0xEF && raw[1] == 0xBB && raw[2] == 0xBF {
        return String::from_utf8_lossy(&raw[3..]).into_owned();
    }
    if raw.len() >= 2 && raw[0] == 0xFF && raw[1] == 0xFE {
        let units: Vec<u16> = raw[2..]
            .chunks_exact(2)
            .map(|c| u16::from_le_bytes([c[0], c[1]]))
            .collect();
        return String::from_utf16_lossy(&units);
    }
    if raw.len() >= 2 && raw[0] == 0xFE && raw[1] == 0xFF {
        let units: Vec<u16> = raw[2..]
            .chunks_exact(2)
            .map(|c| u16::from_be_bytes([c[0], c[1]]))
            .collect();
        return String::from_utf16_lossy(&units);
    }
    if let Ok(utf8) = std::str::from_utf8(raw) {
        return utf8.to_string();
    }
    #[cfg(windows)]
    if let Some(decoded) = decode_windows_gb18030(raw) {
        return decoded;
    }
    String::from_utf8_lossy(raw).into_owned()
}

#[cfg(windows)]
fn decode_windows_gb18030(raw: &[u8]) -> Option<String> {
    #[link(name = "kernel32")]
    extern "system" {
        fn MultiByteToWideChar(
            code_page: u32,
            dw_flags: u32,
            lp_multi_byte_str: *const u8,
            cb_multi_byte: i32,
            lp_wide_char_str: *mut u16,
            cch_wide_char: i32,
        ) -> i32;
    }
    if raw.len() > i32::MAX as usize {
        return None;
    }
    for cp in [54936u32, 936u32] {
        let needed = unsafe {
            MultiByteToWideChar(cp, 0, raw.as_ptr(), raw.len() as i32, std::ptr::null_mut(), 0)
        };
        if needed <= 0 {
            continue;
        }
        let mut buf = vec![0u16; needed as usize];
        let written = unsafe {
            MultiByteToWideChar(cp, 0, raw.as_ptr(), raw.len() as i32, buf.as_mut_ptr(), needed)
        };
        if written > 0 {
            buf.truncate(written as usize);
            return Some(String::from_utf16_lossy(&buf));
        }
    }
    None
}

// ============================================================================
// SecureCRT Sessions (.ini directory + .xml export)
// ============================================================================

#[derive(Default)]
struct RawSessionFields {
    strings: HashMap<String, String>,
    dwords: HashMap<String, u32>,
    description_lines: Vec<String>,
}

impl RawSessionFields {
    fn first_string(&self, keys: &[&str]) -> String {
        for &k in keys {
            if let Some(v) = self.strings.get(k) {
                let t = v.trim();
                if !t.is_empty() {
                    return t.to_string();
                }
            }
        }
        String::new()
    }

    fn first_dword(&self, keys: &[&str]) -> Option<u32> {
        for &k in keys {
            if let Some(&v) = self.dwords.get(k) {
                return Some(v);
            }
        }
        None
    }
}

enum BuildOutcome {
    Ok(SessionConfig),
    SkipUnsupported(String),
    SkipInvalid(String),
}

fn normalize_group(raw: &str) -> String {
    let mut g = raw.trim().replace(['\\', '>'], "/");
    while g.contains("//") {
        g = g.replace("//", "/");
    }
    let g = g.trim_matches('/').trim();
    if g.is_empty() {
        return "Default".to_string();
    }
    let truncated: String = g.chars().take(100).collect();
    let trimmed = truncated.trim();
    if trimmed.is_empty() {
        "Default".to_string()
    } else {
        trimmed.to_string()
    }
}

fn make_unique_name(base: &str, used: &mut HashSet<String>) -> String {
    let clean = base.trim().to_string();
    if used.insert(clean.clone()) {
        return clean;
    }
    for n in 2..100_000 {
        let cand = format!("{clean} ({n})");
        if used.insert(cand.clone()) {
            return cand;
        }
    }
    clean
}

fn is_metadata_or_default_name(name: &str) -> bool {
    name.eq_ignore_ascii_case("Default") || name.eq_ignore_ascii_case("__FolderData__")
}

fn map_crt_parity(code: u32, raw_text: &str) -> SerialParity {
    match raw_text.trim().to_ascii_lowercase().as_str() {
        "none" => return SerialParity::None,
        "odd" => return SerialParity::Odd,
        "even" => return SerialParity::Even,
        _ => {}
    }
    match code {
        1 => SerialParity::Odd,
        2 => SerialParity::Even,
        _ => SerialParity::None,
    }
}

fn map_crt_stop_bits(code: u32, raw_text: &str) -> u8 {
    if raw_text.trim() == "2" {
        return 2;
    }
    match code {
        2 => 2,
        _ => 1,
    }
}

fn build_session_from_fields(
    fields: &RawSessionFields,
    raw_name: &str,
    raw_group: &str,
    used_names: &mut HashSet<String>,
) -> BuildOutcome {
    let proto_raw = fields.first_string(&["Protocol Name"]);
    if proto_raw.is_empty() {
        return BuildOutcome::SkipUnsupported("未指定协议".to_string());
    }
    let proto = proto_raw.to_ascii_lowercase();

    let mut cfg = match proto.as_str() {
        "ssh2" | "ssh1" | "ssh" => {
            let port_keys: &[&str] = if proto == "ssh1" {
                &["[SSH1] Port", "[SSH2] Port", "Port"]
            } else {
                &["[SSH2] Port", "[SSH1] Port", "Port"]
            };
            let port = fields
                .first_dword(port_keys)
                .filter(|&p| (1..=65535).contains(&p))
                .map(|p| p as u16)
                .unwrap_or(22);
            let host = fields.first_string(&["Hostname", "[SSH2] Hostname", "[SSH1] Hostname"]);
            let user = fields.first_string(&["Username", "[SSH2] Username", "[SSH1] Username"]);
            if host.is_empty() {
                return BuildOutcome::SkipInvalid("SSH 主机地址为空".to_string());
            }
            SessionConfig::new_ssh("", host, port, user)
        }
        "telnet" | "telnet/ssl" => {
            let port = fields
                .first_dword(&["[Telnet] Port", "[Telnet/SSL] Port", "Port"])
                .filter(|&p| (1..=65535).contains(&p))
                .map(|p| p as u16)
                .unwrap_or(23);
            let host = fields.first_string(&["Hostname"]);
            let user = fields.first_string(&["Username"]);
            if host.is_empty() {
                return BuildOutcome::SkipInvalid("Telnet 主机地址为空".to_string());
            }
            let mut s = SessionConfig::new_telnet("", host, port);
            s.username = user;
            s
        }
        "rlogin" => {
            let port = fields
                .first_dword(&["[RLogin] Port", "Port"])
                .filter(|&p| (1..=65535).contains(&p))
                .map(|p| p as u16)
                .unwrap_or(513);
            let host = fields.first_string(&["Hostname"]);
            let user = fields.first_string(&["Username"]);
            if host.is_empty() {
                return BuildOutcome::SkipInvalid("RLogin 主机地址为空".to_string());
            }
            SessionConfig::new_rlogin("", host, port, user)
        }
        "rdp" => {
            let port = fields
                .first_dword(&["[RDP] Port", "Port"])
                .filter(|&p| (1..=65535).contains(&p))
                .map(|p| p as u16)
                .unwrap_or(3389);
            let host = fields.first_string(&["Hostname"]);
            let user = fields.first_string(&["Username"]);
            if host.is_empty() {
                return BuildOutcome::SkipInvalid("RDP 主机地址为空".to_string());
            }
            SessionConfig::new_rdp("", host, port, user)
        }
        "serial" => {
            let com_port = fields.first_string(&["Com Port", "Serial Port", "Hostname"]);
            if com_port.is_empty() {
                return BuildOutcome::SkipInvalid("串口名称为空".to_string());
            }
            let baud = fields
                .first_dword(&["Baud Rate"])
                .filter(|&b| b > 0)
                .unwrap_or(9600);
            let data_bits = fields
                .first_dword(&["Data Bits"])
                .filter(|&d| (5..=8).contains(&d))
                .map(|d| d as u8)
                .unwrap_or(8);
            let parity_code = fields.first_dword(&["Parity"]).unwrap_or(0);
            let parity = map_crt_parity(parity_code, &fields.first_string(&["Parity"]));
            let stop_code = fields.first_dword(&["Stop Bits"]).unwrap_or(0);
            let stop_bits = map_crt_stop_bits(stop_code, &fields.first_string(&["Stop Bits"]));
            let rts_cts = fields
                .first_dword(&["RTS/CTS Flow Control", "RTS/CTS"])
                .unwrap_or(0);
            let xon_xoff = fields
                .first_dword(&["XON/XOFF Flow Control", "XON/XOFF"])
                .unwrap_or(0);
            let flow = if rts_cts != 0 {
                SerialFlowControl::Hardware
            } else if xon_xoff != 0 {
                SerialFlowControl::Software
            } else {
                SerialFlowControl::None
            };
            let mut s = SessionConfig::new_serial("", com_port, baud);
            s.serial.data_bits = data_bits;
            s.serial.parity = parity;
            s.serial.stop_bits = stop_bits;
            s.serial.flow_control = flow;
            s
        }
        _ => {
            return BuildOutcome::SkipUnsupported(format!("本地或暂不支持的协议 ({proto_raw})"));
        }
    };

    let base_name = if !raw_name.trim().is_empty() {
        raw_name.trim().to_string()
    } else if cfg.protocol == Protocol::Serial {
        cfg.serial.port_name.clone()
    } else if cfg.username.is_empty() {
        cfg.host.clone()
    } else {
        format!("{}@{}", cfg.username, cfg.host)
    };
    cfg.name = make_unique_name(&base_name, used_names);
    cfg.group = normalize_group(raw_group);
    cfg.encrypted_password = None;

    if !fields.description_lines.is_empty() {
        let cleaned: Vec<&str> = fields
            .description_lines
            .iter()
            .map(|l| l.trim())
            .filter(|l| !l.is_empty())
            .collect();
        cfg.description = cleaned.join("\n");
    }

    let enc = fields.first_string(&["Character Encoding"]);
    if !enc.is_empty() && !enc.eq_ignore_ascii_case("Default") {
        cfg.encoding = enc;
    }

    if matches!(
        cfg.protocol,
        Protocol::Ssh | Protocol::Telnet | Protocol::RLogin
    ) {
        let emu = fields.first_string(&["Emulation"]);
        if let Some(mapped) = map_external_term_type(&emu) {
            cfg.term_type = mapped;
        }
    }

    BuildOutcome::Ok(cfg)
}

fn parse_ini_fields(content: &str) -> RawSessionFields {
    let mut fields = RawSessionFields::default();
    let normalized = content.replace("\r\n", "\n").replace('\r', "\n");
    let lines: Vec<&str> = normalized.split('\n').collect();

    let mut i = 0;
    while i < lines.len() {
        let line = lines[i].trim().trim_start_matches('\u{feff}');
        let bytes = line.as_bytes();
        if bytes.len() < 5 || bytes[1] != b':' || bytes[2] != b'"' {
            i += 1;
            continue;
        }
        let prefix = bytes[0] as char;
        let Some(end_quote_rel) = line[3..].find("\"=") else {
            i += 1;
            continue;
        };
        let key = &line[3..3 + end_quote_rel];
        let val = &line[3 + end_quote_rel + 2..];

        match prefix {
            'S' => {
                if !key.eq_ignore_ascii_case("Password") && !key.eq_ignore_ascii_case("Password V2")
                {
                    fields.strings.insert(key.to_string(), val.to_string());
                }
            }
            'D' => {
                if let Ok(num) = u32::from_str_radix(val.trim(), 16) {
                    fields.dwords.insert(key.to_string(), num);
                } else if let Ok(num) = val.trim().parse::<u32>() {
                    fields.dwords.insert(key.to_string(), num);
                }
            }
            'Z' => {
                if let Ok(count) = u32::from_str_radix(val.trim(), 16) {
                    let n = (count as usize).min(1000);
                    if key.eq_ignore_ascii_case("Description") {
                        for _ in 0..n {
                            if i + 1 >= lines.len() {
                                break;
                            }
                            i += 1;
                            fields.description_lines.push(lines[i].to_string());
                        }
                    } else {
                        i = (i + n).min(lines.len().saturating_sub(1));
                    }
                }
            }
            _ => {}
        }
        i += 1;
    }

    fields
}

/// Parse a single SecureCRT session `.ini` file (SSH/SSH2/SSH1, Telnet, RLogin, RDP, Serial).
pub fn parse_securecrt_session_ini(
    session_name: &str,
    group_path: &str,
    content: &str,
) -> Option<SessionConfig> {
    let fields = parse_ini_fields(content);
    let mut used = HashSet::new();
    match build_session_from_fields(&fields, session_name, group_path, &mut used) {
        BuildOutcome::Ok(s) => Some(s),
        _ => None,
    }
}

/// Recursively parse a SecureCRT `Sessions` directory preserving multi-level groups,
/// dots in filenames, duplicate leaf disambiguation, and skipping `Default.ini`/`__FolderData__.ini`.
pub fn parse_securecrt_sessions_dir(root: &Path) -> SecureCrtParseResult {
    let mut res = SecureCrtParseResult::default();
    if !root.exists() || !root.is_dir() {
        res.warnings
            .push(format!("Directory does not exist: {}", root.display()));
        return res;
    }
    let mut used = HashSet::new();
    scan_crt_ini_dir(root, root, &mut used, &mut res);
    res
}

fn scan_crt_ini_dir(
    root: &Path,
    dir: &Path,
    used: &mut HashSet<String>,
    out: &mut SecureCrtParseResult,
) {
    let Ok(rd) = std::fs::read_dir(dir) else {
        out.warnings
            .push(format!("Cannot read directory: {}", dir.display()));
        return;
    };
    let mut files: Vec<PathBuf> = Vec::new();
    let mut dirs: Vec<PathBuf> = Vec::new();
    for entry in rd.flatten() {
        let p = entry.path();
        if p.is_dir() {
            dirs.push(p);
        } else {
            files.push(p);
        }
    }
    files.sort_by(|a, b| {
        a.file_name()
            .unwrap_or_default()
            .to_string_lossy()
            .to_ascii_lowercase()
            .cmp(
                &b.file_name()
                    .unwrap_or_default()
                    .to_string_lossy()
                    .to_ascii_lowercase(),
            )
    });
    dirs.sort_by(|a, b| {
        a.file_name()
            .unwrap_or_default()
            .to_string_lossy()
            .to_ascii_lowercase()
            .cmp(
                &b.file_name()
                    .unwrap_or_default()
                    .to_string_lossy()
                    .to_ascii_lowercase(),
            )
    });

    for path in files {
        let Some(fname) = path.file_name().and_then(|s| s.to_str()) else {
            continue;
        };
        if !fname.to_ascii_lowercase().ends_with(".ini") {
            continue;
        }
        let base_name = &fname[..fname.len() - 4];
        if base_name.is_empty() || is_metadata_or_default_name(base_name) {
            continue;
        }
        let bytes = match std::fs::read(&path) {
            Ok(b) => b,
            Err(e) => {
                out.warnings.push(format!("{fname}: {e}"));
                continue;
            }
        };
        out.files_scanned += 1;

        let rel_group = path
            .parent()
            .and_then(|p| p.strip_prefix(root).ok())
            .map(|p| {
                p.components()
                    .map(|c| c.as_os_str().to_string_lossy().into_owned())
                    .collect::<Vec<_>>()
                    .join("/")
            })
            .unwrap_or_default();

        let text = decode_legacy_text_bytes(&bytes);
        let fields = parse_ini_fields(&text);
        match build_session_from_fields(&fields, base_name, &rel_group, used) {
            BuildOutcome::Ok(s) => out.sessions.push(s),
            BuildOutcome::SkipUnsupported(reason) => {
                out.skipped_local_or_unsupported += 1;
                out.skipped_items.push(UnsupportedLegacyItem {
                    name: base_name.to_string(),
                    protocol_label: reason,
                    host: String::new(),
                });
            }
            BuildOutcome::SkipInvalid(reason) => {
                out.skipped_invalid += 1;
                out.skipped_items.push(UnsupportedLegacyItem {
                    name: base_name.to_string(),
                    protocol_label: reason,
                    host: String::new(),
                });
            }
        }
    }

    for sub in dirs {
        scan_crt_ini_dir(root, &sub, used, out);
    }
}

/// Backwards-compatible wrapper returning `Result<Vec<SessionConfig>, ImportError>`.
pub fn import_securecrt_sessions_dir(root: &Path) -> Result<Vec<SessionConfig>, ImportError> {
    if !root.exists() {
        return Err(ImportError::Io(std::io::Error::new(
            std::io::ErrorKind::NotFound,
            format!("SecureCRT directory not found: {}", root.display()),
        )));
    }
    Ok(parse_securecrt_sessions_dir(root).sessions)
}

// ============================================================================
// Minimal, strict DOM parser for SecureCRT `<VanDyke>` XML exports
// ============================================================================

#[derive(Debug)]
struct XmlNode {
    tag: String,
    attrs: HashMap<String, String>,
    text: String,
    children: Vec<XmlNode>,
}

fn unescape_xml_entities(input: &str) -> String {
    let mut out = String::with_capacity(input.len());
    let mut chars = input.char_indices().peekable();
    while let Some((idx, ch)) = chars.next() {
        if ch == '&' {
            if let Some(semi_rel) = input[idx..].find(';') {
                let entity = &input[idx + 1..idx + semi_rel];
                let decoded: Option<char> = match entity {
                    "amp" => Some('&'),
                    "lt" => Some('<'),
                    "gt" => Some('>'),
                    "quot" => Some('"'),
                    "apos" => Some('\''),
                    _ if entity.starts_with("#x") || entity.starts_with("#X") => {
                        u32::from_str_radix(&entity[2..], 16)
                            .ok()
                            .and_then(char::from_u32)
                    }
                    _ if entity.starts_with('#') => {
                        entity[1..].parse::<u32>().ok().and_then(char::from_u32)
                    }
                    _ => None,
                };
                if let Some(c) = decoded {
                    out.push(c);
                    let end = idx + semi_rel;
                    while let Some(&(next_i, _)) = chars.peek() {
                        chars.next();
                        if next_i == end {
                            break;
                        }
                    }
                    continue;
                }
            }
        }
        out.push(ch);
    }
    out
}

fn parse_xml_document(src: &str) -> Result<XmlNode, String> {
    let s = src.strip_prefix('\u{feff}').unwrap_or(src);
    let bytes = s.as_bytes();
    let mut pos = 0usize;
    let mut stack: Vec<XmlNode> = Vec::new();
    let mut root: Option<XmlNode> = None;

    while pos < bytes.len() {
        if bytes[pos] == b'<' {
            if s[pos..].starts_with("<!--") {
                let end = s[pos + 4..]
                    .find("-->")
                    .ok_or_else(|| "Unterminated XML comment".to_string())?;
                pos = pos + 4 + end + 3;
                continue;
            }
            if s[pos..].starts_with("<?") {
                let end = s[pos + 2..]
                    .find("?>")
                    .ok_or_else(|| "Unterminated XML processing instruction".to_string())?;
                pos = pos + 2 + end + 2;
                continue;
            }
            if s[pos..].starts_with("<![CDATA[") {
                let end = s[pos + 9..]
                    .find("]]>")
                    .ok_or_else(|| "Unterminated CDATA".to_string())?;
                if let Some(top) = stack.last_mut() {
                    top.text.push_str(&s[pos + 9..pos + 9 + end]);
                }
                pos = pos + 9 + end + 3;
                continue;
            }
            if s[pos..].starts_with("<!") {
                let end = s[pos + 2..]
                    .find('>')
                    .ok_or_else(|| "Unterminated DOCTYPE".to_string())?;
                pos = pos + 2 + end + 1;
                continue;
            }
            if s[pos..].starts_with("</") {
                let end = s[pos + 2..]
                    .find('>')
                    .ok_or_else(|| "Unterminated closing tag".to_string())?;
                let close_name = s[pos + 2..pos + 2 + end].trim();
                let node = stack
                    .pop()
                    .ok_or_else(|| format!("Unexpected closing tag </{close_name}>"))?;
                if node.tag != close_name {
                    return Err(format!(
                        "Mismatched closing tag </{close_name}> for <{}>",
                        node.tag
                    ));
                }
                if let Some(parent) = stack.last_mut() {
                    parent.children.push(node);
                } else {
                    root = Some(node);
                }
                pos = pos + 2 + end + 1;
                continue;
            }

            // Opening or self-closing tag
            let tag_start = pos + 1;
            let mut cursor = tag_start;
            let mut in_quote: Option<u8> = None;
            while cursor < bytes.len() {
                let b = bytes[cursor];
                if let Some(q) = in_quote {
                    if b == q {
                        in_quote = None;
                    }
                } else if b == b'"' || b == b'\'' {
                    in_quote = Some(b);
                } else if b == b'>' {
                    break;
                }
                cursor += 1;
            }
            if cursor >= bytes.len() {
                return Err("Unterminated XML tag".to_string());
            }
            let raw_inside = &s[tag_start..cursor];
            let self_closing = raw_inside.trim_end().ends_with('/');
            let header = if self_closing {
                raw_inside.trim_end().trim_end_matches('/').trim()
            } else {
                raw_inside.trim()
            };
            let (tag_name, attr_str) = match header.find(char::is_whitespace) {
                Some(idx) => (&header[..idx], header[idx..].trim()),
                None => (header, ""),
            };
            if tag_name.is_empty() {
                return Err("Empty XML tag name".to_string());
            }
            let attrs = parse_xml_attrs(attr_str)?;
            let node = XmlNode {
                tag: tag_name.to_string(),
                attrs,
                text: String::new(),
                children: Vec::new(),
            };
            if self_closing {
                if let Some(parent) = stack.last_mut() {
                    parent.children.push(node);
                } else {
                    root = Some(node);
                }
            } else {
                stack.push(node);
            }
            pos = cursor + 1;
        } else {
            let next_lt = s[pos..].find('<').map(|rel| pos + rel).unwrap_or(bytes.len());
            if let Some(top) = stack.last_mut() {
                top.text.push_str(&unescape_xml_entities(&s[pos..next_lt]));
            }
            pos = next_lt;
        }
    }

    if !stack.is_empty() {
        return Err(format!("Unclosed XML element <{}>", stack.last().unwrap().tag));
    }
    root.ok_or_else(|| "Empty XML document".to_string())
}

fn parse_xml_attrs(mut s: &str) -> Result<HashMap<String, String>, String> {
    let mut attrs = HashMap::new();
    while !s.is_empty() {
        s = s.trim_start();
        if s.is_empty() {
            break;
        }
        let eq = s
            .find('=')
            .ok_or_else(|| format!("Invalid XML attribute syntax: {s}"))?;
        let key = s[..eq].trim().to_string();
        let rest = s[eq + 1..].trim_start();
        let quote = rest
            .as_bytes()
            .first()
            .copied()
            .filter(|&b| b == b'"' || b == b'\'')
            .ok_or_else(|| format!("Expected quoted XML attribute value for {key}"))?;
        let after_q = &rest[1..];
        let end_q = after_q
            .find(quote as char)
            .ok_or_else(|| format!("Unterminated XML attribute value for {key}"))?;
        let val = unescape_xml_entities(&after_q[..end_q]);
        attrs.insert(key, val);
        s = &after_q[end_q + 1..];
    }
    Ok(attrs)
}

fn parse_dword_xml(raw: &str) -> Option<u32> {
    let s = raw.trim();
    if s.is_empty() {
        return None;
    }
    if let Some(hex) = s.strip_prefix("0x").or_else(|| s.strip_prefix("0X")) {
        u32::from_str_radix(hex, 16).ok()
    } else {
        s.parse::<u32>().ok()
    }
}

fn has_direct_string_child(node: &XmlNode, name: &str) -> bool {
    node.children
        .iter()
        .any(|c| c.tag == "string" && c.attrs.get("name").map(String::as_str) == Some(name))
}

fn parse_xml_session_node(node: &XmlNode) -> RawSessionFields {
    let mut fields = RawSessionFields::default();
    for child in &node.children {
        let Some(name) = child.attrs.get("name") else {
            continue;
        };
        if name.is_empty() {
            continue;
        }
        match child.tag.as_str() {
            "string" => {
                if !name.eq_ignore_ascii_case("Password")
                    && !name.eq_ignore_ascii_case("Password V2")
                {
                    fields.strings.insert(name.clone(), child.text.clone());
                }
            }
            "dword" => {
                if let Some(num) = parse_dword_xml(&child.text) {
                    fields.dwords.insert(name.clone(), num);
                }
            }
            "multisz" if name.eq_ignore_ascii_case("Description") => {
                for s_el in &child.children {
                    if s_el.tag == "string" {
                        fields.description_lines.push(s_el.text.clone());
                    }
                }
            }
            _ => {}
        }
    }
    fields
}

fn traverse_xml_sessions(
    parent: &XmlNode,
    group_stack: &[String],
    used: &mut HashSet<String>,
    out: &mut SecureCrtParseResult,
) {
    for child in &parent.children {
        if child.tag != "key" {
            continue;
        }
        let key_name = child
            .attrs
            .get("name")
            .map(|s| s.trim())
            .unwrap_or("");
        if key_name.is_empty() || is_metadata_or_default_name(key_name) {
            continue;
        }
        if has_direct_string_child(child, "Protocol Name") {
            let fields = parse_xml_session_node(child);
            let group_path = group_stack.join("/");
            match build_session_from_fields(&fields, key_name, &group_path, used) {
                BuildOutcome::Ok(s) => out.sessions.push(s),
                BuildOutcome::SkipUnsupported(reason) => {
                    out.skipped_local_or_unsupported += 1;
                    out.skipped_items.push(UnsupportedLegacyItem {
                        name: key_name.to_string(),
                        protocol_label: reason,
                        host: String::new(),
                    });
                }
                BuildOutcome::SkipInvalid(reason) => {
                    out.skipped_invalid += 1;
                    out.skipped_items.push(UnsupportedLegacyItem {
                        name: key_name.to_string(),
                        protocol_label: reason,
                        host: String::new(),
                    });
                }
            }
        } else {
            let mut next_stack = group_stack.to_vec();
            next_stack.push(key_name.to_string());
            traverse_xml_sessions(child, &next_stack, used, out);
        }
    }
}

/// Parse SecureCRT exported XML content (`<VanDyke><key name="Sessions">...</key></VanDyke>`).
pub fn parse_securecrt_xml_str(xml: &str) -> SecureCrtParseResult {
    let mut res = SecureCrtParseResult::default();
    let root = match parse_xml_document(xml) {
        Ok(r) => r,
        Err(e) => {
            res.warnings.push(format!("XML parse error: {e}"));
            return res;
        }
    };
    if root.tag != "VanDyke" {
        res.warnings
            .push("Missing <VanDyke> root element in SecureCRT XML.".to_string());
        return res;
    }
    let Some(sessions_el) = root
        .children
        .iter()
        .find(|c| c.tag == "key" && c.attrs.get("name").map(String::as_str) == Some("Sessions"))
    else {
        res.warnings
            .push("Missing <key name=\"Sessions\"> section in SecureCRT XML.".to_string());
        return res;
    };
    res.files_scanned = 1;
    let mut used = HashSet::new();
    traverse_xml_sessions(sessions_el, &[], &mut used, &mut res);
    res
}

/// Parse a SecureCRT exported `.xml` file from disk.
pub fn parse_securecrt_xml_file(path: &Path) -> SecureCrtParseResult {
    match std::fs::read(path) {
        Ok(bytes) => parse_securecrt_xml_str(&decode_legacy_text_bytes(&bytes)),
        Err(e) => SecureCrtParseResult {
            warnings: vec![format!("Cannot open {}: {e}", path.display())],
            ..Default::default()
        },
    }
}

/// Parse either a SecureCRT `Sessions` directory or a SecureCRT `.xml` export file.
pub fn parse_securecrt_from_path(path: &Path) -> SecureCrtParseResult {
    if path.is_dir() {
        parse_securecrt_sessions_dir(path)
    } else if path.is_file() {
        parse_securecrt_xml_file(path)
    } else {
        SecureCrtParseResult {
            warnings: vec![format!("SecureCRT path not found: {}", path.display())],
            ..Default::default()
        }
    }
}

/// Locate the default Windows SecureCRT `Sessions` directory if present.
pub fn find_default_securecrt_sessions_dir() -> Option<PathBuf> {
    let home = std::env::var_os("USERPROFILE")
        .or_else(|| std::env::var_os("HOME"))
        .map(PathBuf::from)?;
    let candidate = home
        .join("AppData")
        .join("Roaming")
        .join("VanDyke")
        .join("Config")
        .join("Sessions");
    if candidate.is_dir() {
        Some(candidate)
    } else {
        None
    }
}

// ============================================================================
// SecureCRT ButtonBarV4 / V5 (.ini) Parser
// ============================================================================

fn unescape_crt_group_name(raw: &str) -> String {
    let mut out = String::with_capacity(raw.len());
    let chars: Vec<char> = raw.chars().collect();
    let mut i = 0;
    while i < chars.len() {
        if chars[i] == '\\' && i + 1 < chars.len() {
            let next = chars[i + 1];
            if next == '"' || next == '\\' {
                out.push(next);
                i += 2;
                continue;
            }
        }
        out.push(chars[i]);
        i += 1;
    }
    out.trim().to_string()
}

fn split_button_fields(line: &str) -> Vec<String> {
    let mut fields = Vec::new();
    let mut cur = String::with_capacity(line.len());
    let chars: Vec<char> = line.chars().collect();
    let mut i = 0;
    while i < chars.len() {
        let ch = chars[i];
        if ch == '\\' && i + 1 < chars.len() {
            let next = chars[i + 1];
            if next == ',' {
                cur.push(',');
                i += 2;
                continue;
            }
            if next == '\\' {
                cur.push('\\');
                i += 2;
                continue;
            }
            cur.push(ch);
            cur.push(next);
            i += 2;
            continue;
        }
        if ch == ',' {
            fields.push(std::mem::take(&mut cur));
            i += 1;
            continue;
        }
        cur.push(ch);
        i += 1;
    }
    fields.push(cur);
    fields
}

fn parse_crt_color_hex(raw: &str) -> String {
    let s = raw.trim().strip_prefix('#').unwrap_or(raw.trim());
    if (s.len() != 6 && s.len() != 8) || !s.bytes().all(|b| b.is_ascii_hexdigit()) {
        return String::new();
    }
    let lower = s.to_ascii_lowercase();
    if matches!(
        lower.as_str(),
        "000000" | "00000000" | "ffffff" | "ffffffff" | "00ffffff"
    ) {
        return String::new();
    }
    let rgb = if lower.len() == 8 {
        &lower[2..]
    } else {
        lower.as_str()
    };
    if rgb == "000000" || rgb == "ffffff" {
        return String::new();
    }
    format!("#{rgb}")
}

fn parse_bar_header(trimmed: &str) -> Option<String> {
    let rest = trimmed.strip_prefix("Z:\"")?;
    let chars: Vec<char> = rest.chars().collect();
    let mut i = 0;
    let mut escaped = false;
    let mut end_quote = None;
    while i < chars.len() {
        if escaped {
            escaped = false;
        } else if chars[i] == '\\' {
            escaped = true;
        } else if chars[i] == '"' {
            end_quote = Some(i);
            break;
        }
        i += 1;
    }
    let eq_idx = end_quote?;
    let raw_name: String = chars[..eq_idx].iter().collect();
    let after_quote: String = chars[eq_idx + 1..].iter().collect();
    let after_eq = after_quote.trim_start().strip_prefix('=')?.trim();
    if after_eq.is_empty() || !after_eq.bytes().all(|b| b.is_ascii_hexdigit()) {
        return None;
    }
    let name = unescape_crt_group_name(&raw_name);
    Some(if name.is_empty() {
        "Default".to_string()
    } else {
        name
    })
}

fn is_top_level_crt_key(trimmed: &str) -> bool {
    let b = trimmed.as_bytes();
    b.len() >= 5 && b[0].is_ascii_alphabetic() && b[1] == b':' && b[2] == b'"' && trimmed[3..].contains("\"=")
}

fn convert_crt_send_command(raw_cmd: &str) -> (String, bool) {
    #[derive(Clone, PartialEq, Eq)]
    enum Tok {
        Text(String),
        Newline,
        Pause,
    }

    let mut tokens: Vec<Tok> = Vec::new();
    let push_text = |tokens: &mut Vec<Tok>, s: &str| {
        if s.is_empty() {
            return;
        }
        if let Some(Tok::Text(last)) = tokens.last_mut() {
            last.push_str(s);
        } else {
            tokens.push(Tok::Text(s.to_string()));
        }
    };

    let chars: Vec<char> = raw_cmd.chars().collect();
    let n = chars.len();
    let mut i = 0;
    while i < n {
        let ch = chars[i];
        if ch == '\\' && i + 1 < n {
            let next = chars[i + 1];
            match next {
                '\\' => {
                    push_text(&mut tokens, "\\\\");
                    i += 2;
                    continue;
                }
                'r' => {
                    if i + 3 < n && chars[i + 2] == '\\' && chars[i + 3] == 'n' {
                        i += 4;
                    } else {
                        i += 2;
                    }
                    tokens.push(Tok::Newline);
                    continue;
                }
                'n' => {
                    tokens.push(Tok::Newline);
                    i += 2;
                    continue;
                }
                'p' => {
                    tokens.push(Tok::Pause);
                    i += 2;
                    continue;
                }
                't' => {
                    push_text(&mut tokens, "\\t");
                    i += 2;
                    continue;
                }
                'e' => {
                    push_text(&mut tokens, "\\x1b");
                    i += 2;
                    continue;
                }
                'b' => {
                    push_text(&mut tokens, "\\x08");
                    i += 2;
                    continue;
                }
                d if ('0'..='7').contains(&d) => {
                    let mut len = 1usize;
                    if i + 2 < n && ('0'..='7').contains(&chars[i + 2]) {
                        len = 2;
                        if i + 3 < n && ('0'..='7').contains(&chars[i + 3]) {
                            len = 3;
                        }
                    }
                    let oct: String = chars[i + 1..i + 1 + len].iter().collect();
                    if let Ok(val) = u32::from_str_radix(&oct, 8) {
                        if val <= 255 {
                            if val == 13 || val == 10 {
                                tokens.push(Tok::Newline);
                            } else if val == 9 {
                                push_text(&mut tokens, "\\t");
                            } else {
                                push_text(&mut tokens, &format!("\\x{:02x}", val));
                            }
                            i += 1 + len;
                            continue;
                        }
                    }
                }
                _ => {
                    let mut s = String::new();
                    s.push(ch);
                    s.push(next);
                    push_text(&mut tokens, &s);
                    i += 2;
                    continue;
                }
            }
        }
        let mut buf = [0u8; 4];
        push_text(&mut tokens, ch.encode_utf8(&mut buf));
        i += 1;
    }

    let mut append_enter = false;
    let mut trailing_enter_after_pause = false;
    let mut trailing_consecutive_enters = 0usize;

    if matches!(tokens.last(), Some(Tok::Newline)) {
        let mut idx = tokens.len();
        while idx > 0 && tokens[idx - 1] == Tok::Newline {
            trailing_consecutive_enters += 1;
            idx -= 1;
        }
        if trailing_consecutive_enters >= 2 {
            while matches!(tokens.last(), Some(Tok::Newline)) {
                tokens.pop();
            }
            append_enter = false;
        } else {
            tokens.pop();
            if matches!(tokens.last(), Some(Tok::Pause)) {
                trailing_enter_after_pause = true;
                append_enter = false;
            } else {
                append_enter = true;
            }
        }
    }

    let mut lines: Vec<String> = Vec::new();
    let mut current_line = String::new();
    let mut has_current_line = false;
    let mut pending_pause_sec: usize = 0;

    let flush_pause = |lines: &mut Vec<String>, pending: &mut usize| {
        if *pending > 0 {
            lines.push(format!("@delay {}", *pending));
            *pending = 0;
        }
    };

    for tok in tokens {
        match tok {
            Tok::Pause => {
                if has_current_line {
                    current_line.push_str("\\p");
                } else {
                    pending_pause_sec += 1;
                }
            }
            Tok::Newline => {
                if pending_pause_sec > 0 {
                    flush_pause(&mut lines, &mut pending_pause_sec);
                    lines.push("\\r".to_string());
                } else {
                    lines.push(std::mem::take(&mut current_line));
                    has_current_line = false;
                }
            }
            Tok::Text(t) => {
                flush_pause(&mut lines, &mut pending_pause_sec);
                current_line.push_str(&t);
                has_current_line = true;
            }
        }
    }

    if has_current_line {
        if trailing_consecutive_enters >= 2 {
            for _ in 0..trailing_consecutive_enters {
                current_line.push_str("\\r");
            }
        }
        lines.push(current_line);
    } else if trailing_consecutive_enters >= 2 {
        flush_pause(&mut lines, &mut pending_pause_sec);
        lines.push("\\r".repeat(trailing_consecutive_enters));
    }

    if pending_pause_sec > 0 {
        if !lines.is_empty() && !trailing_enter_after_pause && !append_enter {
            if let Some(last) = lines.last_mut() {
                if !last.ends_with("\\r") {
                    last.push_str("\\r");
                }
            }
        }
        lines.push(format!("@delay {}", pending_pause_sec));
    }

    if trailing_enter_after_pause {
        if has_current_line {
            append_enter = true;
        } else {
            lines.push("\\r".to_string());
        }
    }

    (lines.join("\n"), append_enter)
}

/// Parse SecureCRT `ButtonBarV4.ini` / `ButtonBarV5.ini` text into `CrtButtonBarParseResult`.
/// Also supports the simplified `[Group]` / `key=SEND_STRING:cmd,label` format for backwards compatibility.
pub fn parse_securecrt_buttonbar_text(content: &str) -> CrtButtonBarParseResult {
    let mut res = CrtButtonBarParseResult::default();
    let normalized = content
        .strip_prefix('\u{feff}')
        .unwrap_or(content)
        .replace("\r\n", "\n")
        .replace('\r', "\n");

    let mut current_group = String::new();
    let mut in_button_bar = false;
    let mut seen_groups: HashSet<String> = HashSet::new();
    let mut sort_by_group: HashMap<String, i32> = HashMap::new();

    for raw_line in normalized.split('\n') {
        let trimmed = raw_line.trim().trim_start_matches('\u{feff}');
        if trimmed.is_empty() {
            continue;
        }

        let is_indented = raw_line.starts_with(' ') || raw_line.starts_with('\t');

        if !is_indented {
            if let Some(grp) = parse_bar_header(trimmed) {
                current_group = grp;
                in_button_bar = true;
                continue;
            }
            // Simplified legacy `[Group]` + `S:"btn"=SEND_STRING:cmd,label` compatibility
            if trimmed.starts_with('[') && trimmed.ends_with(']') && trimmed.len() > 2 {
                current_group = trimmed[1..trimmed.len() - 1].trim().to_string();
                in_button_bar = false;
                continue;
            }
            if let Some((_, rhs)) = trimmed.split_once('=') {
                if let Some(rest) = rhs.trim().strip_prefix("SEND_STRING:") {
                    let parts: Vec<&str> = rest.split(',').collect();
                    let raw_cmd = parts.first().copied().unwrap_or("").trim();
                    let label = parts
                        .get(1)
                        .map(|s| s.trim())
                        .filter(|s| !s.is_empty())
                        .unwrap_or(raw_cmd);
                    if !raw_cmd.is_empty() {
                        let grp = if current_group.is_empty() {
                            "Default".to_string()
                        } else {
                            current_group.clone()
                        };
                        if seen_groups.insert(grp.clone()) {
                            res.groups.push(grp.clone());
                        }
                        let sort_order = {
                            let e = sort_by_group.entry(grp.clone()).or_insert(0);
                            let v = *e;
                            *e += 1;
                            v
                        };
                        let mut qc = QuickCommand::new(&grp, label, raw_cmd);
                        qc.auto_enter = false;
                        qc.parse_escapes = true;
                        qc.securecrt_mode = true;
                        qc.sort_order = sort_order;
                        res.buttons.push(qc);
                    }
                    continue;
                }
            }
            if is_top_level_crt_key(trimmed) {
                in_button_bar = false;
                continue;
            }
            let lower_trim = trimmed.to_ascii_lowercase();
            if !lower_trim.starts_with("send,") && !lower_trim.starts_with("send_string,") {
                continue;
            }
            if current_group.is_empty() {
                current_group = "Default".to_string();
            }
        } else if !in_button_bar {
            continue;
        }

        let fields = split_button_fields(trimmed);
        if fields.is_empty() {
            res.skipped_empty += 1;
            continue;
        }
        let action = fields[0].trim();
        if action.is_empty() {
            res.skipped_empty += 1;
            continue;
        }
        if !action.eq_ignore_ascii_case("SEND") && !action.eq_ignore_ascii_case("SEND_STRING") {
            res.skipped_non_send += 1;
            continue;
        }

        let raw_cmd = fields.get(1).map(String::as_str).unwrap_or("");
        let raw_label = fields.get(2).map(String::as_str).unwrap_or("");
        if raw_cmd.is_empty() && raw_label.trim().is_empty() {
            res.skipped_empty += 1;
            continue;
        }

        let (converted_cmd, append_enter) = convert_crt_send_command(raw_cmd);
        let mut label = raw_label.trim().to_string();
        if label.is_empty() {
            let first_line = converted_cmd.split('\n').next().unwrap_or("").trim();
            label = first_line.chars().take(20).collect();
        }
        if label.is_empty() && converted_cmd.is_empty() {
            res.skipped_empty += 1;
            continue;
        }

        let color = fields
            .get(3)
            .map(|c| parse_crt_color_hex(c))
            .unwrap_or_default();
        let group_name = if current_group.is_empty() {
            "Default".to_string()
        } else {
            current_group.clone()
        };
        if seen_groups.insert(group_name.clone()) {
            res.groups.push(group_name.clone());
        }
        let sort_order = {
            let e = sort_by_group.entry(group_name.clone()).or_insert(0);
            let v = *e;
            *e += 1;
            v
        };

        let mut qc = QuickCommand::new(&group_name, label, converted_cmd);
        qc.color = color;
        qc.auto_enter = append_enter;
        qc.parse_escapes = true;
        qc.securecrt_mode = true;
        qc.sort_order = sort_order;
        res.buttons.push(qc);
    }

    res
}

/// Parse a SecureCRT `ButtonBarV4.ini` / `ButtonBarV5.ini` file from disk with automatic encoding detection.
pub fn parse_securecrt_buttonbar_file(path: &Path) -> Result<CrtButtonBarParseResult, ImportError> {
    let raw = std::fs::read(path)?;
    Ok(parse_securecrt_buttonbar_text(&decode_legacy_text_bytes(&raw)))
}

/// Backwards-compatible wrapper returning `Vec<QuickCommand>`.
pub fn parse_securecrt_buttonbar_ini(content: &str) -> Vec<QuickCommand> {
    parse_securecrt_buttonbar_text(content).buttons
}

#[cfg(test)]
mod tests {
    use super::*;
    use fosterm_core::{parse_quick_command_steps, EscapeMode, QuickCommandStep};
    use uuid::Uuid;

    #[test]
    fn m8_2_securecrt_sessions_dir_all_protocols_nested_groups_and_serial() {
        let root = std::env::temp_dir().join(format!("fosterm_crt_dir_{}", Uuid::new_v4().simple()));
        std::fs::create_dir_all(root.join("Prod/DC1/Switches")).unwrap();
        std::fs::create_dir_all(root.join("Lab/Switches")).unwrap();
        std::fs::create_dir_all(root.join("Network/Console")).unwrap();

        // Root SSH2 with dots in filename and [SSH2] Port=2222 overriding Port=22
        std::fs::write(
            root.join("10.190.1.5.ini"),
            "S:\"Protocol Name\"=SSH2\r\n\
             S:\"Hostname\"=10.190.1.5\r\n\
             S:\"Username\"=netadmin\r\n\
             D:\"Port\"=00000016\r\n\
             D:\"[SSH2] Port\"=000008ae\r\n\
             S:\"Password V2\"=02:encryptedSecretShouldBeIgnored\r\n\
             S:\"Character Encoding\"=GB18030\r\n\
             S:\"Emulation\"=VT100\r\n\
             Z:\"Description\"=00000002\r\n\
              Core router\r\n\
              Rack A3\r\n",
        )
        .unwrap();

        // Nested SSH2 custom port 22022 (0x5606)
        std::fs::write(
            root.join("Prod/DC1/Switches/Core-SW1.ini"),
            "S:\"Protocol Name\"=SSH2\r\n\
             S:\"Hostname\"=10.20.30.40\r\n\
             S:\"Username\"=ops\r\n\
             D:\"[SSH2] Port\"=00005606\r\n",
        )
        .unwrap();

        // Duplicate leaf name in another branch with Telnet custom port 2313 (0x0909)
        std::fs::write(
            root.join("Lab/Switches/Core-SW1.ini"),
            "S:\"Protocol Name\"=Telnet\r\n\
             S:\"Hostname\"=192.168.50.1\r\n\
             D:\"Port\"=00000909\r\n\
             S:\"Emulation\"= MyTerm \r\n",
        )
        .unwrap();

        // RLogin and RDP sessions
        std::fs::write(
            root.join("Lab/Legacy-RL.ini"),
            "S:\"Protocol Name\"=RLogin\r\nS:\"Hostname\"=10.3.3.1\r\nS:\"Username\"=admin\r\n",
        )
        .unwrap();
        std::fs::write(
            root.join("Lab/Win-RDP.ini"),
            "S:\"Protocol Name\"=RDP\r\nS:\"Hostname\"=10.3.3.2\r\nS:\"Username\"=Administrator\r\n",
        )
        .unwrap();

        // Serial session with hex DWORDs: 115200 = 0x1c200, Data 8, Parity 2 (Even), Stop 2, RTS/CTS=1
        std::fs::write(
            root.join("Network/Console/Cisco-COM7.ini"),
            "S:\"Protocol Name\"=Serial\r\n\
             S:\"Com Port\"=COM7\r\n\
             D:\"Baud Rate\"=0001c200\r\n\
             D:\"Data Bits\"=00000008\r\n\
             D:\"Parity\"=00000002\r\n\
             D:\"Stop Bits\"=00000002\r\n\
             D:\"RTS/CTS Flow Control\"=00000001\r\n\
             D:\"XON/XOFF Flow Control\"=00000000\r\n",
        )
        .unwrap();

        // Metadata / Default files must be skipped
        std::fs::write(
            root.join("Default.ini"),
            "S:\"Protocol Name\"=SSH2\r\nS:\"Hostname\"=should-skip\r\n",
        )
        .unwrap();
        std::fs::write(
            root.join("Prod/__FolderData__.ini"),
            "S:\"Protocol Name\"=SSH2\r\nS:\"Hostname\"=should-skip\r\n",
        )
        .unwrap();

        let res = parse_securecrt_sessions_dir(&root);
        let _ = std::fs::remove_dir_all(&root);

        assert!(res.warnings.is_empty(), "warnings: {:?}", res.warnings);
        assert_eq!(res.sessions.len(), 6);

        let s_root = res.sessions.iter().find(|s| s.name == "10.190.1.5").unwrap();
        assert_eq!(s_root.protocol, Protocol::Ssh);
        assert_eq!(s_root.port, 2222);
        assert_eq!(s_root.group, "Default");
        assert_eq!(s_root.username, "netadmin");
        assert!(s_root.encrypted_password.is_none());
        assert_eq!(s_root.description, "Core router\nRack A3");
        assert_eq!(s_root.encoding, "GB18030");
        assert_eq!(s_root.term_type, "vt100");

        let prod_sw = res
            .sessions
            .iter()
            .find(|s| s.group == "Prod/DC1/Switches")
            .unwrap();
        assert_eq!(prod_sw.port, 22022);

        let lab_sw = res
            .sessions
            .iter()
            .find(|s| s.group == "Lab/Switches")
            .unwrap();
        assert_eq!(lab_sw.protocol, Protocol::Telnet);
        assert_eq!(lab_sw.port, 2313);
        assert_eq!(lab_sw.term_type, "MyTerm");
        assert_ne!(prod_sw.name, lab_sw.name, "duplicate leaf names disambiguated");

        let rl = res.sessions.iter().find(|s| s.name == "Legacy-RL").unwrap();
        assert_eq!(rl.protocol, Protocol::RLogin);
        assert_eq!(rl.port, 513);

        let rdp = res.sessions.iter().find(|s| s.name == "Win-RDP").unwrap();
        assert_eq!(rdp.protocol, Protocol::Rdp);
        assert_eq!(rdp.port, 3389);

        let ser = res.sessions.iter().find(|s| s.name == "Cisco-COM7").unwrap();
        assert_eq!(ser.protocol, Protocol::Serial);
        assert_eq!(ser.group, "Network/Console");
        assert_eq!(ser.serial.port_name, "COM7");
        assert_eq!(ser.serial.baud_rate, 115200);
        assert_eq!(ser.serial.data_bits, 8);
        assert_eq!(ser.serial.parity, SerialParity::Even);
        assert_eq!(ser.serial.stop_bits, 2);
        assert_eq!(ser.serial.flow_control, SerialFlowControl::Hardware);
    }

    #[test]
    fn m8_2_securecrt_xml_export_nested_groups_serial_and_emulation() {
        let xml = r#"<?xml version="1.0" encoding="UTF-8"?>
<VanDyke version="3.0">
  <key name="Sessions">
    <key name="Default">
      <string name="Protocol Name">SSH2</string>
      <string name="Hostname">ignored</string>
    </key>
    <key name="EmptyFolder"/>
    <key name="RegionA">
      <key name="Core">
        <key name="Edge-SSH2">
          <string name="Protocol Name">SSH2</string>
          <string name="Hostname">172.16.0.10</string>
          <string name="Username">admin</string>
          <dword name="[SSH2] Port">22222</dword>
          <string name="Character Encoding">UTF-8</string>
          <string name="Emulation">VT220</string>
          <multisz name="Description">
            <string>Edge &amp; firewall</string>
          </multisz>
        </key>
        <key name="Console-COM4">
          <string name="Protocol Name">Serial</string>
          <string name="Com Port">COM4</string>
          <dword name="Baud Rate">9600</dword>
          <dword name="Data Bits">8</dword>
          <dword name="Parity">1</dword>
          <dword name="Stop Bits">0</dword>
          <dword name="XON/XOFF Flow Control">1</dword>
          <string name="Emulation">VT100</string>
        </key>
        <key name="Legacy-Telnet">
          <string name="Protocol Name">Telnet</string>
          <string name="Hostname">10.1.1.2</string>
          <string name="Emulation">Dumb</string>
        </key>
      </key>
    </key>
  </key>
</VanDyke>"#;

        let res = parse_securecrt_xml_str(xml);
        assert!(res.warnings.is_empty(), "warnings: {:?}", res.warnings);
        assert_eq!(res.sessions.len(), 3);

        let s0 = &res.sessions[0];
        assert_eq!(s0.name, "Edge-SSH2");
        assert_eq!(s0.group, "RegionA/Core");
        assert_eq!(s0.port, 22222);
        assert_eq!(s0.description, "Edge & firewall");
        assert_eq!(s0.term_type, "vt220");

        let s1 = &res.sessions[1];
        assert_eq!(s1.name, "Console-COM4");
        assert_eq!(s1.protocol, Protocol::Serial);
        assert_eq!(s1.serial.port_name, "COM4");
        assert_eq!(s1.serial.baud_rate, 9600);
        assert_eq!(s1.serial.parity, SerialParity::Odd);
        assert_eq!(s1.serial.stop_bits, 1);
        assert_eq!(s1.serial.flow_control, SerialFlowControl::Software);
        assert_eq!(s1.term_type, "xterm-256color", "Serial ignores Emulation wire $TERM");

        let s2 = &res.sessions[2];
        assert_eq!(s2.protocol, Protocol::Telnet);
        assert_eq!(s2.term_type, "dumb");
    }

    #[test]
    fn m8_2_securecrt_buttonbar_v4_full_cpp_parity() {
        // Test 1 from test_crt_buttonbar.cpp
        let ini = concat!(
            "S:\"Current Button Bar\"=Network\r\n",
            "Z:\"Default\"=00000004\r\n",
            " SEND,ls -la\\r,ll,00000000,,,0,4,\r\n",
            " SEND,\\003,Ctrl+C,00ff0000,,,0,0,\r\n",
            " SEND,echo \"a\\,b\"\\r,Comma\\,Btn,004ec9b0,,,0,0,\r\n",
            " MENU_CLEAR_SCREEN_AND_SCROLLBACK,,Clear,,,,\r\n",
            "Z:\"网络设备\"=00000003\r\n",
            " SEND,conf t\\r\\pinterface g0/0\\r\\p\\psh run\\r,配置接口,,,0,7,\r\n",
            " SEND,ping ,Ping,,,0,0,\r\n",
            " RUN,notepad.exe,Notepad,,,0,0,\r\n",
            "D:\"Show Button Bar\"=00000001\r\n",
        );

        let res = parse_securecrt_buttonbar_text(ini);
        assert_eq!(res.groups, vec!["Default", "网络设备"]);
        assert_eq!(res.buttons.len(), 5);
        assert_eq!(res.skipped_non_send, 2);

        assert_eq!(res.buttons[0].label, "ll");
        assert_eq!(res.buttons[0].command, "ls -la");
        assert!(res.buttons[0].auto_enter);
        assert!(res.buttons[0].color.is_empty());

        assert_eq!(res.buttons[1].label, "Ctrl+C");
        assert_eq!(res.buttons[1].command, "\\x03");
        assert!(!res.buttons[1].auto_enter);
        assert_eq!(res.buttons[1].color, "#ff0000");

        assert_eq!(res.buttons[2].command, "echo \"a,b\"");
        assert_eq!(res.buttons[2].label, "Comma,Btn");
        assert_eq!(res.buttons[2].color, "#4ec9b0");
        assert!(res.buttons[2].auto_enter);

        assert_eq!(res.buttons[3].group, "网络设备");
        assert_eq!(res.buttons[3].label, "配置接口");
        assert_eq!(res.buttons[3].command, "conf t\n@delay 1\ninterface g0/0\n@delay 2\nsh run");
        assert!(res.buttons[3].auto_enter);

        assert_eq!(res.buttons[4].command, "ping ");
        assert!(!res.buttons[4].auto_enter);

        // Test 2: trailing escaped backslash before comma delimiter + \e + \033 + SEND_STRING
        let ini2 = concat!(
            "Z:\"Escapes\"=00000002\n",
            " SEND_STRING,cd C:\\\\\\\\temp\\\\\\\\,WinDir,,,\n",
            " SEND,\\e[A\\033\\tfoo\\r\\n,EscKey,,,\n",
        );
        let res2 = parse_securecrt_buttonbar_text(ini2);
        assert_eq!(res2.buttons.len(), 2);
        assert_eq!(res2.buttons[0].command, "cd C:\\\\temp\\\\");
        assert_eq!(res2.buttons[0].label, "WinDir");
        assert!(!res2.buttons[0].auto_enter);
        assert_eq!(res2.buttons[1].command, "\\x1b[A\\x1b\\tfoo");
        assert!(res2.buttons[1].auto_enter);

        // Test 4: Real SecureCRT doubled-backslash INI + end-to-end parse_quick_command_steps!
        let real_ini = concat!(
            "Z:\"RealCRT\"=00000008\r\n",
            " SEND,sh ip int br\\\\r,ip br,,,0,4,\r\n",
            " SEND,enable\\\\r\\\\ppassword\\\\r,Enable,,,0,0,\r\n",
            " SEND,conf t\\\\n\\\\p\\\\pinterface g0/0\\\\r\\\\psh run\\\\r,MultiDelay,,,0,0,\r\n",
            " SEND,\\\\003,CtrlC,,,0,0,\r\n",
            " SEND,y\\\\pconfirm\\\\r,InlinePause,,,0,0,\r\n",
            " SEND,cmd\\\\r\\\\p\\\\r,PauseThenEnter,,,0,0,\r\n",
            " SEND,cmd\\\\r\\\\r,DoubleEnter,,,0,0,\r\n",
            " SEND,\\\\e[A\\\\b\\\\tfoo\\\\r\\\\n,Specials,,,0,0,\r\n",
        );
        let res4 = parse_securecrt_buttonbar_text(real_ini);
        assert_eq!(res4.buttons.len(), 8);

        let run = |b: &QuickCommand| {
            parse_quick_command_steps(
                &b.command,
                b.auto_enter,
                if b.securecrt_mode {
                    EscapeMode::SecureCrt
                } else {
                    EscapeMode::Standard
                },
            )
        };

        assert_eq!(run(&res4.buttons[0]), vec![QuickCommandStep { delay_ms: 0, payload: b"sh ip int br\r".to_vec() }]);
        assert_eq!(
            run(&res4.buttons[1]),
            vec![
                QuickCommandStep { delay_ms: 0, payload: b"enable\r".to_vec() },
                QuickCommandStep { delay_ms: 1000, payload: b"password\r".to_vec() },
            ]
        );
        assert_eq!(
            run(&res4.buttons[2]),
            vec![
                QuickCommandStep { delay_ms: 0, payload: b"conf t\r".to_vec() },
                QuickCommandStep { delay_ms: 2000, payload: b"interface g0/0\r".to_vec() },
                QuickCommandStep { delay_ms: 1000, payload: b"sh run\r".to_vec() },
            ]
        );
        assert_eq!(run(&res4.buttons[3]), vec![QuickCommandStep { delay_ms: 0, payload: vec![0x03] }]);
        assert_eq!(
            run(&res4.buttons[4]),
            vec![
                QuickCommandStep { delay_ms: 0, payload: b"y".to_vec() },
                QuickCommandStep { delay_ms: 1000, payload: b"confirm\r".to_vec() },
            ]
        );
        assert_eq!(
            run(&res4.buttons[5]),
            vec![
                QuickCommandStep { delay_ms: 0, payload: b"cmd\r".to_vec() },
                QuickCommandStep { delay_ms: 1000, payload: b"\r".to_vec() },
            ]
        );
        assert_eq!(run(&res4.buttons[6]), vec![QuickCommandStep { delay_ms: 0, payload: b"cmd\r\r".to_vec() }]);
        assert_eq!(run(&res4.buttons[7]), vec![QuickCommandStep { delay_ms: 0, payload: b"\x1b[A\x08\tfoo\r".to_vec() }]);

        // Test 5 P1-3: y\\p\\r and y\\p\\p\\r send EXACTLY ONE CR after the pause!
        let p13 = "Z:\"P13\"=00000002\r\n SEND,y\\\\p\\\\r,OnePauseCr,,,\r\n SEND,y\\\\p\\\\p\\\\r,TwoPauseCr,,,\r\n";
        let r13 = parse_securecrt_buttonbar_text(p13);
        assert_eq!(
            run(&r13.buttons[0]),
            vec![
                QuickCommandStep { delay_ms: 0, payload: b"y".to_vec() },
                QuickCommandStep { delay_ms: 1000, payload: b"\r".to_vec() },
            ]
        );
        assert_eq!(
            run(&r13.buttons[1]),
            vec![
                QuickCommandStep { delay_ms: 0, payload: b"y".to_vec() },
                QuickCommandStep { delay_ms: 2000, payload: b"\r".to_vec() },
            ]
        );
    }

    #[test]
    fn m8_2_securecrt_buttonbar_bom_and_gb18030_decoding() {
        let dir = std::env::temp_dir().join(format!("fosterm_crt_enc_{}", Uuid::new_v4().simple()));
        std::fs::create_dir_all(&dir).unwrap();
        let sample = "Z:\"中文分组\"=00000001\r\n SEND,pwd\\r,查看路径,,,\r\n";

        let bom_path = dir.join("utf8bom.ini");
        let mut bom_bytes = vec![0xEF, 0xBB, 0xBF];
        bom_bytes.extend_from_slice(sample.as_bytes());
        std::fs::write(&bom_path, &bom_bytes).unwrap();
        let r1 = parse_securecrt_buttonbar_file(&bom_path).unwrap();
        assert_eq!(r1.buttons.len(), 1);
        assert_eq!(r1.buttons[0].group, "中文分组");
        assert_eq!(r1.buttons[0].label, "查看路径");

        // UTF-16LE BOM
        let u16_path = dir.join("utf16le.ini");
        let mut u16_bytes = vec![0xFF, 0xFE];
        for u in sample.encode_utf16() {
            u16_bytes.extend_from_slice(&u.to_le_bytes());
        }
        std::fs::write(&u16_path, &u16_bytes).unwrap();
        let r2 = parse_securecrt_buttonbar_file(&u16_path).unwrap();
        assert_eq!(r2.buttons.len(), 1);
        assert_eq!(r2.buttons[0].group, "中文分组");
        assert_eq!(r2.buttons[0].label, "查看路径");

        let _ = std::fs::remove_dir_all(&dir);
    }
}
