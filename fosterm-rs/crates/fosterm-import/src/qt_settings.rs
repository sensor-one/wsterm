//! Qt 5 QDataStream (big endian) and the Qt 4.0 stream used by QSettings INI (`FOSTerm.cfg`).

use base64::{engine::general_purpose::STANDARD, Engine};
use fosterm_core::{map_external_term_type, AppLanguage, QuickCommand};
use std::{collections::HashMap, path::Path};

pub type Values = HashMap<String, String>;

#[derive(Debug, Clone, PartialEq)]
enum QtValue {
    Bool(bool),
    Int(i64),
    Double(f64),
    Str(String),
    Bytes(Vec<u8>),
    Map(HashMap<String, QtValue>),
    List(Vec<QtValue>),
}

impl QtValue {
    fn as_str(&self) -> Option<&str> {
        match self {
            QtValue::Str(s) => Some(s.as_str()),
            _ => None,
        }
    }

    fn as_bool(&self) -> Option<bool> {
        match self {
            QtValue::Bool(b) => Some(*b),
            QtValue::Int(i) => Some(*i != 0),
            QtValue::Str(s) => match s.trim().to_ascii_lowercase().as_str() {
                "true" | "1" | "yes" => Some(true),
                "false" | "0" | "no" => Some(false),
                _ => None,
            },
            _ => None,
        }
    }

    fn as_i64(&self) -> Option<i64> {
        match self {
            QtValue::Int(i) => Some(*i),
            QtValue::Double(d) => Some(*d as i64),
            QtValue::Str(s) => s.trim().parse::<i64>().ok(),
            _ => None,
        }
    }

    fn as_f64(&self) -> Option<f64> {
        match self {
            QtValue::Double(d) => Some(*d),
            QtValue::Int(i) => Some(*i as f64),
            QtValue::Str(s) => s.trim().parse::<f64>().ok(),
            _ => None,
        }
    }
}

#[derive(Debug, Clone, Default, PartialEq)]
pub struct LegacyPreferences {
    pub quick_cmd_button_width: Option<u32>,
    pub show_quick_cmd_bar: Option<bool>,
    pub default_term_type: Option<String>,
    pub font_family: Option<String>,
    pub font_size: Option<f32>,
    pub scrollback_lines: Option<usize>,
    pub language: Option<AppLanguage>,
}

impl LegacyPreferences {
    pub fn is_empty(&self) -> bool {
        self.quick_cmd_button_width.is_none()
            && self.show_quick_cmd_bar.is_none()
            && self.default_term_type.is_none()
            && self.font_family.is_none()
            && self.font_size.is_none()
            && self.scrollback_lines.is_none()
            && self.language.is_none()
    }
}

#[derive(Debug, Clone, Default)]
pub struct LegacyCfgData {
    pub session_groups: Values,
    pub quick_commands: Vec<QuickCommand>,
    pub preferences: LegacyPreferences,
    pub warnings: Vec<String>,
}

struct Reader<'a>(&'a [u8]);

