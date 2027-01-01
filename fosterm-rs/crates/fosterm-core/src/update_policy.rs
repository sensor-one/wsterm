//! Offline/intranet portable update channel isolation, manifest parsing, version comparison,
//! skip-version reminder policy, and SHA-256 checksum verification (Task 6.2 & M16).
//!
//! Aligned with C++ `woterm/qwoupdatepolicy.h` & `tests/test_update_policy.cpp`:
//! - Dedicated Rust update channel (`fosterm-rust-portable-win64`), never colliding with legacy C++.
//! - Strict HTTP/HTTPS scheme enforcement (`file://`, `javascript:` rejected).
//! - UTF-8 BOM stripping, relative package URL resolution, multi-version `history` filtering
//!   (`currentVersion < entry <= manifest.version`), and sibling `update.json` discovery.
//! - Mandatory 64-char hex SHA-256 verification before touching `fosterm.exe`.

use std::cmp::Ordering;
use std::path::Path;

pub const DEFAULT_INTRANET_FEED_URL: &str = "http://10.190.167.117:8081/pool/fosterm/";

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum UpdateChannel {
    RustPortableWin64,
}

impl UpdateChannel {
    pub fn id(&self) -> &'static str {
        match self {
            UpdateChannel::RustPortableWin64 => "fosterm-rust-portable-win64",
        }
    }
}

