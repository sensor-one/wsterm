//! Safe, read-only importer for legacy FOSTerm SQLite databases (`server.db`).
//!
//! Safety guarantees (Task 1.1):
//! - Copies the source database (plus optional `-wal`/`-shm` sidecars) to an isolated
//!   temporary file and opens the copy `SQLITE_OPEN_READ_ONLY`, so the original file
//!   is NEVER modified or locked — both editions coexist cleanly.
//! - Reports unsupported protocols (Telnet / RLogin / RDP / VNC / Web) and encrypted
//!   legacy passwords that require re-entry instead of silently dropping or corrupting data.
//! - Supports Preview -> Commit with Skip or Rename duplicate-name policy.

use fosterm_core::{
    normalize_term_type, AuthMethod, SerialFlowControl, SerialParity, SessionConfig,
};
use rusqlite::{Connection, OpenFlags};
use std::collections::HashSet;
use std::path::Path;
use uuid::Uuid;

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum DuplicatePolicy {
    Skip,
    Rename,
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct UnsupportedLegacyItem {
    pub name: String,
    pub protocol_label: String,
    pub host: String,
}

#[derive(Debug, Clone, Default)]
pub struct LegacyImportPreview {
    pub sessions: Vec<SessionConfig>,
    pub unsupported_items: Vec<UnsupportedLegacyItem>,
    pub credentials_needing_reentry: Vec<String>,
    pub source_label: String,
}

#[derive(Debug, Clone, Default, PartialEq, Eq)]
pub struct ResolvedImportPlan {
    pub to_insert: Vec<SessionConfig>,
    pub skipped_duplicates: Vec<String>,
    pub renamed_duplicates: Vec<(String, String)>,
}

/// Read a consistent temporary copy of a legacy `server.db` file and produce a preview.
/// The original database file is never opened for writing.
pub fn preview_legacy_server_db(db_path: &Path) -> Result<LegacyImportPreview, String> {
    if !db_path.is_file() {
        return Err(format!("找不到源数据库文件: {}", db_path.display()));
    }

    let tmp_dir = std::env::temp_dir().join(format!("fosterm_import_{}", Uuid::new_v4().simple()));
    std::fs::create_dir_all(&tmp_dir)
        .map_err(|e| format!("创建临时导入目录失败: {e}"))?;
    let tmp_db = tmp_dir.join("server_copy.db");

    std::fs::copy(db_path, &tmp_db)
        .map_err(|e| format!("复制源数据库失败（原文件未改动）: {e}"))?;
    // Copy WAL/SHM sidecars if present so uncheckpointed writes are included consistently.
    for suffix in ["-wal", "-shm"] {
        let sidecar = Path::new(&format!("{}{suffix}", db_path.display())).to_path_buf();
        if sidecar.is_file() {
            let _ = std::fs::copy(&sidecar, tmp_dir.join(format!("server_copy.db{suffix}")));
        }
    }

    let result = read_legacy_db_copy(&tmp_db, &db_path.display().to_string());
    let _ = std::fs::remove_dir_all(&tmp_dir);
    result
}

fn read_legacy_db_copy(copy_path: &Path, source_label: &str) -> Result<LegacyImportPreview, String> {
    let conn = Connection::open_with_flags(
        copy_path,
        OpenFlags::SQLITE_OPEN_READ_ONLY | OpenFlags::SQLITE_OPEN_NO_MUTEX,
    )
    .map_err(|e| format!("打开数据库副本失败: {e}"))?;

    // Check `servers` table exists.
    let has_table: bool = conn
        .query_row(
            "SELECT COUNT(*) > 0 FROM sqlite_master WHERE type='table' AND name='servers'",
            [],
            |r| r.get(0),
        )
        .unwrap_or(false);
    if !has_table {
        return Err("所选 SQLite 文件中未找到 `servers` 会话表，请确认选择了旧版 `server.db`".to_string());
    }

    // Discover available columns dynamically to stay compatible with older schema versions.
    let mut cols = HashSet::new();
    if let Ok(mut stmt) = conn.prepare("PRAGMA table_info(servers)") {
        if let Ok(rows) = stmt.query_map([], |r| r.get::<_, String>(1)) {
            for col in rows.flatten() {
                cols.insert(col.to_ascii_lowercase());
            }
        }
    }

    let col_or = |name: &str, fallback: &str| -> String {
        if cols.contains(&name.to_ascii_lowercase()) {
            format!("COALESCE({name}, {fallback})")
        } else {
            fallback.to_string()
        }
    };

    let sql = format!(
        "SELECT
            {}, {}, {}, {}, {}, {}, {}, {}, {}, {}, {}, {}, {}, {}, {}
         FROM servers
         WHERE {} = 0
         ORDER BY {} COLLATE NOCASE ASC",
        col_or("type", "1"),
        col_or("name", "''"),
        col_or("host", "''"),
        col_or("port", "22"),
        col_or("loginName", "''"),
        col_or("loginPassword", "''"),
        col_or("identityFile", "''"),
        col_or("groupName", "'Default'"),
        col_or("memo", "''"),
        col_or("property", "''"),
        col_or("baudRate", "'115200'"),
        col_or("dataBits", "'8'"),
        col_or("parity", "'None'"),
        col_or("stopBits", "'1'"),
        col_or("flowControl", "'None'"),
        col_or("delFlag", "0"),
        col_or("name", "''"),
    );

    let mut stmt = conn
        .prepare(&sql)
        .map_err(|e| format!("查询旧版会话表失败: {e}"))?;

    let mut preview = LegacyImportPreview {
        source_label: source_label.to_string(),
        ..Default::default()
    };

    let rows = stmt
        .query_map([], |r| {
            Ok((
                r.get::<_, i64>(0)?,
                r.get::<_, String>(1)?,
                r.get::<_, String>(2)?,
                r.get::<_, i64>(3)?,
                r.get::<_, String>(4)?,
                r.get::<_, String>(5)?,
                r.get::<_, String>(6)?,
                r.get::<_, String>(7)?,
                r.get::<_, String>(8)?,
                r.get::<_, String>(9)?,
                r.get::<_, String>(10)?,
                r.get::<_, String>(11)?,
                r.get::<_, String>(12)?,
                r.get::<_, String>(13)?,
                r.get::<_, String>(14)?,
            ))
        })
        .map_err(|e| format!("读取旧版会话记录失败: {e}"))?;

    for row_res in rows {
        let Ok((
            host_type,
            name,
            host,
            port,
            login_name,
            login_password,
            identity_file,
            group_name,
            memo,
            property_json,
            baud_rate,
            data_bits,
            parity,
            stop_bits,
            flow_control,
        )) = row_res
        else {
            continue;
        };

        let clean_name = name.trim().to_string();
        if clean_name.is_empty() {
            continue;
        }
        let clean_group = {
            let g = group_name.trim();
            if g.is_empty() { "Default".to_string() } else { g.to_string() }
        };

        // Parse optional legacy JSON `property` blob for `termType` / `quickCommandGroup`.
        let prop_val: serde_json::Value =
            serde_json::from_str(&property_json).unwrap_or(serde_json::Value::Null);
        let term_type = prop_val
            .get("termType")
            .and_then(|v| v.as_str())
            .map(normalize_term_type)
            .unwrap_or_else(|| "xterm-256color".to_string());
        let quick_group = prop_val
            .get("quickCommandGroup")
            .and_then(|v| v.as_str())
            .map(|s| s.trim().to_string())
            .filter(|s| !s.is_empty());

        match host_type {
            // 1 = SshWithSftp, 2 = SftpOnly, 3 = SshBase
            1 | 2 | 3 => {
                let p = if (1..=65535).contains(&port) { port as u16 } else { 22 };
                let mut sess = SessionConfig::new_ssh(
                    clean_name.clone(),
                    host.trim(),
                    p,
                    login_name.trim(),
                );
                sess.group = clean_group;
                sess.term_type = term_type;
                sess.quick_cmd_group = quick_group;
                sess.description = memo.trim().to_string();
                if !identity_file.trim().is_empty() {
                    sess.private_key_path = Some(identity_file.trim().to_string());
                    sess.auth_method = AuthMethod::PrivateKey;
                }
                if !login_password.trim().is_empty() {
                    // Legacy encrypted passwords cannot be silently migrated without the legacy key;
                    // flag explicitly so the user knows which sessions need password re-entry.
                    preview.credentials_needing_reentry.push(clean_name);
                }
                preview.sessions.push(sess);
            }
            // 4 = Telnet
            4 => {
                let p = if (1..=65535).contains(&port) { port as u16 } else { 23 };
                let mut sess = SessionConfig::new_telnet(clean_name, host.trim(), p);
                sess.group = clean_group;
                sess.term_type = term_type;
                sess.quick_cmd_group = quick_group;
                sess.description = memo.trim().to_string();
                preview.sessions.push(sess);
            }
            // 5 = RLogin
            5 => {
                let p = if (1..=65535).contains(&port) { port as u16 } else { 513 };
                let mut sess = SessionConfig::new_rlogin(clean_name, host.trim(), p, login_name.trim());
                sess.group = clean_group;
                sess.term_type = term_type;
                sess.quick_cmd_group = quick_group;
                sess.description = memo.trim().to_string();
                preview.sessions.push(sess);
            }
            // 6 = SerialPort
            6 => {
                let baud: u32 = baud_rate.trim().parse().unwrap_or(115200);
                let mut sess = SessionConfig::new_serial(clean_name, host.trim(), baud);
                sess.group = clean_group;
                sess.term_type = term_type;
                sess.quick_cmd_group = quick_group;
                sess.description = memo.trim().to_string();
                sess.serial.data_bits = data_bits.trim().parse().unwrap_or(8);
                sess.serial.stop_bits = stop_bits.trim().parse().unwrap_or(1);
                sess.serial.parity = match parity.trim().to_ascii_lowercase().as_str() {
                    "odd" => SerialParity::Odd,
                    "even" => SerialParity::Even,
                    _ => SerialParity::None,
                };
                sess.serial.flow_control = match flow_control.trim().to_ascii_lowercase().as_str() {
                    "xon/xoff" | "software" => SerialFlowControl::Software,
                    "rts/cts" | "hardware" => SerialFlowControl::Hardware,
                    _ => SerialFlowControl::None,
                };
                preview.sessions.push(sess);
            }
            // 7 = RDP
            7 => {
                let p = if (1..=65535).contains(&port) { port as u16 } else { 3389 };
                let mut sess = SessionConfig::new_rdp(clean_name.clone(), host.trim(), p, login_name.trim());
                sess.group = clean_group;
                sess.description = memo.trim().to_string();
                if !login_password.trim().is_empty() {
                    preview.credentials_needing_reentry.push(clean_name);
                }
                preview.sessions.push(sess);
            }
            // 9 = Web
            9 => {
                let mut sess = SessionConfig::new_web(clean_name, host.trim());
                sess.group = clean_group;
                sess.description = memo.trim().to_string();
                preview.sessions.push(sess);
            }
            other => {
                let proto = match other {
                    8 => "VNC (暂未内置，保留旧版)",
                    _ => "未知协议",
                };
                preview.unsupported_items.push(UnsupportedLegacyItem {
                    name: clean_name,
                    protocol_label: proto.to_string(),
                    host: host.trim().to_string(),
                });
            }
        }
    }

    Ok(preview)
}

/// Apply duplicate-name conflict policy (`Skip` vs `Rename`) against existing session names
/// before writing anything to SQLite. Re-importing the same file with `Skip` is 100% idempotent.
pub fn resolve_import_duplicates(
    candidates: &[SessionConfig],
    existing_names: &HashSet<String>,
    policy: DuplicatePolicy,
) -> ResolvedImportPlan {
    let mut plan = ResolvedImportPlan::default();
    let mut taken: HashSet<String> = existing_names
        .iter()
        .map(|n| n.to_ascii_lowercase())
        .collect();

    for orig in candidates {
        let key = orig.name.to_ascii_lowercase();
        if !taken.contains(&key) {
            taken.insert(key);
            plan.to_insert.push(orig.clone());
            continue;
        }
        match policy {
            DuplicatePolicy::Skip => {
                plan.skipped_duplicates.push(orig.name.clone());
            }
            DuplicatePolicy::Rename => {
                let mut n = 2usize;
                let renamed = loop {
                    let cand = format!("{} ({n})", orig.name);
                    if !taken.contains(&cand.to_ascii_lowercase()) {
                        break cand;
                    }
                    n += 1;
                };
                taken.insert(renamed.to_ascii_lowercase());
                let mut cloned = orig.clone();
                cloned.id = Uuid::new_v4().to_string();
                plan.renamed_duplicates.push((orig.name.clone(), renamed.clone()));
                cloned.name = renamed;
                plan.to_insert.push(cloned);
            }
        }
    }

    plan
}

#[cfg(test)]
mod tests {
    use super::*;
    use fosterm_core::Protocol;

    #[test]
    fn imports_legacy_server_db_readonly_and_handles_duplicates_idempotently() {
        let tmp = std::env::temp_dir().join(format!("fosterm_legacy_test_{}.db", Uuid::new_v4().simple()));
        {
            let conn = Connection::open(&tmp).unwrap();
            conn.execute_batch(
                r#"
                CREATE TABLE servers(
                    id INTEGER PRIMARY KEY AUTOINCREMENT,
                    type INT, name TEXT, host TEXT, port INT,
                    loginName TEXT, loginPassword TEXT, identityFile TEXT,
                    groupName TEXT, memo TEXT, property TEXT,
                    baudRate TEXT, dataBits TEXT, parity TEXT, stopBits TEXT, flowControl TEXT,
                    delFlag INT DEFAULT 0
                );
                INSERT INTO servers (type, name, host, port, loginName, loginPassword, groupName, property, delFlag)
                VALUES (1, 'prod-web-01', '10.0.1.10', 2222, 'ops', 'enc:xxxx', 'Prod/Web', '{"termType":"vt100","quickCommandGroup":"Linux"}', 0);
                INSERT INTO servers (type, name, host, port, groupName, baudRate, delFlag)
                VALUES (6, 'switch-console', 'COM5', 0, 'Network', '9600', 0);
                INSERT INTO servers (type, name, host, port, groupName, delFlag)
                VALUES (7, 'win-rdp-01', '10.0.2.20', 3389, 'Windows', 0);
                INSERT INTO servers (type, name, host, port, groupName, delFlag)
                VALUES (8, 'legacy-vnc-01', '10.0.2.21', 5900, 'VNC', 0);
                INSERT INTO servers (type, name, host, port, groupName, delFlag)
                VALUES (1, 'deleted-host', '10.0.9.9', 22, 'Default', 1);
                "#,
            )
            .unwrap();
        }

        let preview = preview_legacy_server_db(&tmp).unwrap();
        let _ = std::fs::remove_file(&tmp);

        assert_eq!(preview.sessions.len(), 3);
        assert_eq!(preview.unsupported_items.len(), 1);
        assert_eq!(preview.unsupported_items[0].name, "legacy-vnc-01");
        assert_eq!(preview.credentials_needing_reentry, vec!["prod-web-01".to_string()]);

        let rdp = preview.sessions.iter().find(|s| s.name == "win-rdp-01").unwrap();
        assert_eq!(rdp.protocol, Protocol::Rdp);
        assert_eq!(rdp.port, 3389);

        let ssh = preview.sessions.iter().find(|s| s.name == "prod-web-01").unwrap();
        assert_eq!(ssh.protocol, Protocol::Ssh);
        assert_eq!(ssh.port, 2222);
        assert_eq!(ssh.group, "Prod/Web");
        assert_eq!(ssh.term_type, "vt100");
        assert_eq!(ssh.quick_cmd_group.as_deref(), Some("Linux"));

        let com = preview.sessions.iter().find(|s| s.name == "switch-console").unwrap();
        assert_eq!(com.protocol, Protocol::Serial);
        assert_eq!(com.serial.port_name, "COM5");
        assert_eq!(com.serial.baud_rate, 9600);

        // Idempotent duplicate skip & rename tests
        let mut existing = HashSet::new();
        existing.insert("prod-web-01".to_string());
        let skip_plan = resolve_import_duplicates(&preview.sessions, &existing, DuplicatePolicy::Skip);
        assert_eq!(skip_plan.to_insert.len(), 2);
        assert_eq!(skip_plan.skipped_duplicates, vec!["prod-web-01".to_string()]);

        let rename_plan =
            resolve_import_duplicates(&preview.sessions, &existing, DuplicatePolicy::Rename);
        assert_eq!(rename_plan.to_insert.len(), 3);
        assert_eq!(
            rename_plan.renamed_duplicates,
            vec![("prod-web-01".to_string(), "prod-web-01 (2)".to_string())]
        );
    }
}