impl<'a> Reader<'a> {
    fn take(&mut self, n: usize) -> Option<&'a [u8]> {
        let bytes = self.0.get(..n)?;
        self.0 = &self.0[n..];
        Some(bytes)
    }

    fn u8(&mut self) -> Option<u8> {
        Some(self.take(1)?[0])
    }

    fn number(&mut self) -> Option<u32> {
        Some(u32::from_be_bytes(self.take(4)?.try_into().ok()?))
    }

    fn i32(&mut self) -> Option<i32> {
        Some(i32::from_be_bytes(self.take(4)?.try_into().ok()?))
    }

    fn i64(&mut self) -> Option<i64> {
        Some(i64::from_be_bytes(self.take(8)?.try_into().ok()?))
    }

    fn f64(&mut self) -> Option<f64> {
        Some(f64::from_be_bytes(self.take(8)?.try_into().ok()?))
    }

    fn bytes(&mut self) -> Option<&'a [u8]> {
        let size = self.number()?;
        self.take(if size == u32::MAX { 0 } else { size as usize })
    }

    fn text(&mut self) -> Option<String> {
        let bytes = self.bytes()?;
        if bytes.len() % 2 != 0 {
            return None;
        }
        let units: Vec<_> = bytes
            .chunks_exact(2)
            .map(|p| u16::from_be_bytes([p[0], p[1]]))
            .collect();
        String::from_utf16(&units).ok()
    }

    fn variant(&mut self, null_flag: bool) -> Option<QtValue> {
        let ty = self.number()?;
        if null_flag {
            self.take(1)?;
        }
        self.value_by_type(ty, null_flag)
    }

    fn value_by_type(&mut self, ty: u32, null_flag: bool) -> Option<QtValue> {
        match ty {
            1 => Some(QtValue::Bool(self.u8()? != 0)),
            2 => Some(QtValue::Int(self.i32()? as i64)),
            3 => Some(QtValue::Int(self.number()? as i64)),
            4 => Some(QtValue::Int(self.i64()?)),
            5 => Some(QtValue::Int(self.i64()?)),
            6 => Some(QtValue::Double(self.f64()?)),
            8 => Some(QtValue::Map(self.rich_map(null_flag)?)),
            9 => {
                let count = self.number()?;
                if count > 10_000 {
                    return None;
                }
                let mut list = Vec::with_capacity(count as usize);
                for _ in 0..count {
                    list.push(self.variant(null_flag)?);
                }
                Some(QtValue::List(list))
            }
            10 => Some(QtValue::Str(self.text()?)),
            12 => Some(QtValue::Bytes(self.bytes()?.to_vec())),
            _ => None, // Unsupported variant: never guess the next field offset.
        }
    }

    fn rich_map(&mut self, null_flag: bool) -> Option<HashMap<String, QtValue>> {
        let count = self.number()?;
        if count > 10_000 {
            return None;
        }
        let mut values = HashMap::new();
        for _ in 0..count {
            let key = self.text()?;
            let val = self.variant(null_flag)?;
            values.insert(key, val);
        }
        Some(values)
    }

    fn string_map(&mut self, null_flag: bool) -> Option<Values> {
        let rich = self.rich_map(null_flag)?;
        let mut out = Values::new();
        for (k, v) in rich {
            if let QtValue::Str(s) = v {
                out.insert(k, s);
            }
        }
        Some(out)
    }
}

/// Decode Qt 5 `HostInfo::configureToBase64` (`"1:<base64>"`) and return the `Winterminal` map.
pub fn terminal(encoded: &str) -> Option<Values> {
    let data = STANDARD.decode(encoded.strip_prefix("1:")?).ok()?;
    let mut stream = Reader(&data);
    for _ in 0..stream.number()? {
        let name = stream.text()?;
        let fields = stream.string_map(true)?;
        if name == "Winterminal" {
            return Some(fields);
        }
    }
    Some(Values::new())
}

fn decode_base64_variant_map(encoded: &str) -> Option<HashMap<String, QtValue>> {
    let trimmed = encoded.trim().trim_matches('"');
    if trimmed.is_empty() {
        return None;
    }
    let data = STANDARD.decode(trimmed).ok()?;
    // Try Qt 5 QDataStream (with is_null byte) first, then Qt 4.0 stream (without is_null byte)
    for null_flag in [true, false] {
        let mut stream = Reader(&data);
        if let Some(QtValue::Map(m)) = stream.variant(null_flag) {
            return Some(m);
        }
    }
    None
}

