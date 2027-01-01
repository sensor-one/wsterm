//! Safe, read-only importer for legacy FOSTerm SQLite databases (`server.db`).
//!
//! Safety guarantees (Task 1.1):
//! - Copies the source database (plus optional `-wal`/`-shm` sidecars) to an isolated
//!   temporary file and opens the copy `SQLITE_OPEN_READ_ONLY`, so the original file
//!   is NEVER modified or locked — both editions coexist cleanly.
//! - Reports unsupported protocols (Telnet / RLogin / RDP / VNC / Web) and encrypted
//!   legacy passwords that require re-entry instead of silently dropping or corrupting data.
//! - Supports Preview -> Commit with Skip or Rename duplicate-name policy.

use crate::qt_settings::LegacyPreferences;
use fosterm_core::{
    map_external_term_type, normalize_term_type, AuthMethod, QuickCommand, SerialFlowControl,
    SerialParity, SessionConfig,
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
    pub parsed_count: usize,
    pub quick_commands: Vec<QuickCommand>,
    pub preferences: Option<LegacyPreferences>,
    pub unsupported_items: Vec<UnsupportedLegacyItem>,
    pub skipped_items: Vec<UnsupportedLegacyItem>,
    pub credentials_needing_reentry: Vec<String>,
    pub source_label: String,
    pub warnings: Vec<String>,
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
    let mut preview = result?;
    let cfg = crate::qt_settings::load_sibling_cfg(db_path);
    for sess in &mut preview.sessions {
        if let Some(group) = cfg.session_groups.get(&format!("session:{}", sess.name)) {
            sess.quick_cmd_group = Some(group.clone());
        }
    }
    preview.quick_commands = cfg.quick_commands;
    if !cfg.preferences.is_empty() {
        preview.preferences = Some(cfg.preferences);
    }
    preview.warnings.extend(cfg.warnings);
    Ok(preview)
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

    // Collect named private keys stored inside the legacy `identities` table (if present)
    // so references can be flagged for user re-selection instead of silently failing.
    let mut legacy_identity_names = HashSet::new();
    let has_identities: bool = conn
        .query_row(
            "SELECT COUNT(*) > 0 FROM sqlite_master WHERE type='table' AND name='identities'",
            [],
            |r| r.get(0),
        )
        .unwrap_or(false);
    if has_identities {
        if let Ok(mut istmt) = conn.prepare("SELECT COALESCE(name, '') FROM identities WHERE COALESCE(delFlag, 0) = 0") {
            if let Ok(irows) = istmt.query_map([], |r| r.get::<_, String>(0)) {
                for n in irows.flatten() {
                    let t = n.trim();
                    if !t.is_empty() {
                        legacy_identity_names.insert(t.to_string());
                    }
                }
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
            {}, {}, {}, {}, {}, {}, {}, {}, {}, {}, {}, {}, {}, {}, {}, {}, {}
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
        col_or("groupName", "''"),
        col_or("memo", "''"),
        col_or("property", "''"),
        col_or("baudRate", "'115200'"),
        col_or("dataBits", "'8'"),
        col_or("parity", "'None'"),
        col_or("stopBits", "'1'"),
        col_or("flowControl", "'None'"),
        col_or("proxyJump", "''"),
        col_or("path", "''"),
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
                r.get::<_, String>(15)?,
                r.get::<_, String>(16)?,
            ))
        })
        .map_err(|e| format!("读取旧版会话记录失败: {e}"))?;

    for row_res in rows {
        let (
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
            proxy_jump,
            legacy_path,
        ) = row_res.map_err(|e| format!("会话字段读取失败 {e}"))?;

        let clean_name = name.trim().to_string();
        if clean_name.is_empty() {
            continue;
        }
        let clean_group = {
            let g = group_name.trim();
            let lp = legacy_path.trim();
            if !g.is_empty() && !(g.eq_ignore_ascii_case("Default") && !lp.is_empty()) {
                g.to_string()
            } else if !lp.is_empty() {
                lp.to_string()
            } else {
                "Default".to_string()
            }
        };

        let prop_val: serde_json::Value =
            serde_json::from_str(&property_json).unwrap_or(serde_json::Value::Null);
        let qt = crate::qt_settings::terminal(&property_json);
        if property_json.starts_with("1:") && qt.is_none() {
            preview.warnings.push(format!("{clean_name} 的 Qt 属性无法解析，请检查 TERM 与编码"));
        }
        let term_type = qt
            .as_ref()
            .and_then(|m| m.get("termType").map(String::as_str))
            .or_else(|| prop_val.get("termType").and_then(|v| v.as_str()))
            .and_then(|raw| map_external_term_type(raw).or_else(|| Some(normalize_term_type(raw))))
            .unwrap_or_else(|| if host_type == 4 { "xterm" } else { "xterm-256color" }.to_string());
        let encoding = qt
            .as_ref()
            .and_then(|m| m.get("textCodec").or_else(|| m.get("textcodec")).map(String::as_str))
            .or_else(|| {
                prop_val
                    .get("textCodec")
                    .or_else(|| prop_val.get("textcodec"))
                    .and_then(|v| v.as_str())
            })
            .map(str::trim)
            .filter(|s| !s.is_empty())
            .unwrap_or("UTF-8")
            .to_string();
        let quick_group = prop_val
            .get("quickCommandGroup")
            .and_then(|v| v.as_str())
            .map(|s| s.trim().to_string())
            .filter(|s| !s.is_empty());

        let resolve_port = |default_port: u16, warnings: &mut Vec<String>| -> u16 {
            if (1..=65535).contains(&port) {
                port as u16
            } else {
                if port != 0 {
                    warnings.push(format!(
                        "{clean_name} 的端口 {port} 超出范围，已回退为默认端口 {default_port}"
                    ));
                }
                default_port
            }
        };

        match host_type {
            // 1 = SshWithSftp, 2 = SftpOnly, 3 = SshBase
            1 | 2 | 3 => {
                let p = resolve_port(22, &mut preview.warnings);
                let mut sess = if host_type == 2 {
                    SessionConfig::new_sftp(clean_name.clone(), host.trim(), p, login_name.trim())
                } else {
                    SessionConfig::new_ssh(clean_name.clone(), host.trim(), p, login_name.trim())
                };
                if !proxy_jump.trim().is_empty() {
                    sess.jump_session_id = Some(proxy_jump.trim().to_string());
                }
                sess.group = clean_group;
                sess.term_type = term_type;
                sess.encoding = encoding;
                sess.quick_cmd_group = quick_group;
                sess.description = memo.trim().to_string();
                let id_trim = identity_file.trim();
                let mut needs_cred_reentry = false;
                if !id_trim.is_empty() {
                    if legacy_identity_names.contains(id_trim)
                        || (!id_trim.contains(['/', '\\']) && !Path::new(id_trim).is_file())
                    {
                        needs_cred_reentry = true;
                        preview.warnings.push(format!(
                            "{clean_name} 引用了旧版密钥库条目 '{id_trim}'，请在编辑会话时重新选择私钥文件"
                        ));
                    } else {
                        sess.private_key_path = Some(id_trim.to_string());
                        sess.auth_method = AuthMethod::PrivateKey;
                    }
                }
                if !login_password.trim().is_empty() {
                    needs_cred_reentry = true;
                }
                if needs_cred_reentry {
                    preview.credentials_needing_reentry.push(clean_name);
                }
                preview.sessions.push(sess);
            }
            // 4 = Telnet
            4 => {
                let p = resolve_port(23, &mut preview.warnings);
                let mut sess = SessionConfig::new_telnet(clean_name, host.trim(), p);
                sess.group = clean_group;
                sess.term_type = term_type;
                sess.encoding = encoding;
                sess.quick_cmd_group = quick_group;
                sess.description = memo.trim().to_string();
                preview.sessions.push(sess);
            }
            // 5 = RLogin
            5 => {
                let p = resolve_port(513, &mut preview.warnings);
                let mut sess = SessionConfig::new_rlogin(clean_name, host.trim(), p, login_name.trim());
                sess.group = clean_group;
                sess.term_type = term_type;
                sess.encoding = encoding;
                sess.quick_cmd_group = quick_group;
                sess.description = memo.trim().to_string();
                preview.sessions.push(sess);
            }
            // 6 = SerialPort
            6 => {
                let baud: u32 = match baud_rate.trim().parse::<u32>() {
                    Ok(b) if b > 0 => b,
                    _ => {
                        if !baud_rate.trim().is_empty() {
                            preview.warnings.push(format!(
                                "{clean_name} 的波特率 '{}' 无效，已回退为 115200",
                                baud_rate.trim()
                            ));
                        }
                        115200
                    }
                };
                let mut sess = SessionConfig::new_serial(clean_name, host.trim(), baud);
                sess.group = clean_group;
                sess.term_type = term_type;
                sess.encoding = encoding;
                sess.quick_cmd_group = quick_group;
                sess.description = memo.trim().to_string();
                sess.serial.data_bits = data_bits.trim().parse().ok().filter(|&d| (5..=8).contains(&d)).unwrap_or(8);
                sess.serial.stop_bits = if stop_bits.trim() == "2" { 2 } else { 1 };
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
                let p = resolve_port(3389, &mut preview.warnings);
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
                    8 => "VNC (暂未内置，计划 M15 接入，保留旧版)",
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

    // Resolve by original name before duplicate handling. Never bind by name to
    // an unrelated session already present in the destination database.
    let mut gateways = std::collections::HashMap::new();
    for s in &preview.sessions {
        if s.protocol == fosterm_core::Protocol::Ssh {
            gateways
                .entry(s.name.clone())
                .and_modify(|id| *id = None)
                .or_insert(Some(s.id.clone()));
        }
    }
    for s in &mut preview.sessions {
        if let Some(name) = s.jump_session_id.take() {
            let id = gateways
                .get(&name)
                .cloned()
                .flatten()
                .filter(|gid| gid != &s.id && !name.contains(';'));
            s.jump_session_id = Some(id.unwrap_or_else(|| {
                preview
                    .warnings
                    .push(format!("{} 跳板机 {name} 需重新选择，连接已阻止", s.name));
                format!("unresolved:{name}")
            }));
        }
    }
    preview.parsed_count = preview.sessions.len() + preview.unsupported_items.len();
    Ok(preview)
}

/// Apply duplicate-name conflict policy (`Skip` vs `Rename`) against existing session names
/// before writing anything to SQLite. Re-importing the same file with `Skip` is 100% idempotent.
///
/// Pre-reserves all incoming names so renaming an earlier conflicting entry (e.g. `Bastion`)
/// never steals an unconflicted later incoming name (e.g. `Bastion (2)` -> `Bastion` becomes `Bastion (3)`).
pub fn resolve_import_duplicates(
    candidates: &[SessionConfig],
    existing_names: &HashSet<String>,
    policy: DuplicatePolicy,
) -> ResolvedImportPlan {
    let mut plan = ResolvedImportPlan::default();
    let existing_lower: HashSet<String> = existing_names
        .iter()
        .map(|n| n.to_ascii_lowercase())
        .collect();
    let mut reserved: HashSet<String> = existing_lower.clone();
    for c in candidates {
        reserved.insert(c.name.to_ascii_lowercase());
    }
    let mut seen_in_batch: HashSet<String> = HashSet::new();

    for orig in candidates {
        let key = orig.name.to_ascii_lowercase();
        let exists_in_db = existing_lower.contains(&key);
        let dup_in_batch = seen_in_batch.contains(&key);

        if exists_in_db && policy == DuplicatePolicy::Skip {
            plan.skipped_duplicates.push(orig.name.clone());
            continue;
        }
        if (exists_in_db && policy == DuplicatePolicy::Rename) || dup_in_batch {
            let mut n = 2usize;
            let renamed = loop {
                let cand = format!("{} ({n})", orig.name);
                if !reserved.contains(&cand.to_ascii_lowercase()) {
                    break cand;
                }
                n += 1;
            };
            let ren_key = renamed.to_ascii_lowercase();
            reserved.insert(ren_key.clone());
            seen_in_batch.insert(ren_key);
            let mut cloned = orig.clone();
            // IDs were freshly assigned during preview. Keep inbound jump references intact.
            plan.renamed_duplicates.push((orig.name.clone(), renamed.clone()));
            cloned.name = renamed;
            plan.to_insert.push(cloned);
        } else {
            seen_in_batch.insert(key.clone());
            reserved.insert(key);
            plan.to_insert.push(orig.clone());
        }
    }

    plan
}

#[cfg(test)]
mod tests {
    use super::*;
    use fosterm_core::Protocol;

    #[test]
    fn qt_database_preserves_jump_references_across_rename() {
        let dir = std::env::temp_dir().join(Uuid::new_v4().to_string());
        std::fs::create_dir(&dir).unwrap();
        let path = dir.join("server.db");
        let db = Connection::open(&path).unwrap();
        db.execute_batch("CREATE TABLE servers(type INTEGER, name TEXT, property TEXT, proxyJump TEXT);
            INSERT INTO servers VALUES (1, 'test', '1:AAAAAQAAABYAVwBpAG4AdABlAHIAbQBpAG4AYQBsAAAABAAAABIAdABlAHgAdABjAG8AZABlAGMAAAAKAAAAAAoAVQBUAEYALQA4AAAAEAB0AGUAcgBtAFQAeQBwAGUAAAAKAAAAAAoAdgB0ADEAMAAwAAAAEABmAG8AbgB0AFMAaQB6AGUAAAACAAAAAAwAAAASAGQAcgBhAGcAUABhAHMAdABlAAAAAQAB', 'gateway');
            INSERT INTO servers VALUES (1, 'gateway', '', '');
            INSERT INTO servers VALUES (1, 'orphan', '', 'missing');").unwrap();
        drop(db);
        std::fs::write(dir.join("FOSTerm.cfg"), r"[quickCommandBar]
sessionGroups=@Variant(\0\0\0\b\0\0\0\x2\0\0\0\x18\0s\0\x65\0s\0s\0i\0o\0n\0:\0t\0\x65\0s\0t\0\0\0\n\0\0\0\n\0L\0i\0n\0u\0x\0\0\0\x16\0s\0\x65\0s\0s\0i\0o\0n\0:\0\x61\0\x62\0\x63\0\0\0\n\0\0\0\x2~\xc4)").unwrap();
        let preview = preview_legacy_server_db(&path).unwrap();
        let plan = resolve_import_duplicates(&preview.sessions, &HashSet::from(["gateway".into()]), DuplicatePolicy::Rename);
        let host = plan.to_insert.iter().find(|s| s.name == "test").unwrap();
        let jump = plan.to_insert.iter().find(|s| s.name == "gateway (2)").unwrap();
        assert_eq!(host.jump_session_id.as_ref(), Some(&jump.id));
        assert_eq!(host.term_type, "vt100");
        assert_eq!(host.quick_cmd_group.as_deref(), Some("Linux"));
        assert_eq!(preview.warnings.len(), 1);
        assert!(plan.to_insert.iter().find(|s| s.name == "orphan").unwrap().jump_session_id.is_some());
        std::fs::remove_dir_all(&dir).unwrap();
    }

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

    #[test]
    fn m8_3_wal_sftp_multihop_identities_encoding_and_corrupt_fields() {
        let dir = std::env::temp_dir().join(format!("fosterm_m8_3_{}", Uuid::new_v4().simple()));
        std::fs::create_dir_all(&dir).unwrap();
        let db_path = dir.join("server.db");

        // Keep WAL writer connection OPEN while preview_legacy_server_db snapshots server.db + -wal + -shm!
        let writer = Connection::open(&db_path).unwrap();
        writer
            .execute_batch(
                r#"
                PRAGMA journal_mode = WAL;
                CREATE TABLE identities(name TEXT, prvKey TEXT, delFlag INT DEFAULT 0);
                INSERT INTO identities VALUES ('corp_key', 'ENC_PRIV_KEY', 0);
                CREATE TABLE servers(
                    type INT, name TEXT, host TEXT, port INT, loginName TEXT,
                    loginPassword TEXT, identityFile TEXT, groupName TEXT, path TEXT,
                    memo TEXT, property TEXT, baudRate TEXT, proxyJump TEXT, delFlag INT DEFAULT 0
                );
                INSERT INTO servers VALUES (1, 'hop1', '10.0.0.1', 22, 'ops', '', 'corp_key', '', 'LegacyPath', '', '', '', '', 0);
                INSERT INTO servers VALUES (1, 'hop2', '10.0.0.2', 2200, 'ops', '', '', 'Prod', '', '', '{"termType":"vt220","textCodec":"GB18030"}', '', 'hop1', 0);
                INSERT INTO servers VALUES (2, 'sftp-box', '10.0.0.3', 2222, 'ftp', '', '', 'Prod', '', '', '', '', 'hop2', 0);
                INSERT INTO servers VALUES (1, 'bad-row', '10.0.0.4', 99999, 'ops', '', '', 'Default', '', '1:corrupt_base64', '', '', 'bad-row', 0);
                INSERT INTO servers VALUES (6, 'bad-baud', 'COM9', 0, '', '', '', 'Serial', '', '', '', 'not_a_number', '', 0);
                "#,
            )
            .unwrap();

        let preview = preview_legacy_server_db(&db_path).unwrap();
        drop(writer);
        let _ = std::fs::remove_dir_all(&dir);

        assert_eq!(preview.sessions.len(), 5, "all WAL uncheckpointed rows read");

        let hop1 = preview.sessions.iter().find(|s| s.name == "hop1").unwrap();
        assert_eq!(hop1.group, "LegacyPath", "pre-v2 path column fallback works");
        assert!(hop1.private_key_path.is_none(), "named identity table ref not blindly used as path");
        assert!(preview.credentials_needing_reentry.contains(&"hop1".to_string()));

        let hop2 = preview.sessions.iter().find(|s| s.name == "hop2").unwrap();
        assert_eq!(hop2.encoding, "GB18030");
        assert_eq!(hop2.term_type, "vt220");

        let sftp = preview.sessions.iter().find(|s| s.name == "sftp-box").unwrap();
        assert_eq!(sftp.protocol, Protocol::Sftp, "type=2 preserves SftpOnly intent");
        let route = sftp.ssh_route(&preview.sessions).unwrap();
        assert_eq!(route.len(), 3, "3-hop chain sftp-box -> hop2 -> hop1 resolved");
        assert_eq!(route[1].name, "hop2");
        assert_eq!(route[2].name, "hop1");

        let bad = preview.sessions.iter().find(|s| s.name == "bad-row").unwrap();
        assert_eq!(bad.port, 22, "out-of-range port falls back safely");
        assert!(bad.ssh_route(&preview.sessions).is_err(), "self-jump blocked");

        let ser = preview.sessions.iter().find(|s| s.name == "bad-baud").unwrap();
        assert_eq!(ser.serial.baud_rate, 115200);
        assert!(preview.warnings.len() >= 4, "warnings: {:?}", preview.warnings);
    }
}
