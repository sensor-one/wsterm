//! WindTerm session importer (`user.sessions`, `*.sessions`, `*.json`, and profile/install directories).
//!
//! Aligned with the C++ reference parser (`WindTermSessionParser`):
//! - Supports SSH/SSH2/SSH1, SFTP (preserving SFTP-only intent), Telnet, RLogin, RDP, VNC, Serial
//! - Handles UTF-8 BOM, wrapper objects (`{"sessions": [...]}`), single-object files, and JSON arrays
//! - Splits `scheme://user@host:port/path`, email-style usernames (`user@corp@host:port`),
//!   bracketed & bare IPv6, and enforces explicit-vs-target field precedence
//! - Normalizes string and array groups, memos, encodings, `$TERM`, and serial parameters
//! - Resolves cross-file UUID/label SSH jump servers and skips unresolved/self-referencing jumps
//!   so they NEVER silently degrade into direct connections
//! - Distinguishes parsed sessions, writable sessions (marking VNC as not yet connectable until M15),
//!   and skipped items with explicit reasons

use crate::legacy::{LegacyImportPreview, UnsupportedLegacyItem};
use crate::ImportError;
use fosterm_core::{
    map_external_term_type, Protocol, SerialFlowControl, SerialParity, SessionConfig,
};
use serde_json::{Map, Value};
use std::collections::{HashMap, HashSet};
use std::path::{Path, PathBuf};

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct WindTermSkippedItem {
    pub name: String,
    pub protocol_label: String,
    pub host: String,
    pub reason: String,
}

#[derive(Debug, Clone, Default)]
pub struct WindTermParseResult {
    /// All parsed remote/serial sessions (SSH, SFTP, Telnet, RLogin, RDP, VNC, Serial).
    pub sessions: Vec<SessionConfig>,
    /// Subset of `sessions` ready to write into FOSTerm storage (excludes VNC until M15).
    pub writable_sessions: Vec<SessionConfig>,
    /// Parsed sessions whose client is not yet integrated (e.g. VNC before M15).
    pub unsupported_connect_items: Vec<WindTermSkippedItem>,
    /// Skipped entries (local Shell, folder placeholders, invalid hosts, unresolved jumps).
    pub skipped_items: Vec<WindTermSkippedItem>,
    pub files_scanned: usize,
    pub total_entries: usize,
    pub skipped_local_or_unsupported: usize,
    pub skipped_invalid: usize,
    pub warnings: Vec<String>,
}

impl WindTermParseResult {
    /// Convert this parse result into the unified import preview structure used by the UI.
    pub fn to_import_preview(&self, source_label: impl Into<String>) -> LegacyImportPreview {
        let mut unsupported_items: Vec<UnsupportedLegacyItem> = self
            .unsupported_connect_items
            .iter()
            .map(|u| UnsupportedLegacyItem {
                name: u.name.clone(),
                protocol_label: format!("{} ({})", u.protocol_label, u.reason),
                host: u.host.clone(),
            })
            .collect();
        let skipped_items: Vec<UnsupportedLegacyItem> = self
            .skipped_items
            .iter()
            .map(|s| UnsupportedLegacyItem {
                name: s.name.clone(),
                protocol_label: format!("{} ({})", s.protocol_label, s.reason),
                host: s.host.clone(),
            })
            .collect();
        unsupported_items.sort_by(|a, b| a.name.cmp(&b.name));
        LegacyImportPreview {
            sessions: self.writable_sessions.clone(),
            parsed_count: self.sessions.len(),
            unsupported_items,
            skipped_items,
            source_label: source_label.into(),
            warnings: self.warnings.clone(),
            ..Default::default()
        }
    }
}

fn first_string(obj: &Map<String, Value>, keys: &[&str]) -> String {
    for &k in keys {
        if let Some(s) = obj.get(k).and_then(Value::as_str) {
            let trimmed = s.trim();
            if !trimmed.is_empty() {
                return trimmed.to_string();
            }
        }
    }
    String::new()
}

fn first_port(obj: &Map<String, Value>, keys: &[&str]) -> Option<u16> {
    for &k in keys {
        let Some(v) = obj.get(k) else {
            continue;
        };
        let parsed: Option<i64> = if let Some(n) = v.as_i64() {
            Some(n)
        } else if let Some(f) = v.as_f64() {
            if f.fract() == 0.0 && f >= 1.0 && f <= 65535.0 {
                Some(f as i64)
            } else {
                None
            }
        } else if let Some(s) = v.as_str() {
            s.trim().parse::<i64>().ok()
        } else {
            None
        };
        if let Some(p) = parsed {
            if (1..=65535).contains(&p) {
                return Some(p as u16);
            }
        }
    }
    None
}

fn first_string_or_int(obj: &Map<String, Value>, keys: &[&str]) -> String {
    for &k in keys {
        let Some(v) = obj.get(k) else {
            continue;
        };
        if let Some(s) = v.as_str() {
            let trimmed = s.trim();
            if !trimmed.is_empty() {
                return trimmed.to_string();
            }
        } else if let Some(i) = v.as_i64() {
            return i.to_string();
        } else if let Some(u) = v.as_u64() {
            return u.to_string();
        } else if let Some(f) = v.as_f64() {
            if f.fract() == 0.0 {
                return (f as i64).to_string();
            }
            return f.to_string();
        }
    }
    String::new()
}

fn looks_encrypted_or_invalid_user(u: &str) -> bool {
    if u.is_empty() || u.chars().count() > 128 {
        return true;
    }
    if u.chars().any(|c| (c as u32) < 0x20) {
        return true;
    }
    if (u.starts_with('{') && u.ends_with('}'))
        || u.starts_with("ENC(")
        || (u.starts_with('$') && u[1..].find('$').map(|idx| idx > 0).unwrap_or(false))
    {
        return true;
    }
    false
}