#[derive(Debug, Clone, Copy, PartialEq, Eq, PartialOrd, Ord)]
pub struct SemVer {
    pub major: u32,
    pub minor: u32,
    pub patch: u32,
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct UpdateManifest {
    pub version: String,
    pub release_date: String,
    pub package_url: String,
    pub sha256: String,
    pub size_bytes: u64,
    pub changelog_text: String,
    pub manifest_url: String,
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub enum UpdateCheckDecision {
    UpToDate,
    SkippedVersion(UpdateManifest),
    UpdateAvailable(UpdateManifest),
}

/// Normalize `" V1.2.3-rc1 "` -> `"1.2.3"` (matching C++ `QWoUpdatePolicy::normalizeVersion`).
pub fn normalize_version(raw: &str) -> String {
    let mut s = raw.trim();
    while let Some(rest) = s.strip_prefix('v').or_else(|| s.strip_prefix('V')) {
        s = rest.trim();
    }
    if let Some(idx) = s.find(['-', '+']) {
        if idx > 0 {
            s = s[..idx].trim();
        }
    }
    s.to_string()
}

fn split_version_parts(raw: &str) -> Option<Vec<u32>> {
    let norm = normalize_version(raw);
    if norm.is_empty() {
        return None;
    }
    let mut parts = Vec::new();
    for seg in norm.split('.') {
        if seg.is_empty() {
            return None;
        }
        parts.push(seg.parse::<u32>().ok()?);
    }
    if parts.is_empty() {
        None
    } else {
        Some(parts)
    }
}

/// Compare two version strings (`1.0 == 1.0.0`, `0.1.9 < 0.1.10`, `v0.1.10 == 0.1.10`).
pub fn compare_versions(a: &str, b: &str) -> Ordering {
    let pa = split_version_parts(a).unwrap_or_default();
    let pb = split_version_parts(b).unwrap_or_default();
    if pa.is_empty() && pb.is_empty() {
        return Ordering::Equal;
    }
    if pa.is_empty() {
        return Ordering::Less;
    }
    if pb.is_empty() {
        return Ordering::Greater;
    }
    let n = pa.len().max(pb.len());
    for i in 0..n {
        let va = *pa.get(i).unwrap_or(&0);
        let vb = *pb.get(i).unwrap_or(&0);
        match va.cmp(&vb) {
            Ordering::Equal => continue,
            ord => return ord,
        }
    }
    Ordering::Equal
}

/// Parse `"v0.2.0"` or `"0.2.1-rc1"` into `(major, minor, patch)`.
pub fn parse_semver(raw: &str) -> Option<SemVer> {
    let parts = split_version_parts(raw)?;
    if parts.len() < 2 || parts.len() > 3 {
        return None;
    }
    Some(SemVer {
        major: parts[0],
        minor: parts[1],
        patch: *parts.get(2).unwrap_or(&0),
    })
}

pub fn is_newer_version(current: &str, candidate: &str) -> bool {
    match (split_version_parts(current), split_version_parts(candidate)) {
        (Some(_), Some(_)) => compare_versions(candidate, current) == Ordering::Greater,
        _ => false,
    }
}

/// Evaluate whether an update manifest should notify the user, honoring skip-version suppression.
pub fn evaluate_update(
    current_version: &str,
    skipped_version: &str,
    manifest: UpdateManifest,
) -> UpdateCheckDecision {
    if !is_newer_version(current_version, &manifest.version) {
        return UpdateCheckDecision::UpToDate;
    }
    if !skipped_version.trim().is_empty()
        && compare_versions(&manifest.version, skipped_version) == Ordering::Equal
    {
        return UpdateCheckDecision::SkippedVersion(manifest);
    }
    UpdateCheckDecision::UpdateAvailable(manifest)
}

fn has_http_scheme_and_host(url: &str) -> bool {
    let lower = url.to_ascii_lowercase();
    let rest = if let Some(r) = lower.strip_prefix("http://") {
        r
    } else if let Some(r) = lower.strip_prefix("https://") {
        r
    } else {
        return false;
    };
    let host = rest.split('/').next().unwrap_or("");
    !host.is_empty() && !url.chars().any(char::is_whitespace)
}

/// Resolve an intranet feed URL into a full `latest.json` URL (matching `QWoUpdatePolicy::resolveManifestUrl`).
pub fn resolve_manifest_url(source_url: &str) -> Option<String> {
    let mut trimmed = source_url.trim().to_string();
    if trimmed.is_empty() {
        return None;
    }
    if !trimmed.contains("://") {
        trimmed = format!("http://{trimmed}");
    }
    if !has_http_scheme_and_host(&trimmed) {
        return None;
    }
    if trimmed.to_ascii_lowercase().ends_with(".json") {
        return Some(trimmed);
    }
    if !trimmed.ends_with('/') {
        trimmed.push('/');
    }
    trimmed.push_str("latest.json");
    Some(trimmed)
}

/// Resolve a relative or absolute package URL against `manifest_url` (rejects non-HTTP/HTTPS schemes).
pub fn resolve_package_url(manifest_url: &str, raw_pkg_url: &str) -> Option<String> {
    let trimmed = raw_pkg_url.trim();
    if trimmed.is_empty() || trimmed.chars().any(char::is_whitespace) {
        return None;
    }
    if trimmed.contains("://") || trimmed.to_ascii_lowercase().starts_with("javascript:") {
        return if has_http_scheme_and_host(trimmed) {
            Some(trimmed.to_string())
        } else {
            None
        };
    }
    if !has_http_scheme_and_host(manifest_url) {
        return None;
    }
    let base_dir = match manifest_url.rfind('/') {
        Some(idx) => &manifest_url[..=idx],
        None => return None,
    };
    let joined = format!("{base_dir}{}", trimmed.trim_start_matches("./"));
    if has_http_scheme_and_host(&joined) {
        Some(joined)
    } else {
        None
    }
}

/// Parse an intranet `latest.json` update manifest (handles UTF-8 BOM, array/string changelog,
/// and multi-version `history` filtering strictly matching `QWoUpdatePolicy::parseManifestJson`).
pub fn parse_manifest_json(
    raw_bytes: &[u8],
    manifest_url: &str,
    current_version: &str,
) -> Result<UpdateManifest, String> {
    let clean = raw_bytes.strip_prefix(b"\xEF\xBB\xBF").unwrap_or(raw_bytes);
    let text = std::str::from_utf8(clean).map_err(|e| format!("UTF-8 解码失败: {e}"))?;
    let root = JsonVal::parse(text).map_err(|e| format!("JSON 解析失败: {e}"))?;
    let JsonVal::Obj(obj) = root else {
        return Err("更新清单根节点必须是 JSON 对象".into());
    };

    let raw_ver = obj_str(&obj, "version").unwrap_or_default();
    let version = normalize_version(&raw_ver);
    if split_version_parts(&version).is_none() {
        return Err("更新清单缺少有效 version 字段".into());
    }

    let raw_pkg = obj_str(&obj, "package_url")
        .or_else(|| obj_str(&obj, "url"))
        .unwrap_or_default();
    let package_url = resolve_package_url(manifest_url, &raw_pkg)
        .ok_or_else(|| "更新清单缺少有效 HTTP/HTTPS package_url 字段".to_string())?;

    let release_date = obj_str(&obj, "release_date").unwrap_or_default().trim().to_string();
    let sha256 = obj_str(&obj, "sha256")
        .unwrap_or_default()
        .trim()
        .to_ascii_lowercase();
    let size_bytes = obj_u64(&obj, "size").unwrap_or(0);

    let mut changelog = obj_get(&obj, "changelog")
        .map(format_changelog_val)
        .filter(|s| !s.is_empty())
        .or_else(|| {
            obj_get(&obj, "notes")
                .map(format_changelog_val)
                .filter(|s| !s.is_empty())
        })
        .unwrap_or_default();

    if let Some(JsonVal::Arr(hist_items)) = obj_get(&obj, "history") {
        let mut blocks = Vec::new();
        for item in hist_items {
            let JsonVal::Obj(hobj) = item else { continue };
            let hv = normalize_version(&obj_str(hobj, "version").unwrap_or_default());
            if split_version_parts(&hv).is_none() {
                continue;
            }
            if !current_version.trim().is_empty()
                && compare_versions(&hv, current_version) != Ordering::Greater
            {
                continue;
            }
            if compare_versions(&hv, &version) == Ordering::Greater {
                continue;
            }
            let hnotes = obj_get(hobj, "changelog")
                .map(format_changelog_val)
                .unwrap_or_default();
            if hnotes.is_empty() {
                continue;
            }
            let hdate = obj_str(hobj, "release_date").unwrap_or_default().trim().to_string();
            let header = if hdate.is_empty() {
                format!("v{hv}")
            } else {
                format!("v{hv} ({hdate})")
            };
            blocks.push(format!("{header}\n{hnotes}"));
        }
        if !blocks.is_empty() {
            changelog = blocks.join("\n\n");
        }
    }

    Ok(UpdateManifest {
        version,
        release_date,
        package_url,
        sha256,
        size_bytes,
        changelog_text: changelog,
        manifest_url: manifest_url.to_string(),
    })
}

/// Read `update_url` (or `url`) from `../update.json` or `update.json` relative to `app_dir`.
pub fn read_feed_url_from_config_file(app_dir: &Path) -> Option<String> {
    let mut candidates = Vec::new();
    if let Some(parent) = app_dir.parent() {
        candidates.push(parent.join("update.json"));
    }
    candidates.push(app_dir.join("update.json"));
    for cand in candidates {
        let Ok(raw) = std::fs::read(&cand) else { continue };
        let clean = raw.strip_prefix(b"\xEF\xBB\xBF").unwrap_or(&raw);
        let Ok(text) = std::str::from_utf8(clean) else { continue };
        let Ok(JsonVal::Obj(obj)) = JsonVal::parse(text) else { continue };
        let url = obj_str(&obj, "update_url")
            .or_else(|| obj_str(&obj, "url"))
            .unwrap_or_default();
        let trimmed = url.trim();
        if !trimmed.is_empty() {
            return Some(trimmed.to_string());
        }
    }
    None
}

/// Validate a 64-character hex SHA-256 checksum against the computed digest.
pub fn verify_sha256_hex(expected_hex: &str, actual_hex: &str) -> Result<(), String> {
    let exp = expected_hex.trim();
    let act = actual_hex.trim();
    if exp.len() != 64 || !exp.chars().all(|c| c.is_ascii_hexdigit()) {
        return Err("无效的期望 SHA-256 校验值（必须为 64 位十六进制）".to_string());
    }
    if act.len() != 64 || !act.chars().all(|c| c.is_ascii_hexdigit()) {
        return Err("无效的实际 SHA-256 计算值".to_string());
    }
    if !exp.eq_ignore_ascii_case(act) {
        return Err(format!(
            "SHA-256 校验不匹配：期望 {exp}，实际 {act}（已中止覆盖更新）"
        ));
    }
    Ok(())
}

/// Parse a standard `<sha256>  <filename>` checksum file and look up `target_filename`.
pub fn extract_checksum_for_file(manifest: &str, target_filename: &str) -> Option<String> {
    for line in manifest.lines() {
        let trimmed = line.trim();
        if trimmed.is_empty() || trimmed.starts_with('#') {
            continue;
        }
        let mut parts = trimmed.split_whitespace();
        let hash = parts.next()?;
        let fname = parts.next()?.trim_start_matches('*');
        if fname.eq_ignore_ascii_case(target_filename) {
            return Some(hash.to_string());
        }
    }
    None
}

// ==================== Zero-Dependency Minimal RFC-8259 JSON Parser ====================

#[derive(Debug)]
enum JsonVal {
    Null,
    Bool,
    Num(f64),
    Str(String),
    Arr(Vec<JsonVal>),
    Obj(Vec<(String, JsonVal)>),
}

fn obj_get<'a>(obj: &'a [(String, JsonVal)], key: &str) -> Option<&'a JsonVal> {
    obj.iter().find(|(k, _)| k == key).map(|(_, v)| v)
}