fn ini_variant(raw: &str) -> Option<Vec<u8>> {
    let mut input = raw
        .trim_matches('"')
        .strip_prefix("@Variant(")?
        .strip_suffix(')')?
        .bytes()
        .peekable();
    let mut bytes = Vec::new();
    while let Some(b) = input.next() {
        if b != b'\\' {
            bytes.push(b);
            continue;
        }
        bytes.push(match input.next()? {
            b'0' => 0,
            b'a' => 7,
            b'b' => 8,
            b'f' => 12,
            b'n' => 10,
            b'r' => 13,
            b't' => 9,
            b'v' => 11,
            b'x' => {
                let mut n = (input.next()? as char).to_digit(16)? as u8;
                if let Some(d) = input.peek().and_then(|c| (*c as char).to_digit(16)) {
                    input.next();
                    n = n * 16 + d as u8;
                }
                n
            }
            c => c,
        });
    }
    Some(bytes)
}

fn quick_command_from_qt_map(m: &HashMap<String, QtValue>, sort_order: i32) -> Option<QuickCommand> {
    let label = m.get("label").and_then(QtValue::as_str).unwrap_or("").trim();
    let command = m.get("command").and_then(QtValue::as_str).unwrap_or("");
    if label.is_empty() && command.is_empty() {
        return None;
    }
    let group = m
        .get("group")
        .and_then(QtValue::as_str)
        .map(str::trim)
        .filter(|s| !s.is_empty())
        .unwrap_or("Default");
    let mut qc = QuickCommand::new(group, label, command);
    if let Some(id) = m.get("id").and_then(QtValue::as_str).map(str::trim) {
        if !id.is_empty() {
            qc.id = id.to_string();
        }
    }
    if let Some(color) = m.get("color").and_then(QtValue::as_str).map(str::trim) {
        qc.color = color.to_string();
    }
    qc.auto_enter = m
        .get("appendEnter")
        .and_then(QtValue::as_bool)
        .unwrap_or(true);
    qc.parse_escapes = m
        .get("parseEscapes")
        .and_then(QtValue::as_bool)
        .unwrap_or(true);
    qc.securecrt_mode = m
        .get("crtEscapes")
        .and_then(QtValue::as_bool)
        .unwrap_or(false);
    qc.sort_order = sort_order;
    Some(qc)
}

