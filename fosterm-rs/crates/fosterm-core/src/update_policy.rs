//! Offline/intranet portable update channel isolation, version comparison,
//! and SHA-256 checksum verification policy (Task 6.2).
//!
//! Guarantees:
//! - The Rust edition uses its own dedicated update channel (`rust-portable-win64`),
//!   so it NEVER overwrites or collides with a coexisting legacy C++ installation.
//! - Rejects empty, malformed, or mismatched SHA-256 checksums before touching `fosterm.exe`.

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

/// Parse `"v0.2.0"` or `"0.2.1-rc1"` into `(major, minor, patch)`.
pub fn parse_semver(raw: &str) -> Option<SemVer> {
    let trimmed = raw.trim().trim_start_matches(['v', 'V']);
    let core = trimmed.split(['-', '+']).next()?.trim();
    let mut parts = core.split('.');
    let major = parts.next()?.parse().ok()?;
    let minor = parts.next()?.parse().ok()?;
    let patch = parts.next().unwrap_or("0").parse().ok()?;
    if parts.next().is_some() {
        return None;
    }
    Some(SemVer { major, minor, patch })
}

pub fn is_newer_version(current: &str, candidate: &str) -> bool {
    match (parse_semver(current), parse_semver(candidate)) {
        (Some(cur), Some(cand)) => cand > cur,
        _ => false,
    }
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
}