fn obj_str(obj: &[(String, JsonVal)], key: &str) -> Option<String> {
    match obj_get(obj, key) {
        Some(JsonVal::Str(s)) => Some(s.clone()),
        _ => None,
    }
}

fn obj_u64(obj: &[(String, JsonVal)], key: &str) -> Option<u64> {
    match obj_get(obj, key) {
        Some(JsonVal::Num(n)) if *n >= 0.0 => Some(*n as u64),
        _ => None,
    }
}

fn format_changelog_val(val: &JsonVal) -> String {
    match val {
        JsonVal::Arr(arr) => {
            let mut lines = Vec::new();
            for v in arr {
                if let JsonVal::Str(s) = v {
                    let t = s.trim();
                    if !t.is_empty() {
                        if t.starts_with('-') || t.starts_with('*') {
                            lines.push(t.to_string());
                        } else {
                            lines.push(format!("- {t}"));
                        }
                    }
                }
            }
            lines.join("\n")
        }
        JsonVal::Str(s) => s.trim().to_string(),
        _ => String::new(),
    }
}

struct JsonCursor<'a> {
    bytes: &'a [u8],
    pos: usize,
}

impl<'a> JsonCursor<'a> {
    fn skip_ws(&mut self) {
        while self.pos < self.bytes.len() && self.bytes[self.pos].is_ascii_whitespace() {
            self.pos += 1;
        }
    }