fn parse_group_field(obj: &Map<String, Value>) -> String {
    for k in ["session.group", "group"] {
        let Some(v) = obj.get(k) else {
            continue;
        };
        if let Some(s) = v.as_str() {
            let trimmed = s.trim();
            if !trimmed.is_empty() {
                return trimmed.to_string();
            }
        } else if let Some(arr) = v.as_array() {
            let parts: Vec<&str> = arr
                .iter()
                .filter_map(Value::as_str)
                .map(str::trim)
                .filter(|s| !s.is_empty())
                .collect();
            if !parts.is_empty() {
                return parts.join("/");
            }
        }
    }
    String::new()
}

fn normalize_group_name(raw: &str) -> String {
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

fn parse_target_endpoint(raw_target: &str) -> (String, String, Option<u16>) {
    let mut t = raw_target.trim();
    if t.is_empty() {
        return (String::new(), String::new(), None);
    }

    // Strip optional valid URI scheme (ssh://, sftp://, telnet://, rdp://, vnc://, rlogin://, ...)
    if let Some((scheme, rest)) = t.split_once("://") {
        if !scheme.is_empty()
            && scheme
                .bytes()
                .all(|b| b.is_ascii_alphanumeric() || matches!(b, b'+' | b'-' | b'.'))
        {
            t = rest;
        }
    }

    // Strip trailing path/query
    if let Some((before_slash, _)) = t.split_once('/') {
        t = before_slash;
    }

    // Split optional user@host using last '@' so email-style usernames work
    let mut user = String::new();
    if let Some((user_part, host_part)) = t.rsplit_once('@') {
        let up = user_part.trim();
        if !looks_encrypted_or_invalid_user(up) {
            user = up.to_string();
        }
        t = host_part.trim();
    }

    if t.is_empty() {
        return (user, String::new(), None);
    }

    // Handle bracketed IPv6: [2001:db8::1]:2222 or [2001:db8::1]
    if let Some(after_open) = t.strip_prefix('[') {
        if let Some((ipv6, rest)) = after_open.split_once(']') {
            let host = ipv6.trim().to_string();
            let rest = rest.trim();
            let port = rest
                .strip_prefix(':')
                .and_then(|p| p.trim().parse::<i64>().ok())
                .filter(|&p| (1..=65535).contains(&p))
                .map(|p| p as u16);
            return (user, host, port);
        }
    }

    // Handle host:port only when there is a single ':' so bare IPv6 stays intact
    if let (Some(first), Some(last)) = (t.find(':'), t.rfind(':')) {
        if first > 0 && first == last {
            let port_str = t[first + 1..].trim();
            if let Ok(p) = port_str.parse::<i64>() {
                if (1..=65535).contains(&p) {
                    return (user, t[..first].trim().to_string(), Some(p as u16));
                }
            }
        }
    }

    (user, t.to_string(), None)
}

fn normalize_serial_parity(raw: &str) -> SerialParity {
    match raw.trim().to_ascii_lowercase().as_str() {
        "even" | "e" | "2" => SerialParity::Even,
        "odd" | "o" | "3" => SerialParity::Odd,
        _ => SerialParity::None,
    }
}

fn normalize_serial_flow_control(raw: &str) -> SerialFlowControl {
    let low = raw.trim().to_ascii_lowercase();
    if low.contains("rts") || low.contains("cts") || low == "hardware" || low == "1" {
        SerialFlowControl::Hardware
    } else if low.contains("xon") || low.contains("xoff") || low == "software" || low == "2" {
        SerialFlowControl::Software
    } else {
        SerialFlowControl::None
    }
}

fn normalize_serial_stop_bits(raw: &str) -> u8 {
    if raw.trim() == "2" {
        2
    } else {
        1
    }
}

fn normalize_serial_data_bits(raw: &str) -> u8 {
    match raw.trim() {
        "5" => 5,
        "6" => 6,
        "7" => 7,
        "8" => 8,
        _ => 8,
    }
}

fn map_protocol(raw: &str) -> Option<(Protocol, u16)> {
    match raw.trim().to_ascii_lowercase().as_str() {
        "ssh" | "ssh2" | "ssh1" => Some((Protocol::Ssh, 22)),
        "sftp" => Some((Protocol::Sftp, 22)),
        "telnet" => Some((Protocol::Telnet, 23)),
        "rlogin" => Some((Protocol::RLogin, 513)),
        "rdp" | "mstsc" => Some((Protocol::Rdp, 3389)),
        "vnc" => Some((Protocol::Vnc, 5900)),
        "serial" | "serialport" | "com" => Some((Protocol::Serial, 0)),
        _ => None,
    }
}

fn is_valid_encoding_name(raw: &str) -> bool {
    let low = raw.trim().to_ascii_lowercase();
    if low.is_empty() || low.len() > 32 {
        return false;
    }
    matches!(
        low.as_str(),
        "utf-8"
            | "utf8"
            | "utf-16"
            | "utf-16le"
            | "utf-16be"
            | "gbk"
            | "gb18030"
            | "gb2312"
            | "big5"
            | "big5-hkscs"
            | "shift_jis"
            | "shift-jis"
            | "sjis"
            | "euc-jp"
            | "euc-kr"
            | "ascii"
            | "us-ascii"
            | "latin1"
            | "iso-8859-1"
            | "iso-8859-2"
            | "iso-8859-5"
            | "iso-8859-15"
            | "koi8-r"
            | "koi8-u"
            | "windows-1250"
            | "windows-1251"
            | "windows-1252"
            | "windows-1254"
            | "cp437"
            | "cp850"
            | "cp936"
            | "cp949"
            | "cp950"
            | "cp1252"
    )
}

fn make_unique_session_name(base: &str, used: &mut HashSet<String>) -> String {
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

fn extract_session_array(content: &str) -> Result<Vec<Value>, String> {
    let clean = content.strip_prefix('\u{feff}').unwrap_or(content).trim();
    if clean.is_empty() {
        return Err("Empty session file".to_string());
    }
    let val: Value = serde_json::from_str(clean).map_err(|e| e.to_string())?;
    match val {
        Value::Array(arr) => Ok(arr),
        Value::Object(map) => {
            if let Some(Value::Array(arr)) = map.get("sessions") {
                Ok(arr.clone())
            } else if map.contains_key("session.protocol") || map.contains_key("session.target") {
                Ok(vec![Value::Object(map)])
            } else {
                Err("Unsupported WindTerm JSON structure".to_string())
            }
        }
        _ => Err("Unsupported WindTerm JSON structure".to_string()),
    }
}

/// Parse a combined JSON array of WindTerm session objects into FOSTerm `WindTermParseResult`.
pub fn parse_windterm_session_array(arr: &[Value]) -> WindTermParseResult {
    struct PendingItem {
        session: SessionConfig,
        jump_ref: String,
    }

    let mut result = WindTermParseResult {
        total_entries: arr.len(),
        ..Default::default()
    };

    let mut pending: Vec<PendingItem> = Vec::new();
    let mut used_names: HashSet<String> = HashSet::new();
    let mut uuid_to_ssh_id: HashMap<String, String> = HashMap::new();
    let mut label_to_ssh_id: HashMap<String, String> = HashMap::new();

    for entry in arr {
        let Some(obj) = entry.as_object() else {
            result.skipped_invalid += 1;
            result.skipped_items.push(WindTermSkippedItem {
                name: "<invalid>".to_string(),
                protocol_label: "Invalid".to_string(),
                host: String::new(),
                reason: "记录不是 JSON 对象".to_string(),
            });
            continue;
        };

        let raw_label = first_string(obj, &["session.label", "session.name", "label", "name"]);
        let proto_str = first_string(obj, &["session.protocol", "protocol"]);
        if proto_str.is_empty() {
            result.skipped_local_or_unsupported += 1;
            result.skipped_items.push(WindTermSkippedItem {
                name: if raw_label.is_empty() {
                    "<Folder>".to_string()
                } else {
                    raw_label
                },
                protocol_label: "Folder".to_string(),
                host: String::new(),
                reason: "分组/文件夹占位项（无协议）".to_string(),
            });
            continue;
        }

        let Some((protocol, default_port)) = map_protocol(&proto_str) else {
            let target_hint = first_string(obj, &["session.target", "target", "session.host"]);
            result.skipped_local_or_unsupported += 1;
            result.skipped_items.push(WindTermSkippedItem {
                name: if raw_label.is_empty() {
                    target_hint.clone()
                } else {
                    raw_label
                },
                protocol_label: proto_str.clone(),
                host: target_hint,
                reason: format!("本地 Shell 或暂不支持的协议 ({proto_str})"),
            });
            continue;
        };

        let raw_target = first_string(obj, &["session.target", "ssh.target", "target"]);
        let raw_host_fallback = first_string(
            obj,
            &["session.host", "session.hostname", "ssh.host", "host"],
        );

        let mut cfg = if protocol == Protocol::Serial {
            let mut port_name = if !raw_target.is_empty() {
                raw_target.clone()
            } else {
                first_string(
                    obj,
                    &["serial.portName", "serial.port", "session.portName"],
                )
            };
            if port_name.is_empty() {
                port_name = raw_host_fallback.clone();
            }
            if port_name.is_empty() {
                result.skipped_invalid += 1;
                result.skipped_items.push(WindTermSkippedItem {
                    name: if raw_label.is_empty() {
                        "<Serial>".to_string()
                    } else {
                        raw_label
                    },
                    protocol_label: "Serial".to_string(),
                    host: String::new(),
                    reason: "串口名称为空".to_string(),
                });
                continue;
            }
            let baud_str = first_string_or_int(
                obj,
                &["serial.baudRate", "session.baudRate", "baudRate"],
            );
            let baud = baud_str
                .parse::<u32>()
                .ok()
                .filter(|&b| b > 0)
                .unwrap_or(9600);
            let mut s = SessionConfig::new_serial("", port_name, baud);
            s.serial.data_bits = normalize_serial_data_bits(&first_string_or_int(
                obj,
                &["serial.dataBits", "session.dataBits", "dataBits"],
            ));
            s.serial.parity = normalize_serial_parity(&first_string_or_int(
                obj,
                &["serial.parity", "session.parity", "parity"],
            ));
            s.serial.stop_bits = normalize_serial_stop_bits(&first_string_or_int(
                obj,
                &["serial.stopBits", "session.stopBits", "stopBits"],
            ));
            s.serial.flow_control = normalize_serial_flow_control(&first_string_or_int(
                obj,
                &["serial.flowControl", "session.flowControl", "flowControl"],
            ));
            s
        } else {
            let primary = if raw_target.is_empty() {
                raw_host_fallback.as_str()
            } else {
                raw_target.as_str()
            };
            let (parsed_user, mut parsed_host, parsed_port) = parse_target_endpoint(primary);
            if parsed_host.is_empty() && !raw_host_fallback.is_empty() {
                let (_, fallback_host, _) = parse_target_endpoint(&raw_host_fallback);
                parsed_host = fallback_host;
            }
            if parsed_host.is_empty() {
                result.skipped_invalid += 1;
                result.skipped_items.push(WindTermSkippedItem {
                    name: if raw_label.is_empty() {
                        "<NoHost>".to_string()
                    } else {
                        raw_label
                    },
                    protocol_label: protocol.label().to_string(),
                    host: String::new(),
                    reason: "主机地址为空".to_string(),
                });
                continue;
            }

            let explicit_port = first_port(obj, &["session.port", "ssh.port", "port"]);
            let port = explicit_port.or(parsed_port).unwrap_or(default_port);

            let user = if !parsed_user.is_empty() {
                parsed_user
            } else {
                let explicit_user = first_string(
                    obj,
                    &[
                        "session.user",
                        "session.userName",
                        "session.username",
                        "ssh.user",
                        "ssh.userName",
                        "ssh.username",
                        "user",
                        "username",
                    ],
                );
                if looks_encrypted_or_invalid_user(&explicit_user) {
                    String::new()
                } else {
                    explicit_user
                }
            };

            match protocol {
                Protocol::Ssh => SessionConfig::new_ssh("", parsed_host, port, user),
                Protocol::Sftp => SessionConfig::new_sftp("", parsed_host, port, user),
                Protocol::Telnet => {
                    let mut s = SessionConfig::new_telnet("", parsed_host, port);
                    s.username = user;
                    s
                }
                Protocol::RLogin => SessionConfig::new_rlogin("", parsed_host, port, user),
                Protocol::Rdp => SessionConfig::new_rdp("", parsed_host, port, user),
                Protocol::Vnc => {
                    let mut s = SessionConfig::new_vnc("", parsed_host, port);
                    s.username = user;
                    s
                }
                _ => unreachable!(),
            }
        };

        let base_name = if !raw_label.is_empty() {
            raw_label.clone()
        } else if cfg.protocol == Protocol::Serial {
            cfg.serial.port_name.clone()
        } else if cfg.username.is_empty() {
            cfg.host.clone()
        } else {
            format!("{}@{}", cfg.username, cfg.host)
        };
        cfg.name = make_unique_session_name(&base_name, &mut used_names);
        cfg.group = normalize_group_name(&parse_group_field(obj));
        cfg.description = first_string(
            obj,
            &[
                "session.description",
                "session.comment",
                "session.note",
                "session.memo",
                "description",
                "memo",
            ],
        );
        // Never import WindTerm encrypted passwords
        cfg.encrypted_password = None;

        let raw_encoding = first_string(
            obj,
            &[
                "terminal.encoding",
                "session.encoding",
                "session.charset",
                "encoding",
            ],
        );
        if is_valid_encoding_name(&raw_encoding) {
            cfg.encoding = raw_encoding;
        }

        if matches!(
            cfg.protocol,
            Protocol::Ssh | Protocol::Telnet | Protocol::RLogin
        ) {
            let raw_term = first_string(
                obj,
                &[
                    "terminal.term",
                    "session.term",
                    "ssh.term",
                    "term",
                    "terminalType",
                    "emulation",
                    "terminal.type",
                ],
            );
            if let Some(mapped) = map_external_term_type(&raw_term) {
                cfg.term_type = mapped;
            }
        }

        let uuid = first_string(obj, &["session.uuid", "uuid"]);
        let jump_ref = first_string(obj, &["session.jumpServer", "ssh.jumpServer", "jumpServer"]);

        if cfg.protocol == Protocol::Ssh {
            if !uuid.is_empty() {
                uuid_to_ssh_id.insert(uuid, cfg.id.clone());
            }
            if !raw_label.is_empty() && !label_to_ssh_id.contains_key(&raw_label) {
                label_to_ssh_id.insert(raw_label, cfg.id.clone());
            }
        }

        pending.push(PendingItem {
            session: cfg,
            jump_ref,
        });
    }

    // Second pass: resolve SSH/SFTP jumpServer UUIDs / labels to imported SSH session IDs.
    // Unresolved or self-referencing jumps are rejected so they NEVER silently degrade to direct!
    for mut item in pending {
        if item.session.protocol.is_ssh_family() && !item.jump_ref.is_empty() {
            let resolved = uuid_to_ssh_id
                .get(&item.jump_ref)
                .or_else(|| label_to_ssh_id.get(&item.jump_ref))
                .cloned();
            match resolved {
                Some(target_id) if target_id != item.session.id => {
                    item.session.jump_session_id = Some(target_id);
                }
                _ => {
                    result.skipped_invalid += 1;
                    result.warnings.push(format!(
                        "Skipped {}: invalid or missing SSH jump server ({}).",
                        item.session.name, item.jump_ref
                    ));
                    result.skipped_items.push(WindTermSkippedItem {
                        name: item.session.name.clone(),
                        protocol_label: item.session.protocol.label().to_string(),
                        host: format!("{}:{}", item.session.host, item.session.port),
                        reason: format!(
                            "无法解析跳板机 '{}'，已跳过以阻止降级为直连",
                            item.jump_ref
                        ),
                    });
                    continue;
                }
            }
        }

        if item.session.protocol == Protocol::Vnc {
            result.unsupported_connect_items.push(WindTermSkippedItem {
                name: item.session.name.clone(),
                protocol_label: "VNC".to_string(),
                host: format!("{}:{}", item.session.host, item.session.port),
                reason: "VNC 客户端暂未内置（计划于 M15 支持），已保留解析结果，当前不写入连接库"
                    .to_string(),
            });
        } else {
            result.writable_sessions.push(item.session.clone());
        }
        result.sessions.push(item.session);
    }

    result
}

/// Parse WindTerm JSON text (array, `{"sessions": [...]}`, or single object; UTF-8 BOM supported).
pub fn parse_windterm_json_str(content: &str) -> WindTermParseResult {
    match extract_session_array(content) {
        Ok(arr) => parse_windterm_session_array(&arr),
        Err(err) => WindTermParseResult {
            warnings: vec![err],
            ..Default::default()
        },
    }
}

/// Parse WindTerm JSON raw bytes (UTF-8 with optional BOM).
pub fn parse_windterm_json_bytes(bytes: &[u8]) -> WindTermParseResult {
    let text = String::from_utf8_lossy(bytes);
    parse_windterm_json_str(&text)
}

/// Backwards-compatible helper returning all parsed `SessionConfig` entries (matching C++ `ParseResult::sessions`).
pub fn parse_windterm_sessions_json(content: &str) -> Result<Vec<SessionConfig>, ImportError> {
    let clean = content.strip_prefix('\u{feff}').unwrap_or(content).trim();
    let val: Value = serde_json::from_str(clean)?;
    let arr = match val {
        Value::Array(arr) => arr,
        Value::Object(mut map) => {
            if let Some(Value::Array(arr)) = map.remove("sessions") {
                arr
            } else if map.contains_key("session.protocol") || map.contains_key("session.target") {
                vec![Value::Object(map)]
            } else {
                return Ok(Vec::new());
            }
        }
        _ => return Ok(Vec::new()),
    };
    Ok(parse_windterm_session_array(&arr).sessions)
}

/// Discover WindTerm session files from either a single file or a WindTerm profile/install directory.
/// Skips `system.sessions`, `default.sessions`, and `backup`/`backups`/`cache`/`tmp`/`temp` directories.
pub fn discover_windterm_session_files(input_path: &Path) -> Vec<PathBuf> {
    if !input_path.exists() {
        return Vec::new();
    }
    if input_path.is_file() {
        return vec![std::fs::canonicalize(input_path).unwrap_or_else(|_| input_path.to_path_buf())];
    }

    let mut files = Vec::new();
    let mut seen = HashSet::new();
    let root_canon = std::fs::canonicalize(input_path).unwrap_or_else(|_| input_path.to_path_buf());
    walk_windterm_dir(&root_canon, &root_canon, &mut seen, &mut files);
    files.sort();
    files
}

fn walk_windterm_dir(
    root: &Path,
    dir: &Path,
    seen: &mut HashSet<PathBuf>,
    out: &mut Vec<PathBuf>,
) {
    let Ok(entries) = std::fs::read_dir(dir) else {
        return;
    };
    let mut child_paths: Vec<PathBuf> = entries.flatten().map(|e| e.path()).collect();
    child_paths.sort();

    for path in child_paths {
        if path.is_dir() {
            let dir_name = path
                .file_name()
                .and_then(|s| s.to_str())
                .unwrap_or("")
                .to_ascii_lowercase();
            if matches!(
                dir_name.as_str(),
                "backup" | "backups" | "cache" | "tmp" | "temp"
            ) {
                continue;
            }
            walk_windterm_dir(root, &path, seen, out);
        } else if path.is_file() {
            let fname = path
                .file_name()
                .and_then(|s| s.to_str())
                .unwrap_or("")
                .to_ascii_lowercase();
            if fname == "system.sessions" || fname == "default.sessions" {
                continue;
            }
            if fname == "user.sessions" || fname.ends_with(".sessions") {
                let canon = std::fs::canonicalize(&path).unwrap_or(path);
                if seen.insert(canon.clone()) {
                    out.push(canon);
                }
            }
        }
    }
}

/// Parse one or more WindTerm session files from a file path or directory path.
/// Merges JSON arrays across all discovered files so `jumpServer` UUIDs resolve across files.
pub fn parse_windterm_from_path(input_path: &Path) -> WindTermParseResult {
    let files = discover_windterm_session_files(input_path);
    if files.is_empty() {
        return WindTermParseResult {
            warnings: vec![
                "No WindTerm session files (user.sessions) found at path.".to_string(),
            ],
            ..Default::default()
        };
    }

    let mut merged: Vec<Value> = Vec::new();
    let mut warnings: Vec<String> = Vec::new();
    let mut scanned = 0usize;

    for file_path in &files {
        match std::fs::read(file_path) {
            Ok(bytes) => {
                scanned += 1;
                let text = String::from_utf8_lossy(&bytes);
                match extract_session_array(&text) {
                    Ok(mut sub) => merged.append(&mut sub),
                    Err(e) => {
                        let label = file_path
                            .file_name()
                            .and_then(|s| s.to_str())
                            .unwrap_or("sessions");
                        warnings.push(format!("{label}: {e}"));
                    }
                }
            }
            Err(e) => warnings.push(format!("{}: {e}", file_path.display())),
        }
    }

    let mut combined = parse_windterm_session_array(&merged);
    combined.files_scanned = scanned;
    combined.warnings.extend(warnings);
    combined
}

/// Search common WindTerm installation/profile directories on the local machine.
pub fn find_default_windterm_session_files() -> Vec<PathBuf> {
    let mut candidate_roots: Vec<PathBuf> = Vec::new();
    let home_dir = std::env::var_os("USERPROFILE")
        .or_else(|| std::env::var_os("HOME"))
        .map(PathBuf::from);
    if let Some(home) = home_dir {
        candidate_roots.push(home.join(".wind"));
        candidate_roots.push(home.join("Documents").join("WindTerm"));
        candidate_roots.push(home.join("AppData").join("Roaming").join("WindTerm"));
        candidate_roots.push(home.join("AppData").join("Local").join("WindTerm"));
        for scan_dir in [home.clone(), home.join("Desktop")] {
            collect_windterm_named_dirs(&scan_dir, &mut candidate_roots);
        }
    }
    #[cfg(windows)]
    {
        for root in [
            PathBuf::from("C:/Program Files"),
            PathBuf::from("C:/Program Files (x86)"),
            PathBuf::from("D:/"),
        ] {
            collect_windterm_named_dirs(&root, &mut candidate_roots);
        }
    }

    let mut found = Vec::new();
    let mut seen = HashSet::new();
    for root in candidate_roots {
        if !root.exists() {
            continue;
        }
        for file in discover_windterm_session_files(&root) {
            if seen.insert(file.clone()) {
                found.push(file);
            }
        }
    }
    found
}

fn collect_windterm_named_dirs(parent: &Path, out: &mut Vec<PathBuf>) {
    let Ok(entries) = std::fs::read_dir(parent) else {
        return;
    };
    for entry in entries.flatten() {
        let p = entry.path();
        if p.is_dir() {
            if let Some(name) = p.file_name().and_then(|s| s.to_str()) {
                if name.to_ascii_lowercase().starts_with("windterm") {
                    out.push(p);
                }
            }
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::legacy::{resolve_import_duplicates, DuplicatePolicy};
    use uuid::Uuid;

    const FIRST_10_RECORDS_JSON: &str = r#"[
      {
        "session.uuid": "{11111111-1111-1111-1111-111111111111}",
        "session.label": "Bastion-01",
        "session.group": "/Production/Core",
        "session.protocol": "SSH",
        "session.target": "ops@10.0.0.10:2222",
        "session.description": "Primary jump host",
        "terminal.encoding": "UTF-8"
      },
      {
        "session.uuid": "{22222222-2222-2222-2222-222222222222}",
        "session.label": "App-GBK",
        "session.group": "\\Production\\Apps\\",
        "session.protocol": "SSH2",
        "session.target": "deploy@10.0.1.20",
        "session.port": 2200,
        "session.jumpServer": "{11111111-1111-1111-1111-111111111111}",
        "session.note": "Legacy GBK service",
        "terminal.encoding": "GB18030"
      },
      {
        "session.label": "Files-SFTP",
        "session.group": ["Team", "Storage"],
        "session.protocol": "SFTP",
        "session.jumpServer": "{11111111-1111-1111-1111-111111111111}",
        "session.target": "sftp://fileadm@10.0.2.30:2223/data"
      },
      {
        "session.label": "Switch-Telnet",
        "session.protocol": "Telnet",
        "session.target": "192.168.1.254"
      },
      {
        "session.label": "Legacy-RLogin",
        "session.protocol": "RLogin",
        "session.target": "admin@192.168.2.5"
      },
      {
        "session.label": "Win-RDP",
        "session.protocol": "RDP",
        "session.target": "Administrator@10.1.1.50"
      },
      {
        "session.label": "Desktop-VNC",
        "session.protocol": "VNC",
        "session.target": "10.1.1.60:5901"
      },
      {
        "session.label": "Cisco-Console",
        "session.group": "Network/Serial",
        "session.protocol": "Serial",
        "session.target": "COM5",
        "serial.baudRate": 115200,
        "serial.dataBits": 8,
        "serial.parity": "Even",
        "serial.stopBits": "2",
        "serial.flowControl": "RTS/CTS"
      },
      {
        "session.label": "Local PowerShell",
        "session.protocol": "Shell",
        "session.target": "powershell.exe"
      },
      {
        "session.label": "FolderOnly",
        "session.group": "Production"
      }
    ]"#;

    #[test]
    fn m8_1a_1b_multi_protocol_first_10_records_parity() {
        let res = parse_windterm_json_str(FIRST_10_RECORDS_JSON);
        assert!(res.warnings.is_empty(), "warnings: {:?}", res.warnings);
        assert_eq!(res.total_entries, 10);
        assert_eq!(res.sessions.len(), 8);
        assert_eq!(res.writable_sessions.len(), 7, "VNC held out of writable until M15");
        assert_eq!(res.unsupported_connect_items.len(), 1);
        assert_eq!(res.unsupported_connect_items[0].name, "Desktop-VNC");
        assert_eq!(res.unsupported_connect_items[0].protocol_label, "VNC");
        assert_eq!(res.skipped_local_or_unsupported, 2);
        assert_eq!(res.skipped_invalid, 0);
        assert_eq!(res.skipped_items.len(), 2);

        // h0: Bastion-01
        let h0 = &res.sessions[0];
        assert_eq!(h0.protocol, Protocol::Ssh);
        assert_eq!(h0.name, "Bastion-01");
        assert_eq!(h0.group, "Production/Core");
        assert_eq!(h0.username, "ops");
        assert_eq!(h0.host, "10.0.0.10");
        assert_eq!(h0.port, 2222);
        assert_eq!(h0.description, "Primary jump host");
        assert!(h0.encrypted_password.is_none());
        assert_eq!(h0.encoding, "UTF-8");

        // h1: App-GBK
        let h1 = &res.sessions[1];
        assert_eq!(h1.protocol, Protocol::Ssh);
        assert_eq!(h1.group, "Production/Apps");
        assert_eq!(h1.username, "deploy");
        assert_eq!(h1.host, "10.0.1.20");
        assert_eq!(h1.port, 2200);
        assert_eq!(h1.jump_session_id.as_deref(), Some(h0.id.as_str()));
        assert_eq!(h1.description, "Legacy GBK service");
        assert_eq!(h1.encoding, "GB18030");

        // h2: Files-SFTP preserves SFTP-only intent and jump server
        let h2 = &res.sessions[2];
        assert_eq!(h2.protocol, Protocol::Sftp);
        assert_eq!(h2.group, "Team/Storage");
        assert_eq!(h2.username, "fileadm");
        assert_eq!(h2.host, "10.0.2.30");
        assert_eq!(h2.port, 2223);
        assert_eq!(h2.jump_session_id.as_deref(), Some(h0.id.as_str()));

        // h3: Switch-Telnet
        let h3 = &res.sessions[3];
        assert_eq!(h3.protocol, Protocol::Telnet);
        assert_eq!(h3.host, "192.168.1.254");
        assert_eq!(h3.port, 23);
        assert_eq!(h3.username, "");
        assert_eq!(h3.group, "Default");

        // h4: Legacy-RLogin
        let h4 = &res.sessions[4];
        assert_eq!(h4.protocol, Protocol::RLogin);
        assert_eq!(h4.username, "admin");
        assert_eq!(h4.host, "192.168.2.5");
        assert_eq!(h4.port, 513);

        // h5: Win-RDP
        let h5 = &res.sessions[5];
        assert_eq!(h5.protocol, Protocol::Rdp);
        assert_eq!(h5.username, "Administrator");
        assert_eq!(h5.host, "10.1.1.50");
        assert_eq!(h5.port, 3389);

        // h6: Desktop-VNC parsed accurately as VNC (never coerced to SSH)
        let h6 = &res.sessions[6];
        assert_eq!(h6.protocol, Protocol::Vnc);
        assert_eq!(h6.host, "10.1.1.60");
        assert_eq!(h6.port, 5901);
        assert_eq!(h6.username, "");

        // h7: Cisco-Console
        let h7 = &res.sessions[7];
        assert_eq!(h7.protocol, Protocol::Serial);
        assert_eq!(h7.group, "Network/Serial");
        assert_eq!(h7.serial.port_name, "COM5");
        assert_eq!(h7.port, 0);
        assert_eq!(h7.serial.baud_rate, 115200);
        assert_eq!(h7.serial.data_bits, 8);
        assert_eq!(h7.serial.parity, SerialParity::Even);
        assert_eq!(h7.serial.stop_bits, 2);
        assert_eq!(h7.serial.flow_control, SerialFlowControl::Hardware);

        // Preview retains counts & unsupported VNC reason
        let preview = res.to_import_preview("fixture.json");
        assert_eq!(preview.parsed_count, 8);
        assert_eq!(preview.sessions.len(), 7);
        assert_eq!(preview.unsupported_items.len(), 1);
        assert_eq!(preview.skipped_items.len(), 2);
    }

    #[test]
    fn m8_1c_bom_wrapper_email_user_ipv6_encrypted_user_duplicates_and_precedence() {
        let mut raw = String::from("\u{feff}");
        raw.push_str(
            r#"{
              "sessions": [
                {
                  "session.label": "Web",
                  "session.protocol": "SSH",
                  "session.target": "alice@corp.example@10.20.30.40:2202",
                  "session.user": "should_not_override_target_user"
                },
                {
                  "session.label": "Web",
                  "session.protocol": "SSH",
                  "session.target": "[2001:db8::1]:2222",
                  "session.port": 2299,
                  "session.user": "root"
                },
                {
                  "session.protocol": "SSH",
                  "session.target": "2001:db8::2",
                  "session.port": 99999,
                  "session.user": "$2a$10$encryptedBlobShouldBeIgnored1234567890"
                },
                {
                  "session.label": "NoHostInvalid",
                  "session.protocol": "SSH",
                  "session.target": ""
                }
              ]
            }"#,
        );
        let res = parse_windterm_json_str(&raw);
        assert!(res.warnings.is_empty());
        assert_eq!(res.sessions.len(), 3);
        assert_eq!(res.skipped_invalid, 1);

        assert_eq!(res.sessions[0].name, "Web");
        assert_eq!(res.sessions[0].username, "alice@corp.example");
        assert_eq!(res.sessions[0].host, "10.20.30.40");
        assert_eq!(res.sessions[0].port, 2202);

        // Explicit valid session.port overrides target port; duplicate label disambiguated
        assert_eq!(res.sessions[1].name, "Web (2)");
        assert_eq!(res.sessions[1].host, "2001:db8::1");
        assert_eq!(res.sessions[1].port, 2299);
        assert_eq!(res.sessions[1].username, "root");

        // Out-of-range port 99999 ignored -> default 22; encrypted user ignored; bare IPv6 preserved
        assert_eq!(res.sessions[2].host, "2001:db8::2");
        assert_eq!(res.sessions[2].port, 22);
        assert_eq!(res.sessions[2].username, "");
        assert_eq!(res.sessions[2].name, "2001:db8::2");
    }

    #[test]
    fn m8_1c_unresolved_jump_blocked_and_term_type_mapping() {
        let res = parse_windterm_json_str(
            r#"[
                {"session.protocol":"SFTP","session.target":"files","session.jumpServer":"missing"},
                {"session.protocol":"SSH","session.target":"jump","session.label":"Bastion","terminal.term":" MyTerm "},
                {"session.protocol":"SFTP","session.target":"private","session.jumpServer":"Bastion"},
                {"session.protocol":"SSH","session.target":"10.2.2.2","session.label":"WT-VT220","terminal.term":"VT220"},
                {"session.protocol":"Telnet","session.target":"10.2.2.3","session.label":"WT-Default","terminal.term":"Default"}
            ]"#,
        );
        assert_eq!(res.skipped_invalid, 1);
        assert_eq!(res.warnings.len(), 1);
        assert_eq!(res.sessions.len(), 4);

        let bastion = res.sessions.iter().find(|s| s.name == "Bastion").unwrap();
        let private = res.sessions.iter().find(|s| s.name == "private").unwrap();
        assert_eq!(bastion.term_type, "MyTerm");
        assert_eq!(private.protocol, Protocol::Sftp);
        assert_eq!(private.jump_session_id.as_deref(), Some(bastion.id.as_str()));

        let vt220 = res.sessions.iter().find(|s| s.name == "WT-VT220").unwrap();
        assert_eq!(vt220.term_type, "vt220");
        let def = res.sessions.iter().find(|s| s.name == "WT-Default").unwrap();
        assert!(def.inherits_global_term_type());
        assert_eq!(def.effective_term_type(""), "xterm");
    }

    #[test]
    fn m8_1c_directory_discovery_cross_file_jump_and_malformed_json() {
        let base = std::env::temp_dir().join(format!("fosterm_wt_dir_{}", Uuid::new_v4().simple()));
        let term_dir = base.join("profiles").join("default.v10").join("terminal");
        std::fs::create_dir_all(term_dir.join("user.sessions.d")).unwrap();
        std::fs::create_dir_all(term_dir.join("backup")).unwrap();

        std::fs::write(
            term_dir.join("user.sessions"),
            r#"[{"session.uuid":"u-jump","session.label":"JumpMain","session.protocol":"SSH","session.target":"jump@10.9.0.1"}]"#,
        )
        .unwrap();
        std::fs::write(
            term_dir.join("user.sessions.d").join("extra.sessions"),
            r#"[{"session.label":"BehindJump","session.protocol":"SSH","session.target":"app@10.9.0.2","session.jumpServer":"u-jump"}]"#,
        )
        .unwrap();
        std::fs::write(
            term_dir.join("system.sessions"),
            r#"[{"session.label":"SystemIgnored","session.protocol":"SSH","session.target":"1.1.1.1"}]"#,
        )
        .unwrap();
        std::fs::write(
            term_dir.join("backup").join("user.sessions"),
            r#"[{"session.label":"BackupIgnored","session.protocol":"SSH","session.target":"2.2.2.2"}]"#,
        )
        .unwrap();

        let discovered = discover_windterm_session_files(&base);
        assert_eq!(discovered.len(), 2);

        let dir_res = parse_windterm_from_path(&base);
        let _ = std::fs::remove_dir_all(&base);

        assert!(dir_res.warnings.is_empty(), "warnings: {:?}", dir_res.warnings);
        assert_eq!(dir_res.files_scanned, 2);
        assert_eq!(dir_res.sessions.len(), 2);
        let jump_main = dir_res.sessions.iter().find(|s| s.name == "JumpMain").unwrap();
        let behind = dir_res.sessions.iter().find(|s| s.name == "BehindJump").unwrap();
        assert_eq!(behind.jump_session_id.as_deref(), Some(jump_main.id.as_str()));

        let bad = parse_windterm_json_str("{not valid json");
        assert!(bad.sessions.is_empty());
        assert!(!bad.warnings.is_empty());
    }

    #[test]
    fn m8_1c_conflict_policy_preserves_jump_and_avoids_stealing_incoming_names() {
        let bastion = SessionConfig::new_ssh("Bastion", "10.0.0.1", 22, "ops");
        let bastion2 = SessionConfig::new_ssh("Bastion (2)", "10.0.0.2", 22, "ops");
        let mut app = SessionConfig::new_ssh("App", "10.0.0.3", 22, "deploy");
        app.jump_session_id = Some(bastion.id.clone());

        let incoming = vec![bastion.clone(), bastion2, app];
        let existing: HashSet<String> = ["Bastion".to_string()].into_iter().collect();

        // Skip policy skips existing Bastion, keeps Bastion (2) and App
        let skip_plan = resolve_import_duplicates(&incoming, &existing, DuplicatePolicy::Skip);
        assert_eq!(skip_plan.skipped_duplicates, vec!["Bastion".to_string()]);
        assert_eq!(skip_plan.to_insert.len(), 2);
        // App keeps pointing to skipped bastion.id, so ssh_route blocks direct connection rather than
        // binding to an unrelated pre-existing "Bastion" session.
        let skipped_app = skip_plan.to_insert.iter().find(|s| s.name == "App").unwrap();
        assert_eq!(skipped_app.jump_session_id.as_deref(), Some(bastion.id.as_str()));
        assert!(skipped_app.ssh_route(&skip_plan.to_insert).is_err());

        // Rename policy renames Bastion -> Bastion (3) without stealing Bastion (2), preserving App -> Bastion (3)
        let rename_plan = resolve_import_duplicates(&incoming, &existing, DuplicatePolicy::Rename);
        assert_eq!(rename_plan.to_insert.len(), 3);
        assert_eq!(rename_plan.to_insert[0].name, "Bastion (3)");
        assert_eq!(rename_plan.to_insert[1].name, "Bastion (2)");
        assert_eq!(rename_plan.to_insert[2].name, "App");
        let route = rename_plan.to_insert[2]
            .ssh_route(&rename_plan.to_insert)
            .expect("renamed bastion route must stay intact");
        assert_eq!(route.len(), 2);
        assert_eq!(route[1].name, "Bastion (3)");
    }
}