fn parse_ini_cfg_text(text: &str, file_label: &str) -> LegacyCfgData {
    let mut out = LegacyCfgData::default();
    let mut section = String::new();

    for raw_line in text.lines() {
        let line = raw_line.trim().trim_start_matches('\u{feff}');
        if line.is_empty() || line.starts_with('#') || line.starts_with(';') {
            continue;
        }
        if line.starts_with('[') && line.ends_with(']') {
            section = line[1..line.len() - 1].trim().to_string();
            continue;
        }
        let Some((k, v)) = line.split_once('=') else {
            continue;
        };
        let key = k.trim();
        let val = v.trim();

        match (section.as_str(), key) {
            ("quickCommandBar", "sessionGroups") => {
                let parsed = ini_variant(val).and_then(|data| {
                    let mut stream = Reader(&data);
                    if stream.number()? != 8 {
                        return None;
                    }
                    stream.string_map(false)
                });
                match parsed {
                    Some(map) => out.session_groups = map,
                    None => out
                        .warnings
                        .push(format!("{file_label} 快捷命令分组映射格式无法解析")),
                }
            }
            ("quickCommandBar", "items") => {
                if val.starts_with("@Variant(") || val.starts_with("\"@Variant(") {
                    let parsed = ini_variant(val).and_then(|data| {
                        let mut stream = Reader(&data);
                        match stream.variant(false)? {
                            QtValue::List(items) => Some(items),
                            _ => None,
                        }
                    });
                    match parsed {
                        Some(items) => {
                            for (idx, item) in items.into_iter().enumerate() {
                                if let QtValue::Map(m) = item {
                                    if let Some(qc) = quick_command_from_qt_map(&m, idx as i32) {
                                        out.quick_commands.push(qc);
                                    }
                                }
                            }
                        }
                        None => out
                            .warnings
                            .push(format!("{file_label} 快捷命令列表格式无法解析")),
                    }
                } else if let Ok(serde_json::Value::Array(arr)) = serde_json::from_str(val) {
                    for (idx, item) in arr.iter().enumerate() {
                        let label = item.get("label").and_then(|x| x.as_str()).unwrap_or("").trim();
                        let command = item.get("command").and_then(|x| x.as_str()).unwrap_or("");
                        if label.is_empty() && command.is_empty() {
                            continue;
                        }
                        let group = item
                            .get("group")
                            .and_then(|x| x.as_str())
                            .map(str::trim)
                            .filter(|s| !s.is_empty())
                            .unwrap_or("Default");
                        let mut qc = QuickCommand::new(group, label, command);
                        qc.color = item
                            .get("color")
                            .and_then(|x| x.as_str())
                            .unwrap_or("")
                            .trim()
                            .to_string();
                        qc.auto_enter = item
                            .get("appendEnter")
                            .and_then(|x| x.as_bool())
                            .unwrap_or(true);
                        qc.parse_escapes = item
                            .get("parseEscapes")
                            .and_then(|x| x.as_bool())
                            .unwrap_or(true);
                        qc.securecrt_mode = item
                            .get("crtEscapes")
                            .and_then(|x| x.as_bool())
                            .unwrap_or(false);
                        qc.sort_order = idx as i32;
                        out.quick_commands.push(qc);
                    }
                }
            }
            ("quickCommandBar", "buttonWidth") => {
                if let Ok(w) = val.parse::<u32>() {
                    if w == 0 || (24..=300).contains(&w) {
                        out.preferences.quick_cmd_button_width = Some(w);
                    }
                }
            }
            ("quickCommandBar", "visible") => {
                let low = val.to_ascii_lowercase();
                if low == "true" || low == "1" {
                    out.preferences.show_quick_cmd_bar = Some(true);
                } else if low == "false" || low == "0" {
                    out.preferences.show_quick_cmd_bar = Some(false);
                }
            }
            ("language", "fileName") => {
                let low = val.trim_matches('"').to_ascii_lowercase();
                if low.contains("zh") || low.contains("cn") {
                    out.preferences.language = Some(AppLanguage::ZhCn);
                } else if low.contains("en") {
                    out.preferences.language = Some(AppLanguage::EnUs);
                }
            }
            ("property", "ttyDefault") => {
                if let Some(map) = decode_base64_variant_map(val) {
                    if let Some(term) = map
                        .get("termType")
                        .and_then(QtValue::as_str)
                        .and_then(map_external_term_type)
                    {
                        out.preferences.default_term_type = Some(term);
                    }
                    if let Some(font) = map
                        .get("fontName")
                        .or_else(|| map.get("fontFamily"))
                        .and_then(QtValue::as_str)
                        .map(str::trim)
                        .filter(|s| !s.is_empty())
                    {
                        out.preferences.font_family = Some(font.to_string());
                    }
                    if let Some(sz) = map.get("fontSize").and_then(QtValue::as_f64) {
                        if (6.0..=48.0).contains(&sz) {
                            out.preferences.font_size = Some(sz as f32);
                        }
                    }
                    if let Some(hist) = map
                        .get("historySize")
                        .or_else(|| map.get("scrollbackLines"))
                        .and_then(QtValue::as_i64)
                    {
                        if (100..=500_000).contains(&hist) {
                            out.preferences.scrollback_lines = Some(hist as usize);
                        }
                    }
                } else if !val.is_empty() {
                    out.warnings
                        .push(format!("{file_label} 的 property/ttyDefault 无法解析，已保留默认终端偏好"));
                }
            }
            _ => {}
        }
    }

    out
}