    fn peek(&self) -> Option<u8> {
        self.bytes.get(self.pos).copied()
    }

    fn parse_val(&mut self) -> Result<JsonVal, String> {
        self.skip_ws();
        match self.peek() {
            Some(b'{') => self.parse_obj(),
            Some(b'[') => self.parse_arr(),
            Some(b'"') => self.parse_str().map(JsonVal::Str),
            Some(b't') => self.expect_lit(b"true", JsonVal::Bool),
            Some(b'f') => self.expect_lit(b"false", JsonVal::Bool),
            Some(b'n') => self.expect_lit(b"null", JsonVal::Null),
            Some(b'-' | b'0'..=b'9') => self.parse_num(),
            _ => Err(format!("unexpected token at byte {}", self.pos)),
        }
    }

    fn expect_lit(&mut self, lit: &[u8], val: JsonVal) -> Result<JsonVal, String> {
        if self.bytes[self.pos..].starts_with(lit) {
            self.pos += lit.len();
            Ok(val)
        } else {
            Err(format!("invalid literal at byte {}", self.pos))
        }
    }

    fn parse_str(&mut self) -> Result<String, String> {
        if self.peek() != Some(b'"') {
            return Err("expected '\"'".into());
        }
        self.pos += 1;
        let mut out = String::new();
        while self.pos < self.bytes.len() {
            let b = self.bytes[self.pos];
            if b == b'"' {
                self.pos += 1;
                return Ok(out);
            }
            if b == b'\\' {
                self.pos += 1;
                let esc = *self.bytes.get(self.pos).ok_or("unterminated escape")?;
                self.pos += 1;
                match esc {
                    b'"' => out.push('"'),
                    b'\\' => out.push('\\'),
                    b'/' => out.push('/'),
                    b'b' => out.push('\u{0008}'),
                    b'f' => out.push('\u{000C}'),
                    b'n' => out.push('\n'),
                    b'r' => out.push('\r'),
                    b't' => out.push('\t'),
                    b'u' => {
                        if self.pos + 4 > self.bytes.len() {
                            return Err("truncated \\u escape".into());
                        }
                        let hex = std::str::from_utf8(&self.bytes[self.pos..self.pos + 4])
                            .map_err(|_| "bad \\u")?;
                        let cp = u32::from_str_radix(hex, 16).map_err(|_| "bad \\u hex")?;
                        self.pos += 4;
                        if let Some(ch) = char::from_u32(cp) {
                            out.push(ch);
                        }
                    }
                    _ => return Err("unknown escape".into()),
                }
            } else {
                let s = std::str::from_utf8(&self.bytes[self.pos..]).map_err(|_| "bad utf8")?;
                let ch = s.chars().next().ok_or("eof")?;
                out.push(ch);
                self.pos += ch.len_utf8();
            }
        }
        Err("unterminated string".into())
    }

