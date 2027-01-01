//! XShell `.xsh` Sessions directory importer.
//!
//! Aligned with C++ `QWoDBMigrateDialog::handleXShellSessionImport`:
//! - Recursively scans `.xsh` files supporting UTF-8, UTF-8 BOM, UTF-16LE/BE BOM, and GB18030
//! - Recognizes `SSH`, `SFTP` (preserving SFTP-only intent), `TELNET`, and `RLOGIN`
//! - Preserves multi-level folder groups (defaulting to `"Default"` at root) and disambiguates duplicate leaf names
//! - Never imports encrypted XShell passwords

use crate::legacy::{LegacyImportPreview, UnsupportedLegacyItem};
use crate::securecrt::decode_legacy_text_bytes;
use fosterm_core::SessionConfig;
use std::collections::{HashMap, HashSet};
use std::path::{Path, PathBuf};

#[derive(Debug, Clone, Default)]
pub struct XShellParseResult {
    pub sessions: Vec<SessionConfig>,
    pub skipped_items: Vec<UnsupportedLegacyItem>,
    pub files_scanned: usize,
    pub skipped_unsupported: usize,
    pub skipped_invalid: usize,
    pub warnings: Vec<String>,
}

impl XShellParseResult {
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

/// Parse a single XShell `.xsh` file content into a `SessionConfig`.
pub fn parse_xshell_session_bytes(
    session_name: &str,
    group_path: &str,
    bytes: &[u8],
) -> Result<SessionConfig, String> {
    let content = decode_legacy_text_bytes(bytes);
    let mut kvs: HashMap<String, String> = HashMap::new();
    for raw_line in content.replace("\r\n", "\n").replace('\r', "\n").split('\n') {
        let line = raw_line.trim();
        if line.is_empty() || line.starts_with('[') || line.starts_with('#') || line.starts_with(';')
        {
            continue;
        }
        if let Some((k, v)) = line.split_once('=') {
            let key = k.trim().to_string();
            let val = v.trim().to_string();
            if !key.is_empty() {
                kvs.insert(key, val);
            }
        }
    }

    let proto = kvs
        .get("Protocol")
        .map(|s| s.trim().to_ascii_uppercase())
        .unwrap_or_default();
    let host = kvs.get("Host").map(|s| s.trim()).unwrap_or("");
    let user = kvs.get("UserName").map(|s| s.trim()).unwrap_or("");
    let raw_port = kvs
        .get("Port")
        .and_then(|s| s.trim().parse::<u16>().ok())
        .filter(|&p| p > 0);

    if proto.is_empty() {
        return Err("缺少 Protocol 字段".to_string());
    }

    let mut cfg = match proto.as_str() {
        "SSH" => {
            if host.is_empty() {
                return Err("SSH 主机地址为空".to_string());
            }
            SessionConfig::new_ssh(session_name, host, raw_port.unwrap_or(22), user)
        }
        "SFTP" => {
            if host.is_empty() {
                return Err("SFTP 主机地址为空".to_string());
            }
            SessionConfig::new_sftp(session_name, host, raw_port.unwrap_or(22), user)
        }
        "TELNET" => {
            if host.is_empty() {
                return Err("Telnet 主机地址为空".to_string());
            }
            let mut s = SessionConfig::new_telnet(session_name, host, raw_port.unwrap_or(23));
            s.username = user.to_string();
            s
        }
        "RLOGIN" => {
            if host.is_empty() {
                return Err("RLogin 主机地址为空".to_string());
            }
            SessionConfig::new_rlogin(session_name, host, raw_port.unwrap_or(513), user)
        }
        other => {
            return Err(format!("暂不支持的 XShell 协议 ({other})"));
        }
    };

    let clean_group = group_path.trim().trim_matches('/');
    cfg.group = if clean_group.is_empty() {
        "Default".to_string()
    } else {
        clean_group.to_string()
    };
    if let Some(desc) = kvs.get("Description") {
        if !desc.trim().is_empty() {
            cfg.description = desc.trim().to_string();
        }
    }
    cfg.encrypted_password = None;
    Ok(cfg)
}

/// Recursively scan an XShell `Sessions` directory for `.xsh` files.
pub fn parse_xshell_sessions_dir(root: &Path) -> XShellParseResult {
    let mut res = XShellParseResult::default();
    if !root.exists() || !root.is_dir() {
        res.warnings
            .push(format!("XShell directory does not exist: {}", root.display()));
        return res;
    }
    let mut used = HashSet::new();
    walk_xshell_dir(root, root, &mut used, &mut res);
    res
}

fn walk_xshell_dir(
    root: &Path,
    dir: &Path,
    used: &mut HashSet<String>,
    out: &mut XShellParseResult,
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
    files.sort();
    dirs.sort();

    for path in files {
        let Some(fname) = path.file_name().and_then(|s| s.to_str()) else {
            continue;
        };
        if !fname.to_ascii_lowercase().ends_with(".xsh") {
            continue;
        }
        let base_name = &fname[..fname.len() - 4];
        if base_name.is_empty() {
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

        match parse_xshell_session_bytes(base_name, &rel_group, &bytes) {
            Ok(mut s) => {
                s.name = make_unique_name(&s.name, used);
                out.sessions.push(s);
            }
            Err(reason) => {
                if reason.contains("暂不支持") {
                    out.skipped_unsupported += 1;
                } else {
                    out.skipped_invalid += 1;
                }
                out.skipped_items.push(UnsupportedLegacyItem {
                    name: base_name.to_string(),
                    protocol_label: reason,
                    host: String::new(),
                });
            }
        }
    }

    for sub in dirs {
        walk_xshell_dir(root, &sub, used, out);
    }
}

/// Locate default Windows XShell `Sessions` directories under `Documents/NetSarang Computer/*/Xshell/Sessions`.
pub fn find_default_xshell_sessions_dirs() -> Vec<PathBuf> {
    let mut found = Vec::new();
    let Some(home) = std::env::var_os("USERPROFILE")
        .or_else(|| std::env::var_os("HOME"))
        .map(PathBuf::from)
    else {
        return found;
    };
    let ns_root = home.join("Documents").join("NetSarang Computer");
    let Ok(rd) = std::fs::read_dir(&ns_root) else {
        return found;
    };
    for entry in rd.flatten() {
        let candidate = entry.path().join("Xshell").join("Sessions");
        if candidate.is_dir() {
            found.push(candidate);
        }
    }
    found.sort();
    found
}

#[cfg(test)]
mod tests {
    use super::*;
    use fosterm_core::Protocol;
    use uuid::Uuid;

    #[test]
    fn m8_2_xshell_directory_imports_ssh_sftp_telnet_rlogin_and_nested_groups() {
        let root = std::env::temp_dir().join(format!("fosterm_xsh_{}", Uuid::new_v4().simple()));
        std::fs::create_dir_all(root.join("Prod/Core")).unwrap();
        std::fs::create_dir_all(root.join("Lab")).unwrap();

        // UTF-16LE XShell file (common on Windows XShell 7/8!)
        let ssh_txt = "[CONNECTION]\r\nProtocol=SSH\r\nHost=10.10.0.1\r\nPort=2222\r\n[CONNECTION:AUTHENTICATION]\r\nUserName=ops\r\nPassword=encrypted\r\n[SessionInfo]\r\nDescription=Core bastion\r\n";
        let mut u16_bytes = vec![0xFF, 0xFE];
        for u in ssh_txt.encode_utf16() {
            u16_bytes.extend_from_slice(&u.to_le_bytes());
        }
        std::fs::write(root.join("Prod/Core/Bastion.xsh"), &u16_bytes).unwrap();

        std::fs::write(
            root.join("Prod/Core/Files.xsh"),
            "[CONNECTION]\r\nProtocol=SFTP\r\nHost=10.10.0.2\r\nPort=2200\r\nUserName=sftpuser\r\n",
        )
        .unwrap();
        std::fs::write(
            root.join("Lab/Switch.xsh"),
            "[CONNECTION]\r\nProtocol=TELNET\r\nHost=192.168.1.1\r\n",
        )
        .unwrap();
        std::fs::write(
            root.join("Lab/Legacy.xsh"),
            "[CONNECTION]\r\nProtocol=RLOGIN\r\nHost=192.168.1.2\r\nUserName=admin\r\n",
        )
        .unwrap();
        std::fs::write(
            root.join("Lab/UnsupportedLocal.xsh"),
            "[CONNECTION]\r\nProtocol=LOCAL\r\nHost=\r\n",
        )
        .unwrap();

        let res = parse_xshell_sessions_dir(&root);
        let _ = std::fs::remove_dir_all(&root);

        assert!(res.warnings.is_empty());
        assert_eq!(res.files_scanned, 5);
        assert_eq!(res.sessions.len(), 4);
        assert_eq!(res.skipped_unsupported, 1);

        let bastion = res.sessions.iter().find(|s| s.name == "Bastion").unwrap();
        assert_eq!(bastion.protocol, Protocol::Ssh);
        assert_eq!(bastion.group, "Prod/Core");
        assert_eq!(bastion.host, "10.10.0.1");
        assert_eq!(bastion.port, 2222);
        assert_eq!(bastion.username, "ops");
        assert_eq!(bastion.description, "Core bastion");
        assert!(bastion.encrypted_password.is_none());

        let files = res.sessions.iter().find(|s| s.name == "Files").unwrap();
        assert_eq!(files.protocol, Protocol::Sftp);
        assert_eq!(files.port, 2200);

        let sw = res.sessions.iter().find(|s| s.name == "Switch").unwrap();
        assert_eq!(sw.protocol, Protocol::Telnet);
        assert_eq!(sw.port, 23);
        assert_eq!(sw.group, "Lab");

        let leg = res.sessions.iter().find(|s| s.name == "Legacy").unwrap();
        assert_eq!(leg.protocol, Protocol::RLogin);
        assert_eq!(leg.port, 513);
        assert_eq!(leg.username, "admin");
    }
}