/// Read sibling `FOSTerm.cfg` / `fosterm.cfg` / `woterm.cfg` alongside `server.db`.
pub fn load_sibling_cfg(db: &Path) -> LegacyCfgData {
    for name in ["FOSTerm.cfg", "fosterm.cfg", "woterm.cfg"] {
        let path = db.with_file_name(name);
        match std::fs::read(&path) {
            Ok(data) => {
                return parse_ini_cfg_text(&String::from_utf8_lossy(&data), name);
            }
            Err(e) if e.kind() == std::io::ErrorKind::NotFound => continue,
            Err(e) => {
                return LegacyCfgData {
                    warnings: vec![format!("{name}: {e}")],
                    ..Default::default()
                };
            }
        }
    }
    LegacyCfgData::default()
}

#[cfg(test)]
mod tests {
    use super::*;

    fn encode_qt_string(buf: &mut Vec<u8>, s: &str) {
        let units: Vec<u16> = s.encode_utf16().collect();
        buf.extend_from_slice(&((units.len() * 2) as u32).to_be_bytes());
        for u in units {
            buf.extend_from_slice(&u.to_be_bytes());
        }
    }

    fn encode_qt_variant_str(buf: &mut Vec<u8>, s: &str, null_flag: bool) {
        buf.extend_from_slice(&10u32.to_be_bytes());
        if null_flag {
            buf.push(0);
        }
        encode_qt_string(buf, s);
    }

    fn encode_qt_variant_bool(buf: &mut Vec<u8>, v: bool, null_flag: bool) {
        buf.extend_from_slice(&1u32.to_be_bytes());
        if null_flag {
            buf.push(0);
        }
        buf.push(u8::from(v));
    }

    fn encode_qt_variant_int(buf: &mut Vec<u8>, v: i32, null_flag: bool) {
        buf.extend_from_slice(&2u32.to_be_bytes());
        if null_flag {
            buf.push(0);
        }
        buf.extend_from_slice(&v.to_be_bytes());
    }

    fn escape_ini_variant(bytes: &[u8]) -> String {
        let mut s = String::from("@Variant(");
        for &b in bytes {
            s.push_str(&format!("\\x{:02x}", b));
        }
        s.push(')');
        s
    }

    #[test]
    fn qt_515_host_info_and_ini() {
        let data = "1:AAAAAQAAABYAVwBpAG4AdABlAHIAbQBpAG4AYQBsAAAABAAAABIAdABlAHgAdABjAG8AZABlAGMAAAAKAAAAAAoAVQBUAEYALQA4AAAAEAB0AGUAcgBtAFQAeQBwAGUAAAAKAAAAAAoAdgB0ADEAMAAwAAAAEABmAG8AbgB0AFMAaQB6AGUAAAACAAAAAAwAAAASAGQAcgBhAGcAUABhAHMAdABlAAAAAQAB";
        let map = terminal(data).unwrap();
        assert_eq!(map["termType"], "vt100");
        assert_eq!(map["textcodec"], "UTF-8");
        assert!(terminal(&data[..30]).is_none());

        let cfg = parse_ini_cfg_text(
            r"[quickCommandBar]
sessionGroups=@Variant(\0\0\0\b\0\0\0\x2\0\0\0\x18\0s\0\x65\0s\0s\0i\0o\0n\0:\0t\0\x65\0s\0t\0\0\0\n\0\0\0\n\0L\0i\0n\0u\0x\0\0\0\x16\0s\0\x65\0s\0s\0i\0o\0n\0:\0\x61\0\x62\0\x63\0\0\0\n\0\0\0\x2~\xc4)
buttonWidth=110
visible=false
[language]
fileName=woterm_en.qm",
            "FOSTerm.cfg",
        );
        assert!(cfg.warnings.is_empty());
        assert_eq!(cfg.session_groups["session:test"], "Linux");
        assert_eq!(cfg.session_groups["session:abc"], "组");
        assert_eq!(cfg.preferences.quick_cmd_button_width, Some(110));
        assert_eq!(cfg.preferences.show_quick_cmd_bar, Some(false));
        assert_eq!(cfg.preferences.language, Some(AppLanguage::EnUs));
    }