    fn parse_num(&mut self) -> Result<JsonVal, String> {
        let start = self.pos;
        while self.pos < self.bytes.len()
            && matches!(self.bytes[self.pos], b'-' | b'+' | b'.' | b'e' | b'E' | b'0'..=b'9')
        {
            self.pos += 1;
        }
        let s = std::str::from_utf8(&self.bytes[start..self.pos]).map_err(|_| "bad number")?;
        s.parse::<f64>()
            .map(JsonVal::Num)
            .map_err(|_| format!("invalid number '{s}'"))
    }

    fn parse_arr(&mut self) -> Result<JsonVal, String> {
        self.pos += 1; // '['
        let mut items = Vec::new();
        self.skip_ws();
        if self.peek() == Some(b']') {
            self.pos += 1;
            return Ok(JsonVal::Arr(items));
        }
        loop {
            items.push(self.parse_val()?);
            self.skip_ws();
            match self.peek() {
                Some(b',') => self.pos += 1,
                Some(b']') => {
                    self.pos += 1;
                    return Ok(JsonVal::Arr(items));
                }
                _ => return Err("expected ',' or ']'".into()),
            }
        }
    }

    fn parse_obj(&mut self) -> Result<JsonVal, String> {
        self.pos += 1; // '{'
        let mut entries = Vec::new();
        self.skip_ws();
        if self.peek() == Some(b'}') {
            self.pos += 1;
            return Ok(JsonVal::Obj(entries));
        }
        loop {
            self.skip_ws();
            let k = self.parse_str()?;
            self.skip_ws();
            if self.peek() != Some(b':') {
                return Err("expected ':'".into());
            }
            self.pos += 1;
            let v = self.parse_val()?;
            entries.push((k, v));
            self.skip_ws();
            match self.peek() {
                Some(b',') => self.pos += 1,
                Some(b'}') => {
                    self.pos += 1;
                    return Ok(JsonVal::Obj(entries));
                }
                _ => return Err("expected ',' or '}'".into()),
            }
        }
    }
}