    #[test]
    fn decodes_qt_quick_command_items_and_tty_default_preferences() {
        // Build QVariantList (type 9) with 1 QVariantMap (type 8) quick command
        let mut list_buf = Vec::new();
        list_buf.extend_from_slice(&9u32.to_be_bytes()); // QVariant::List
        list_buf.extend_from_slice(&1u32.to_be_bytes()); // 1 item
        list_buf.extend_from_slice(&8u32.to_be_bytes()); // QVariant::Map
        list_buf.extend_from_slice(&7u32.to_be_bytes()); // 7 keys
        encode_qt_string(&mut list_buf, "label");
        encode_qt_variant_str(&mut list_buf, "Show Ver", false);
        encode_qt_string(&mut list_buf, "command");
        encode_qt_variant_str(&mut list_buf, "show version", false);
        encode_qt_string(&mut list_buf, "group");
        encode_qt_variant_str(&mut list_buf, "Network", false);
        encode_qt_string(&mut list_buf, "color");
        encode_qt_variant_str(&mut list_buf, "#4ec9b0", false);
        encode_qt_string(&mut list_buf, "appendEnter");
        encode_qt_variant_bool(&mut list_buf, true, false);
        encode_qt_string(&mut list_buf, "parseEscapes");
        encode_qt_variant_bool(&mut list_buf, true, false);
        encode_qt_string(&mut list_buf, "crtEscapes");
        encode_qt_variant_bool(&mut list_buf, true, false);

        // Build base64 Qt5 QVariantMap for property/ttyDefault
        let mut tty_buf = Vec::new();
        tty_buf.extend_from_slice(&8u32.to_be_bytes()); // QVariant::Map
        tty_buf.push(0); // is_null = false
        tty_buf.extend_from_slice(&4u32.to_be_bytes());
        encode_qt_string(&mut tty_buf, "termType");
        encode_qt_variant_str(&mut tty_buf, "vt220", true);
        encode_qt_string(&mut tty_buf, "fontName");
        encode_qt_variant_str(&mut tty_buf, "Consolas", true);
        encode_qt_string(&mut tty_buf, "fontSize");
        encode_qt_variant_int(&mut tty_buf, 13, true);
        encode_qt_string(&mut tty_buf, "historySize");
        encode_qt_variant_int(&mut tty_buf, 20000, true);

        let ini = format!(
            "[quickCommandBar]\nitems={}\n[property]\nttyDefault={}\n",
            escape_ini_variant(&list_buf),
            STANDARD.encode(&tty_buf)
        );
        let cfg = parse_ini_cfg_text(&ini, "FOSTerm.cfg");
        assert!(cfg.warnings.is_empty(), "warnings: {:?}", cfg.warnings);
        assert_eq!(cfg.quick_commands.len(), 1);
        assert_eq!(cfg.quick_commands[0].label, "Show Ver");
        assert_eq!(cfg.quick_commands[0].group, "Network");
        assert_eq!(cfg.quick_commands[0].color, "#4ec9b0");
        assert!(cfg.quick_commands[0].securecrt_mode);
        assert_eq!(cfg.preferences.default_term_type.as_deref(), Some("vt220"));
        assert_eq!(cfg.preferences.font_family.as_deref(), Some("Consolas"));
        assert_eq!(cfg.preferences.font_size, Some(13.0));
        assert_eq!(cfg.preferences.scrollback_lines, Some(20000));
    }

    #[test]
    fn corrupt_cfg_variant_produces_warning_without_crashing() {
        let cfg = parse_ini_cfg_text(
            "[quickCommandBar]\nsessionGroups=@Variant(\\x00\\x00)\nitems=@Variant(\\xff)\n[property]\nttyDefault=!!!not_base64!!!\n",
            "FOSTerm.cfg",
        );
        assert_eq!(cfg.warnings.len(), 3);
        assert!(cfg.quick_commands.is_empty());
    }
}