impl JsonVal {
    fn parse(text: &str) -> Result<Self, String> {
        let mut cur = JsonCursor {
            bytes: text.as_bytes(),
            pos: 0,
        };
        let val = cur.parse_val()?;
        cur.skip_ws();
        if cur.pos != cur.bytes.len() {
            return Err("trailing characters after JSON value".into());
        }
        Ok(val)
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn semver_comparison_and_channel_id() {
        assert_eq!(
            UpdateChannel::RustPortableWin64.id(),
            "fosterm-rust-portable-win64"
        );
        assert!(is_newer_version("0.2.0", "v0.2.1"));
        assert!(is_newer_version("0.2.9", "0.3.0"));
        assert!(!is_newer_version("0.2.0", "0.2.0"));
        assert!(!is_newer_version("0.2.1", "0.2.0"));
        assert!(!is_newer_version("0.2.0", "invalid"));
    }

    #[test]
    fn sha256_manifest_extract_and_verification_rejects_mismatch() {
        let valid_hash = "a".repeat(64);
        let manifest = format!("{valid_hash}  FOSTerm-rust-v0.2.0-windows-x64-portable.zip\n");
        let extracted =
            extract_checksum_for_file(&manifest, "FOSTerm-rust-v0.2.0-windows-x64-portable.zip")
                .unwrap();
        assert!(verify_sha256_hex(&extracted, &"A".repeat(64)).is_ok());
        assert!(verify_sha256_hex(&extracted, &"b".repeat(64)).is_err());
        assert!(verify_sha256_hex("short", &"a".repeat(64)).is_err());
    }

    /// M16: Full 7-part behavioral parity port of C++ `tests/test_update_policy.cpp`.
    #[test]
    fn m16_update_policy_matches_cpp_test_update_policy() {
        // 1. Version normalization and comparison
        assert_eq!(normalize_version("v0.1.10"), "0.1.10");
        assert_eq!(normalize_version(" V1.2.3-rc1 "), "1.2.3");
        assert_eq!(compare_versions("0.1.9", "0.1.10"), Ordering::Less);
        assert_eq!(compare_versions("0.1.10", "v0.1.10"), Ordering::Equal);
        assert_eq!(compare_versions("0.2.0", "0.1.99"), Ordering::Greater);
        assert_eq!(compare_versions("1.0", "1.0.0"), Ordering::Equal);

        // 2. Manifest URL resolution
        assert_eq!(
            resolve_manifest_url("http://10.190.167.117:8081/pool/fosterm").as_deref(),
            Some("http://10.190.167.117:8081/pool/fosterm/latest.json")
        );
        assert_eq!(
            resolve_manifest_url("http://10.190.167.117:8081/pool/fosterm/").as_deref(),
            Some("http://10.190.167.117:8081/pool/fosterm/latest.json")
        );
        assert_eq!(
            resolve_manifest_url("http://10.190.167.117:8081/pool/fosterm/custom.json").as_deref(),
            Some("http://10.190.167.117:8081/pool/fosterm/custom.json")
        );
        assert_eq!(
            resolve_manifest_url("10.190.167.117:8081/pool/fosterm").as_deref(),
            Some("http://10.190.167.117:8081/pool/fosterm/latest.json")
        );

        // 3. Relative and absolute package URL resolution
        let manifest_url = "http://10.190.167.117:8081/pool/fosterm/latest.json";
        assert_eq!(
            resolve_package_url(manifest_url, "FOSTerm-v0.1.11-win64-portable.zip").as_deref(),
            Some("http://10.190.167.117:8081/pool/fosterm/FOSTerm-v0.1.11-win64-portable.zip")
        );
        assert_eq!(
            resolve_package_url(manifest_url, "http://10.1.2.3/pkg.zip").as_deref(),
            Some("http://10.1.2.3/pkg.zip")
        );

        // 4. Parse manifest JSON with UTF-8 BOM and array changelog
        let bom_json = concat!(
            "\u{FEFF}",
            r#"{
              "version": "v0.1.11",
              "release_date": "2026-12-25",
              "package_url": "FOSTerm-v0.1.11-win64-portable.zip",
              "sha256": "ABCDEF0123456789",
              "size": 41562191,
              "changelog": ["Add intranet updater", "Fix SFTP progress"]
            }"#
        );
        let m = parse_manifest_json(bom_json.as_bytes(), manifest_url, "0.1.10").unwrap();
        assert_eq!(m.version, "0.1.11");
        assert_eq!(m.release_date, "2026-12-25");
        assert_eq!(
            m.package_url,
            "http://10.190.167.117:8081/pool/fosterm/FOSTerm-v0.1.11-win64-portable.zip"
        );
        assert_eq!(m.sha256, "abcdef0123456789");
        assert_eq!(m.size_bytes, 41562191);
        assert_eq!(m.changelog_text, "- Add intranet updater\n- Fix SFTP progress");

        // Skip-version & remind-later decision evaluation
        assert!(matches!(
            evaluate_update("0.1.10", "", m.clone()),
            UpdateCheckDecision::UpdateAvailable(_)
        ));
        assert!(matches!(
            evaluate_update("0.1.10", "0.1.11", m.clone()),
            UpdateCheckDecision::SkippedVersion(_)
        ));
        assert!(matches!(
            evaluate_update("0.1.11", "", m),
            UpdateCheckDecision::UpToDate
        ));

        // 5. Multi-version history merging only versions newer than currentVersion
        let hist_json = br#"{
          "version": "0.1.12",
          "package_url": "FOSTerm-v0.1.12-win64-portable.zip",
          "history": [
            {"version": "0.1.12", "release_date": "2026-12-28", "changelog": ["Feature C"]},
            {"version": "0.1.11", "release_date": "2026-12-25", "changelog": ["Feature B"]},
            {"version": "0.1.10", "release_date": "2026-12-24", "changelog": ["Old A"]}
          ]
        }"#;
        let m2 = parse_manifest_json(hist_json, manifest_url, "0.1.10").unwrap();
        assert!(m2.changelog_text.contains("v0.1.12 (2026-12-28)"));
        assert!(m2.changelog_text.contains("Feature C"));
        assert!(m2.changelog_text.contains("v0.1.11 (2026-12-25)"));
        assert!(m2.changelog_text.contains("Feature B"));
        assert!(!m2.changelog_text.contains("Old A"));

        // 6. Reject malformed manifest and non-HTTP/HTTPS schemes + future history exclusion
        assert!(parse_manifest_json(br#"{"version":"bad"}"#, manifest_url, "0.1.10").is_err());
        assert!(resolve_manifest_url("file:///etc/passwd").is_none());
        assert!(resolve_package_url(manifest_url, "file:///C:/evil.exe").is_none());
        assert!(resolve_package_url(manifest_url, "javascript:alert(1)").is_none());

        let future_hist = br#"{
          "version": "0.1.11",
          "package_url": "FOSTerm-v0.1.11-win64-portable.zip",
          "history": [
            {"version": "0.1.12", "release_date": "2026-12-28", "changelog": ["Future X"]},
            {"version": "0.1.11", "release_date": "2026-12-25", "changelog": ["Current Y"]}
          ]
        }"#;
        let m_hist = parse_manifest_json(future_hist, manifest_url, "0.1.10").unwrap();
        assert!(m_hist.changelog_text.contains("Current Y"));
        assert!(!m_hist.changelog_text.contains("Future X"));

        // 7. Read update.json from sibling root folder
        let tmp = std::env::temp_dir().join(format!(
            "fosterm_m16_update_{}",
            uuid::Uuid::new_v4().simple()
        ));
        let bin_dir = tmp.join("bin");
        std::fs::create_dir_all(&bin_dir).unwrap();
        std::fs::write(
            tmp.join("update.json"),
            r#"{"update_url": "http://10.0.0.5:8081/pool/fosterm/"}"#,
        )
        .unwrap();
        assert_eq!(
            read_feed_url_from_config_file(&bin_dir).as_deref(),
            Some("http://10.0.0.5:8081/pool/fosterm/")
        );
        let _ = std::fs::remove_dir_all(&tmp);
    }
}
