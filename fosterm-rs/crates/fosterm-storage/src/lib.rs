//! Bundled SQLite storage layer for FOSTerm.
//!
//! Stores sessions, hierarchical groups, quick commands, per-session quick-command
//! group memory, sanitized command history, and global settings in `%LOCALAPPDATA%\FOSTerm\fosterm.db`.

use chrono::{DateTime, Utc};
use fosterm_core::{
    AppSettings, AuthMethod, PlaybookProfile, Protocol, QuickCommand, RdpConfig, SessionConfig,
    SshTunnelRule, StandaloneTunnel, WorkspaceSnapshot,
};
use rusqlite::{params, Connection, OptionalExtension};
use serde::{Deserialize, Serialize};
use std::path::{Path, PathBuf};
use thiserror::Error;

#[derive(Debug, Default, Serialize, Deserialize)]
struct SessionExtJson {
    #[serde(default)]
    jump_session_id: Option<String>,
    #[serde(default)]
    local_forwards: Vec<SshTunnelRule>,
    #[serde(default)]
    rdp: RdpConfig,
}

#[derive(Debug, Error)]
pub enum StorageError {
    #[error("sqlite error: {0}")]
    Sql(#[from] rusqlite::Error),
    #[error("json error: {0}")]
    Json(#[from] serde_json::Error),
    #[error("io error: {0}")]
    Io(#[from] std::io::Error),
    #[error("session name '{0}' already exists")]
    DuplicateSessionName(String),
    #[error("会话仍被 {0} 用作跳板机，无法删除")]
    JumpInUse(String),
    #[error("session not found: {0}")]
    NotFound(String),
    #[error("invalid backup file: {0}")]
    InvalidBackup(String),
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct KnownHostRecord {
    pub host: String,
    pub port: u16,
    pub key_type: String,
    pub fingerprint: String,
    pub public_key_b64: String,
    pub updated_at: String,
}

pub struct Storage {
    conn: Connection,
    db_path: Option<PathBuf>,
    temporary: bool,
}

impl Storage {
    /// Default per-user data directory.
    /// Honors `FOSTERM_DATA_DIR` when set so tests & parallel profiles stay completely isolated.
    pub fn default_data_dir() -> PathBuf {
        if let Ok(custom) = std::env::var("FOSTERM_DATA_DIR") {
            let trimmed = custom.trim();
            if !trimmed.is_empty() {
                return PathBuf::from(trimmed);
            }
        }
        dirs::data_local_dir()
            .unwrap_or_else(|| PathBuf::from("."))
            .join("FOSTerm")
    }

    pub fn default_db_path() -> PathBuf {
        Self::default_data_dir().join("fosterm.db")
    }

    pub fn open_default() -> Result<Self, StorageError> {
        let dir = Self::default_data_dir();
        std::fs::create_dir_all(&dir)?;
        Self::open(dir.join("fosterm.db"))
    }

    pub fn open(path: impl AsRef<Path>) -> Result<Self, StorageError> {
        let path_buf = path.as_ref().to_path_buf();
        let conn = Connection::open(&path_buf)?;
        // Verify database integrity upfront so corrupted files never appear as empty profiles.
        let check: String = conn.query_row("PRAGMA quick_check(1)", [], |r| r.get(0))?;
        if !check.eq_ignore_ascii_case("ok") {
            return Err(StorageError::Sql(rusqlite::Error::InvalidParameterName(
                format!("database integrity check failed: {check}"),
            )));
        }
        let storage = Self {
            conn,
            db_path: Some(path_buf),
            temporary: false,
        };
        storage.init_schema()?;
        Ok(storage)
    }

    pub fn open_in_memory() -> Result<Self, StorageError> {
        let conn = Connection::open_in_memory()?;
        let storage = Self {
            conn,
            db_path: None,
            temporary: true,
        };
        storage.init_schema()?;
        Ok(storage)
    }

    pub fn is_temporary(&self) -> bool {
        self.temporary
    }

    pub fn db_path(&self) -> Option<&Path> {
        self.db_path.as_deref()
    }

    fn init_schema(&self) -> Result<(), StorageError> {
        self.conn.execute_batch(
            r#"
            PRAGMA journal_mode = WAL;
            PRAGMA foreign_keys = ON;

            CREATE TABLE IF NOT EXISTS sessions (
                id TEXT PRIMARY KEY,
                name TEXT NOT NULL UNIQUE,
                group_path TEXT NOT NULL DEFAULT 'Default',
                protocol TEXT NOT NULL,
                host TEXT NOT NULL DEFAULT '',
                port INTEGER NOT NULL DEFAULT 22,
                username TEXT NOT NULL DEFAULT '',
                auth_method TEXT NOT NULL DEFAULT 'password',
                encrypted_password TEXT,
                private_key_path TEXT,
                encrypted_passphrase TEXT,
                term_type TEXT NOT NULL DEFAULT 'xterm-256color',
                encoding TEXT NOT NULL DEFAULT 'UTF-8',
                serial_json TEXT NOT NULL DEFAULT '{}',
                local_shell_json TEXT NOT NULL DEFAULT '{}',
                quick_cmd_group TEXT,
                input_overrides_json TEXT NOT NULL DEFAULT '{}',
                description TEXT NOT NULL DEFAULT '',
                updated_at TEXT NOT NULL
            );

            CREATE TABLE IF NOT EXISTS quick_commands (
                id TEXT PRIMARY KEY,
                group_name TEXT NOT NULL DEFAULT 'Default',
                label TEXT NOT NULL,
                command TEXT NOT NULL,
                auto_enter INTEGER NOT NULL DEFAULT 1,
                parse_escapes INTEGER NOT NULL DEFAULT 0,
                securecrt_mode INTEGER NOT NULL DEFAULT 0,
                description TEXT NOT NULL DEFAULT '',
                sort_order INTEGER NOT NULL DEFAULT 0
            );

            CREATE TABLE IF NOT EXISTS kv_settings (
                key TEXT PRIMARY KEY,
                value TEXT NOT NULL
            );

            CREATE TABLE IF NOT EXISTS command_history (
                id INTEGER PRIMARY KEY AUTOINCREMENT,
                command TEXT NOT NULL UNIQUE,
                use_count INTEGER NOT NULL DEFAULT 1,
                last_used_at TEXT NOT NULL
            );

            CREATE TABLE IF NOT EXISTS known_hosts (
                host TEXT NOT NULL,
                port INTEGER NOT NULL,
                key_type TEXT NOT NULL,
                fingerprint TEXT NOT NULL,
                public_key_b64 TEXT NOT NULL DEFAULT '',
                updated_at TEXT NOT NULL,
                PRIMARY KEY (host, port)
            );
            "#,
        )?;
        let _ = self.conn.execute(
            "ALTER TABLE sessions ADD COLUMN input_overrides_json TEXT NOT NULL DEFAULT '{}'",
            [],
        );
        let _ = self.conn.execute(
            "ALTER TABLE sessions ADD COLUMN last_connected_at TEXT",
            [],
        );
        let _ = self.conn.execute(
            "ALTER TABLE sessions ADD COLUMN ext_json TEXT NOT NULL DEFAULT '{}'",
            [],
        );
        let _ = self.conn.execute(
            "ALTER TABLE sessions ADD COLUMN sort_order INTEGER NOT NULL DEFAULT 0",
            [],
        );
        let _ = self.conn.execute(
            "ALTER TABLE quick_commands ADD COLUMN color TEXT NOT NULL DEFAULT ''",
            [],
        );
        Ok(())
    }

    // ==================== Sessions ====================

    pub fn list_sessions(&self) -> Result<Vec<SessionConfig>, StorageError> {
        let mut stmt = self.conn.prepare(
            "SELECT id, name, group_path, protocol, host, port, username, auth_method,
                    encrypted_password, private_key_path, encrypted_passphrase, term_type,
                    encoding, serial_json, local_shell_json, quick_cmd_group,
                    input_overrides_json, description, updated_at, COALESCE(ext_json, '{}'),
                    COALESCE(sort_order, 0)
             FROM sessions
             ORDER BY group_path COLLATE NOCASE ASC, sort_order ASC, name COLLATE NOCASE ASC",
        )?;
        let rows = stmt.query_map([], |row| {
            let protocol_str: String = row.get(3)?;
            let auth_str: String = row.get(7)?;
            let serial_json: String = row.get(13)?;
            let local_json: String = row.get(14)?;
            let input_json: String = row.get(16)?;
            let updated_str: String = row.get(18)?;
            let ext_str: String = row.get(19)?;
            let ext: SessionExtJson = serde_json::from_str(&ext_str).map_err(|e|
                rusqlite::Error::FromSqlConversionFailure(19, rusqlite::types::Type::Text, Box::new(e)))?;
            Ok(SessionConfig {
                id: row.get(0)?,
                name: row.get(1)?,
                group: row.get(2)?,
                protocol: serde_json::from_str(&format!("\"{}\"", protocol_str))
                    .unwrap_or(Protocol::Ssh),
                host: row.get(4)?,
                port: row.get::<_, i64>(5)? as u16,
                username: row.get(6)?,
                auth_method: serde_json::from_str(&format!("\"{}\"", auth_str))
                    .unwrap_or(AuthMethod::Password),
                encrypted_password: row.get(8)?,
                private_key_path: row.get(9)?,
                encrypted_passphrase: row.get(10)?,
                term_type: row.get(11)?,
                encoding: row.get(12)?,
                serial: serde_json::from_str(&serial_json).unwrap_or_default(),
                local_shell: serde_json::from_str(&local_json).unwrap_or_default(),
                jump_session_id: ext.jump_session_id,
                local_forwards: ext.local_forwards,
                rdp: ext.rdp,
                quick_cmd_group: row.get(15)?,
                input_overrides: serde_json::from_str(&input_json).unwrap_or_default(),
                sort_order: row.get::<_, i64>(20)? as i32,
                description: row.get(17)?,
                updated_at: DateTime::parse_from_rfc3339(&updated_str)
                    .map(|dt| dt.with_timezone(&Utc))
                    .unwrap_or_else(|_| Utc::now()),
            })
        })?;

        let mut out = Vec::new();
        for r in rows {
            out.push(r?);
        }
        Ok(out)
    }

    /// Insert a new session or update an existing session by `id`.
    /// Rejects duplicate names cleanly at the database constraint layer.
    pub fn upsert_session(&self, session: &SessionConfig) -> Result<(), StorageError> {
        let protocol_str = serde_json::to_string(&session.protocol)?;
        let protocol_str = protocol_str.trim_matches('"');
        let auth_str = serde_json::to_string(&session.auth_method)?;
        let auth_str = auth_str.trim_matches('"');
        let serial_json = serde_json::to_string(&session.serial)?;
        let local_json = serde_json::to_string(&session.local_shell)?;
        let input_json = serde_json::to_string(&session.input_overrides)?;
        let ext_json = serde_json::to_string(&SessionExtJson {
            jump_session_id: session.jump_session_id.clone(),
            local_forwards: session.local_forwards.clone(),
            rdp: session.rdp.clone(),
        })?;
        let updated_at = Utc::now().to_rfc3339();

        let existing_by_name: Option<String> = self
            .conn
            .query_row(
                "SELECT id FROM sessions WHERE name = ?1",
                params![session.name],
                |r| r.get(0),
            )
            .optional()?;
        if let Some(other_id) = existing_by_name {
            if other_id != session.id {
                return Err(StorageError::DuplicateSessionName(session.name.clone()));
            }
        }

        self.conn.execute(
            "INSERT INTO sessions (
                id, name, group_path, protocol, host, port, username, auth_method,
                encrypted_password, private_key_path, encrypted_passphrase, term_type,
                encoding, serial_json, local_shell_json, quick_cmd_group,
                input_overrides_json, description, updated_at, ext_json, sort_order
             ) VALUES (?1, ?2, ?3, ?4, ?5, ?6, ?7, ?8, ?9, ?10, ?11, ?12, ?13, ?14, ?15, ?16, ?17, ?18, ?19, ?20, ?21)
             ON CONFLICT(id) DO UPDATE SET
                name = excluded.name,
                group_path = excluded.group_path,
                protocol = excluded.protocol,
                host = excluded.host,
                port = excluded.port,
                username = excluded.username,
                auth_method = excluded.auth_method,
                encrypted_password = excluded.encrypted_password,
                private_key_path = excluded.private_key_path,
                encrypted_passphrase = excluded.encrypted_passphrase,
                term_type = excluded.term_type,
                encoding = excluded.encoding,
                serial_json = excluded.serial_json,
                local_shell_json = excluded.local_shell_json,
                quick_cmd_group = excluded.quick_cmd_group,
                input_overrides_json = excluded.input_overrides_json,
                description = excluded.description,
                updated_at = excluded.updated_at,
                ext_json = excluded.ext_json,
                sort_order = excluded.sort_order",
            params![
                session.id,
                session.name,
                if session.group.trim().is_empty() { "Default" } else { session.group.trim() },
                protocol_str,
                session.host,
                session.port as i64,
                session.username,
                auth_str,
                session.encrypted_password,
                session.private_key_path,
                session.encrypted_passphrase,
                session.term_type,
                session.encoding,
                serial_json,
                local_json,
                session.quick_cmd_group,
                input_json,
                session.description,
                updated_at,
                ext_json,
                session.sort_order as i64,
            ],
        )?;
        Ok(())
    }

    /// Atomically rename a session by ID; database UNIQUE constraint guarantees zero silent overwrite.
    pub fn rename_session(&self, id: &str, new_name: &str) -> Result<(), StorageError> {
        let affected = self
            .conn
            .execute(
                "UPDATE sessions SET name = ?1, updated_at = ?2 WHERE id = ?3",
                params![new_name, Utc::now().to_rfc3339(), id],
            )
            .map_err(|e| match e {
                rusqlite::Error::SqliteFailure(err, _)
                    if err.code == rusqlite::ErrorCode::ConstraintViolation =>
                {
                    StorageError::DuplicateSessionName(new_name.to_string())
                }
                other => StorageError::Sql(other),
            })?;
        if affected != 1 {
            return Err(StorageError::NotFound(id.to_string()));
        }
        Ok(())
    }

    /// All data accepted in a single import preview commits together.
    pub fn import_profile(
        &self,
        sessions: &[SessionConfig],
        commands: &[QuickCommand],
        settings: Option<&AppSettings>,
    ) -> Result<Vec<SessionConfig>, StorageError> {
        let tx = self.conn.unchecked_transaction()?;
        for session in sessions {
            self.upsert_session(session)?;
        }
        for command in commands {
            self.upsert_quick_command(command)?;
        }
        if let Some(settings) = settings {
            self.save_settings(settings)?;
        }
        let reloaded = self.list_sessions()?;
        tx.commit()?;
        Ok(reloaded)
    }

    pub fn import_sessions(&self, batch: &[SessionConfig]) -> Result<(), StorageError> {
        let tx = self.conn.unchecked_transaction()?;
        for session in batch {
            self.upsert_session(session)?;
        }
        tx.commit()?;
        Ok(())
    }

    pub fn delete_session(&self, id: &str) -> Result<(), StorageError> {
        let tx = self.conn.unchecked_transaction()?;
        if let Some(user) = self.list_sessions()?.into_iter()
            .find(|s| s.id != id && s.jump_session_id.as_deref() == Some(id)) {
            return Err(StorageError::JumpInUse(user.name));
        }
        tx.execute("DELETE FROM sessions WHERE id = ?1", params![id])?;
        tx.commit()?;
        Ok(())
    }

    /// Atomically move multiple sessions to `new_group` (M10.1 batch op).
    pub fn batch_move_sessions_group(&self, ids: &[String], new_group: &str) -> Result<usize, StorageError> {
        let grp = if new_group.trim().is_empty() { "Default" } else { new_group.trim() };
        let now = Utc::now().to_rfc3339();
        let tx = self.conn.unchecked_transaction()?;
        let mut moved = 0usize;
        for id in ids {
            moved += tx.execute(
                "UPDATE sessions SET group_path = ?1, updated_at = ?2 WHERE id = ?3",
                params![grp, now, id],
            )?;
        }
        tx.commit()?;
        Ok(moved)
    }

    /// Atomically delete multiple sessions, protecting any target still referenced as a jump host
    /// by a remaining (non-deleted) session. Returns `(deleted_count, blocked_names)`.
    pub fn batch_delete_sessions(&self, ids: &[String]) -> Result<(usize, Vec<String>), StorageError> {
        let target_set: std::collections::HashSet<&str> = ids.iter().map(String::as_str).collect();
        let tx = self.conn.unchecked_transaction()?;
        let all = self.list_sessions()?;
        let mut blocked = Vec::new();
        let mut deletable = Vec::new();
        for id in ids {
            let referenced_by_survivor = all.iter().any(|s| {
                !target_set.contains(s.id.as_str()) && s.jump_session_id.as_deref() == Some(id.as_str())
            });
            if referenced_by_survivor {
                if let Some(s) = all.iter().find(|x| &x.id == id) {
                    blocked.push(s.name.clone());
                }
            } else {
                deletable.push(id.as_str());
            }
        }
        let mut deleted = 0usize;
        for id in deletable {
            deleted += tx.execute("DELETE FROM sessions WHERE id = ?1", params![id])?;
        }
        tx.commit()?;
        Ok((deleted, blocked))
    }

    /// Persist explicit display order across a slice of session IDs (M10.1 reorder).
    pub fn reorder_sessions(&self, ordered_ids: &[String]) -> Result<(), StorageError> {
        let tx = self.conn.unchecked_transaction()?;
        for (idx, id) in ordered_ids.iter().enumerate() {
            tx.execute(
                "UPDATE sessions SET sort_order = ?1 WHERE id = ?2",
                params![idx as i64, id],
            )?;
        }
        tx.commit()?;
        Ok(())
    }

    /// Record the most recent connection timestamp for a saved session.
    pub fn mark_session_connected(&self, id: &str) -> Result<(), StorageError> {
        self.conn.execute(
            "UPDATE sessions SET last_connected_at = ?1 WHERE id = ?2",
            params![Utc::now().to_rfc3339(), id],
        )?;
        Ok(())
    }

    /// Return the most recently connected session IDs (newest first).
    pub fn list_recent_session_ids(&self, limit: usize) -> Result<Vec<String>, StorageError> {
        let mut stmt = self.conn.prepare(
            "SELECT id FROM sessions
             WHERE last_connected_at IS NOT NULL AND last_connected_at != ''
             ORDER BY last_connected_at DESC
             LIMIT ?1",
        )?;
        let rows = stmt.query_map(params![limit as i64], |r| r.get(0))?;
        let mut out = Vec::new();
        for r in rows {
            out.push(r?);
        }
        Ok(out)
    }

    // ==================== SSH Known Hosts (TOFU) ====================

    pub fn get_known_host(&self, host: &str, port: u16) -> Result<Option<KnownHostRecord>, StorageError> {
        let key_host = host.trim().to_ascii_lowercase();
        let row = self
            .conn
            .query_row(
                "SELECT host, port, key_type, fingerprint, public_key_b64, updated_at
                 FROM known_hosts WHERE host = ?1 AND port = ?2",
                params![key_host, port as i64],
                |r| {
                    Ok(KnownHostRecord {
                        host: r.get(0)?,
                        port: r.get::<_, i64>(1)? as u16,
                        key_type: r.get(2)?,
                        fingerprint: r.get(3)?,
                        public_key_b64: r.get(4)?,
                        updated_at: r.get(5)?,
                    })
                },
            )
            .optional()?;
        Ok(row)
    }

    pub fn upsert_known_host(
        &self,
        host: &str,
        port: u16,
        key_type: &str,
        fingerprint: &str,
        public_key_b64: &str,
    ) -> Result<(), StorageError> {
        let key_host = host.trim().to_ascii_lowercase();
        self.conn.execute(
            "INSERT INTO known_hosts (host, port, key_type, fingerprint, public_key_b64, updated_at)
             VALUES (?1, ?2, ?3, ?4, ?5, ?6)
             ON CONFLICT(host, port) DO UPDATE SET
                key_type = excluded.key_type,
                fingerprint = excluded.fingerprint,
                public_key_b64 = excluded.public_key_b64,
                updated_at = excluded.updated_at",
            params![
                key_host,
                port as i64,
                key_type,
                fingerprint,
                public_key_b64,
                Utc::now().to_rfc3339(),
            ],
        )?;
        Ok(())
    }

    pub fn list_known_hosts(&self) -> Result<Vec<KnownHostRecord>, StorageError> {
        let mut stmt = self.conn.prepare(
            "SELECT host, port, key_type, fingerprint, public_key_b64, updated_at
             FROM known_hosts
             ORDER BY host COLLATE NOCASE ASC, port ASC",
        )?;
        let rows = stmt.query_map([], |r| {
            Ok(KnownHostRecord {
                host: r.get(0)?,
                port: r.get::<_, i64>(1)? as u16,
                key_type: r.get(2)?,
                fingerprint: r.get(3)?,
                public_key_b64: r.get(4)?,
                updated_at: r.get(5)?,
            })
        })?;
        let mut out = Vec::new();
        for r in rows {
            out.push(r?);
        }
        Ok(out)
    }

    pub fn delete_known_host(&self, host: &str, port: u16) -> Result<(), StorageError> {
        let key_host = host.trim().to_ascii_lowercase();
        self.conn.execute(
            "DELETE FROM known_hosts WHERE host = ?1 AND port = ?2",
            params![key_host, port as i64],
        )?;
        Ok(())
    }

    /// Persist per-session quick-command group memory without affecting other sessions.
    pub fn set_session_quick_cmd_group(
        &self,
        session_id: &str,
        group: Option<&str>,
    ) -> Result<(), StorageError> {
        self.conn.execute(
            "UPDATE sessions SET quick_cmd_group = ?1 WHERE id = ?2",
            params![group, session_id],
        )?;
        Ok(())
    }

    // ==================== Quick Commands ====================

    pub fn list_quick_commands(&self) -> Result<Vec<QuickCommand>, StorageError> {
        let mut stmt = self.conn.prepare(
            "SELECT id, group_name, label, command, auto_enter, parse_escapes,
                    securecrt_mode, description, sort_order, COALESCE(color, '')
             FROM quick_commands
             ORDER BY group_name COLLATE NOCASE ASC, sort_order ASC, label COLLATE NOCASE ASC",
        )?;
        let rows = stmt.query_map([], |row| {
            Ok(QuickCommand {
                id: row.get(0)?,
                group: row.get(1)?,
                label: row.get(2)?,
                command: row.get(3)?,
                color: row.get(9)?,
                auto_enter: row.get::<_, i64>(4)? != 0,
                parse_escapes: row.get::<_, i64>(5)? != 0,
                securecrt_mode: row.get::<_, i64>(6)? != 0,
                description: row.get(7)?,
                sort_order: row.get::<_, i64>(8)? as i32,
            })
        })?;
        let mut out = Vec::new();
        for r in rows {
            out.push(r?);
        }
        Ok(out)
    }

    pub fn upsert_quick_command(&self, cmd: &QuickCommand) -> Result<(), StorageError> {
        self.conn.execute(
            "INSERT INTO quick_commands (
                id, group_name, label, command, auto_enter, parse_escapes,
                securecrt_mode, description, sort_order, color
             ) VALUES (?1, ?2, ?3, ?4, ?5, ?6, ?7, ?8, ?9, ?10)
             ON CONFLICT(id) DO UPDATE SET
                group_name = excluded.group_name,
                label = excluded.label,
                command = excluded.command,
                auto_enter = excluded.auto_enter,
                parse_escapes = excluded.parse_escapes,
                securecrt_mode = excluded.securecrt_mode,
                description = excluded.description,
                sort_order = excluded.sort_order,
                color = excluded.color",
            params![
                cmd.id,
                if cmd.group.trim().is_empty() { "Default" } else { cmd.group.trim() },
                cmd.label,
                cmd.command,
                cmd.auto_enter as i64,
                cmd.parse_escapes as i64,
                cmd.securecrt_mode as i64,
                cmd.description,
                cmd.sort_order as i64,
                cmd.color,
            ],
        )?;
        Ok(())
    }

    pub fn import_quick_commands(&self, batch: &[QuickCommand]) -> Result<(), StorageError> {
        let tx = self.conn.unchecked_transaction()?;
        for cmd in batch {
            self.upsert_quick_command(cmd)?;
        }
        tx.commit()?;
        Ok(())
    }

    pub fn delete_quick_command(&self, id: &str) -> Result<(), StorageError> {
        self.conn
            .execute("DELETE FROM quick_commands WHERE id = ?1", params![id])?;
        Ok(())
    }

    // ==================== Command History ====================

    pub fn record_command_history(&self, cmd: &str) -> Result<(), StorageError> {
        let trimmed = cmd.trim();
        if trimmed.len() < 2 || is_sensitive_command(trimmed) {
            return Ok(());
        }
        self.conn.execute(
            "INSERT INTO command_history (command, use_count, last_used_at)
             VALUES (?1, 1, ?2)
             ON CONFLICT(command) DO UPDATE SET
                use_count = command_history.use_count + 1,
                last_used_at = excluded.last_used_at",
            params![trimmed, Utc::now().to_rfc3339()],
        )?;
        // Cap stored history at 1500 entries.
        self.conn.execute(
            "DELETE FROM command_history WHERE id NOT IN (
                SELECT id FROM command_history ORDER BY last_used_at DESC LIMIT 1500
             )",
            [],
        )?;
        Ok(())
    }

    pub fn search_command_history(
        &self,
        prefix: &str,
        limit: usize,
    ) -> Result<Vec<String>, StorageError> {
        let trimmed = prefix.trim();
        if trimmed.is_empty() {
            return Ok(Vec::new());
        }
        let pattern = format!("{}%", trimmed);
        let mut stmt = self.conn.prepare(
            "SELECT command FROM command_history
             WHERE command LIKE ?1 AND command != ?2
             ORDER BY use_count DESC, last_used_at DESC
             LIMIT ?3",
        )?;
        let rows = stmt.query_map(params![pattern, trimmed, limit as i64], |r| r.get(0))?;
        let mut out = Vec::new();
        for r in rows {
            out.push(r?);
        }
        Ok(out)
    }

    // ==================== Settings ====================

    pub fn load_settings(&self) -> Result<AppSettings, StorageError> {
        let raw: Option<String> = self
            .conn
            .query_row(
                "SELECT value FROM kv_settings WHERE key = 'app_settings'",
                [],
                |r| r.get(0),
            )
            .optional()?;
        match raw {
            Some(json) => Ok(serde_json::from_str(&json)?),
            None => Ok(AppSettings::default()),
        }
    }

    pub fn save_settings(&self, settings: &AppSettings) -> Result<(), StorageError> {
        let json = serde_json::to_string(settings)?;
        self.conn.execute(
            "INSERT INTO kv_settings (key, value) VALUES ('app_settings', ?1)
             ON CONFLICT(key) DO UPDATE SET value = excluded.value",
            params![json],
        )?;
        Ok(())
    }

    // ==================== Workspace Restore Snapshot (M13) ====================

    pub fn load_workspace_snapshot(&self) -> Result<WorkspaceSnapshot, StorageError> {
        let raw: Option<String> = self
            .conn
            .query_row(
                "SELECT value FROM kv_settings WHERE key = 'workspace_snapshot'",
                [],
                |r| r.get(0),
            )
            .optional()?;
        match raw {
            Some(json) => Ok(serde_json::from_str(&json)?),
            None => Ok(WorkspaceSnapshot::default()),
        }
    }

    pub fn save_workspace_snapshot(&self, snap: &WorkspaceSnapshot) -> Result<(), StorageError> {
        let json = serde_json::to_string(snap)?;
        self.conn.execute(
            "INSERT INTO kv_settings (key, value) VALUES ('workspace_snapshot', ?1)
             ON CONFLICT(key) DO UPDATE SET value = excluded.value",
            params![json],
        )?;
        Ok(())
    }

    pub fn load_tunnels(&self) -> Result<Vec<StandaloneTunnel>, StorageError> {
        let raw: Option<String> = self
            .conn
            .query_row(
                "SELECT value FROM kv_settings WHERE key = 'standalone_tunnels'",
                [],
                |r| r.get(0),
            )
            .optional()?;
        match raw {
            Some(json) => Ok(serde_json::from_str(&json)?),
            None => Ok(Vec::new()),
        }
    }

    pub fn save_tunnels(&self, tunnels: &[StandaloneTunnel]) -> Result<(), StorageError> {
        let json = serde_json::to_string(tunnels)?;
        self.conn.execute(
            "INSERT INTO kv_settings (key, value) VALUES ('standalone_tunnels', ?1)
             ON CONFLICT(key) DO UPDATE SET value = excluded.value",
            params![json],
        )?;
        Ok(())
    }

    pub fn load_playbooks(&self) -> Result<Vec<PlaybookProfile>, StorageError> {
        let raw: Option<String> = self
            .conn
            .query_row(
                "SELECT value FROM kv_settings WHERE key = 'playbooks'",
                [],
                |r| r.get(0),
            )
            .optional()?;
        match raw {
            Some(json) => Ok(serde_json::from_str(&json)?),
            None => Ok(Vec::new()),
        }
    }

    pub fn save_playbooks(&self, playbooks: &[PlaybookProfile]) -> Result<(), StorageError> {
        let json = serde_json::to_string(playbooks)?;
        self.conn.execute(
            "INSERT INTO kv_settings (key, value) VALUES ('playbooks', ?1)
             ON CONFLICT(key) DO UPDATE SET value = excluded.value",
            params![json],
        )?;
        Ok(())
    }

    /// M14: Create an atomic, WAL-consistent SQLite backup snapshot via `VACUUM INTO` staged through a temp file.
    pub fn backup_to_file(&self, dest: impl AsRef<Path>) -> Result<(), StorageError> {
        let dest = dest.as_ref();
        if let Some(active) = self.db_path.as_deref() {
            if active == dest || (dest.exists() && active.canonicalize()? == dest.canonicalize()?) {
                return Err(StorageError::InvalidBackup(
                    "备份目标路径不能与当前活动数据库相同".into(),
                ));
            }
        }
        if let Some(parent) = dest.parent() {
            if !parent.as_os_str().is_empty() {
                std::fs::create_dir_all(parent)?;
            }
        }
        let tmp = dest.with_extension(format!("bak.tmp.{}", uuid::Uuid::new_v4()));
        let result = (|| {
            self.conn.execute("VACUUM INTO ?1", params![tmp.to_string_lossy()])?;
            Self::validate_backup_file(&tmp)?;
            // Replace without first deleting the previous snapshot.
            std::fs::rename(&tmp, dest)?;
            Ok(())
        })();
        if result.is_err() {
            let _ = std::fs::remove_file(&tmp);
        }
        result
    }

    /// One SQLite backup step copies a consistent snapshot, including committed WAL pages.
    /// Dropping an unfinished backup rolls back the destination transaction (also on BUSY).
    fn copy_database(source: &Connection, dest: &mut Connection) -> Result<(), StorageError> {
        use rusqlite::backup::{Backup, StepResult};
        let backup = Backup::new(source, dest)?;
        match backup.step(-1)? {
            StepResult::Done => Ok(()),
            state => Err(StorageError::InvalidBackup(format!("无法完成数据库快照: {state:?}"))),
        }
    }

    fn stage_backup(path: &Path) -> Result<Self, StorageError> {
        if !path.is_file() || path.metadata()?.len() < 100 {
            return Err(StorageError::InvalidBackup("备份文件不存在或长度异常".into()));
        }
        let source = Connection::open_with_flags(path, rusqlite::OpenFlags::SQLITE_OPEN_READ_ONLY)?;
        let mut staged = Self {
            conn: Connection::open_in_memory()?,
            temporary: true,
            db_path: None,
        };
        Self::copy_database(&source, &mut staged.conn)?;
        let check: String = staged.conn.query_row("PRAGMA quick_check(1)", [], |r| r.get(0))?;
        if !check.eq_ignore_ascii_case("ok") {
            return Err(StorageError::InvalidBackup(format!("数据库损坏: {check}")));
        }
        // Verify identity before init_schema can create missing tables. Migrate only the copy.
        let sessions: bool = staged.conn.query_row(
            "SELECT EXISTS(SELECT 1 FROM sqlite_master WHERE type='table' AND name='sessions')",
            [], |r| r.get(0),
        )?;
        if !sessions {
            return Err(StorageError::InvalidBackup("备份文件缺少 sessions 表".into()));
        }
        staged.init_schema()?;
        staged.list_sessions()?;
        staged.list_quick_commands()?;
        staged.list_known_hosts()?;
        staged.list_recent_session_ids(1)?;
        staged.conn.prepare("SELECT command, use_count, last_used_at FROM command_history")?;
        staged.load_settings()?;
        staged.load_tunnels()?;
        staged.load_playbooks()?;
        staged.load_workspace_snapshot()?;
        Ok(staged)
    }

    pub fn validate_backup_file(path: impl AsRef<Path>) -> Result<usize, StorageError> {
        Ok(Self::stage_backup(path.as_ref())?.list_sessions()?.len())
    }

    pub fn restore_from_file(&mut self, path: impl AsRef<Path>) -> Result<usize, StorageError> {
        Ok(self.restore_profile(path)?.0.len())
    }

    /// Prepare the UI data before publishing. No fallible operations after the SQLite commit.
    pub fn restore_profile(
        &mut self,
        path: impl AsRef<Path>,
    ) -> Result<(Vec<SessionConfig>, Vec<QuickCommand>, AppSettings), StorageError> {
        let path = path.as_ref();
        let active = self.db_path.as_deref().ok_or_else(|| {
            StorageError::InvalidBackup("当前处于临时内存模式，无法执行数据库恢复".into())
        })?;
        if active.canonicalize()? == path.canonicalize()? {
            return Err(StorageError::InvalidBackup("恢复来源不能是当前活动数据库".into()));
        }
        let staged = Self::stage_backup(path)?;
        let data = (staged.list_sessions()?, staged.list_quick_commands()?, staged.load_settings()?);
        self.backup_to_file(active.with_extension("pre-restore.bak"))?;
        Self::copy_database(&staged.conn, &mut self.conn)?;
        Ok(data)
    }
}

/// Filter out commands likely containing passwords, API tokens, or secrets.
pub fn is_sensitive_command(cmd: &str) -> bool {
    let lower = cmd.to_ascii_lowercase();
    for marker in [
        "password=",
        "passwd",
        "token=",
        "secret=",
        "api_key=",
        "apikey=",
        "authorization:",
        "bearer ",
        "sshpass ",
    ] {
        if lower.contains(marker) {
            return true;
        }
    }
    false
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn import_profile_rolls_back_on_command_or_settings_failure() {
        for table in ["quick_commands", "kv_settings"] {
            let db = Storage::open_in_memory().unwrap();
            db.conn.execute_batch(&format!(
                "CREATE TRIGGER fail BEFORE INSERT ON {table} BEGIN SELECT RAISE(ABORT,'failure'); END;"
            )).unwrap();
            assert!(db.import_profile(
                &[SessionConfig::new_ssh("test", "server", 22, "me")],
                &[QuickCommand::new("group", "label", "cmd")],
                Some(&AppSettings::default()),
            ).is_err());
            assert!(db.list_sessions().unwrap().is_empty());
            assert!(db.list_quick_commands().unwrap().is_empty());
        }
    }

    #[test]
    fn batch_rollback_and_jump_references() {
        let db = Storage::open_in_memory().unwrap();
        let gateway = SessionConfig::new_ssh("gateway", "gw", 22, "me");
        let mut host = SessionConfig::new_ssh("host", "server", 22, "me");
        host.jump_session_id = Some(gateway.id.clone());
        let duplicate = SessionConfig::new_ssh("host", "other", 22, "me");
        assert!(db.import_sessions(&[host.clone(), duplicate]).is_err());
        assert!(db.list_sessions().unwrap().is_empty());
        db.import_sessions(&[gateway.clone(), host]).unwrap();
        assert!(matches!(db.delete_session(&gateway.id), Err(StorageError::JumpInUse(_))));
        assert_eq!(db.list_sessions().unwrap().len(), 2);
    }

    #[test]
    fn session_crud_and_rename_collision_protection() {
        let db = Storage::open_in_memory().unwrap();
        let s1 = SessionConfig::new_ssh("prod-1", "10.0.0.1", 22, "root");
        let s2 = SessionConfig::new_ssh("prod-2", "10.0.0.2", 22, "root");
        db.upsert_session(&s1).unwrap();
        db.upsert_session(&s2).unwrap();

        // Duplicate rename must fail without overwriting s2.
        assert!(matches!(
            db.rename_session(&s1.id, "prod-2"),
            Err(StorageError::DuplicateSessionName(_))
        ));
        let all = db.list_sessions().unwrap();
        assert_eq!(all.len(), 2);

        // Per-session quick command group memory stays isolated.
        db.set_session_quick_cmd_group(&s1.id, Some("Cisco")).unwrap();
        let all = db.list_sessions().unwrap();
        let r1 = all.iter().find(|s| s.id == s1.id).unwrap();
        let r2 = all.iter().find(|s| s.id == s2.id).unwrap();
        assert_eq!(r1.quick_cmd_group.as_deref(), Some("Cisco"));
        assert_eq!(r2.quick_cmd_group, None);
    }

    #[test]
    fn sensitive_commands_are_not_recorded_in_history() {
        let db = Storage::open_in_memory().unwrap();
        db.record_command_history("export TOKEN=abc123").unwrap();
        db.record_command_history("kubectl get pods -A").unwrap();
        assert!(db.search_command_history("export", 5).unwrap().is_empty());
        assert_eq!(
            db.search_command_history("kube", 5).unwrap(),
            vec!["kubectl get pods -A".to_string()]
        );
    }

    #[test]
    fn known_hosts_tofu_and_corrupt_db_rejection() {
        let db = Storage::open_in_memory().unwrap();
        assert!(db.is_temporary());
        assert!(db.get_known_host("10.0.0.1", 22).unwrap().is_none());

        db.upsert_known_host("10.0.0.1", 22, "ssh-ed25519", "SHA256:abc", "AAAAB3...")
            .unwrap();
        let rec = db.get_known_host("10.0.0.1", 22).unwrap().unwrap();
        assert_eq!(rec.fingerprint, "SHA256:abc");
        assert_eq!(rec.key_type, "ssh-ed25519");
        // Port separation: port 2222 is a distinct host identity!
        assert!(db.get_known_host("10.0.0.1", 2222).unwrap().is_none());

        // Corrupted database file MUST fail explicitly instead of silently returning empty!
        let tmp = std::env::temp_dir().join(format!("fosterm_corrupt_{}.db", std::process::id()));
        std::fs::write(&tmp, b"NOT A VALID SQLITE DATABASE CONTENT 1234567890").unwrap();
        let open_res = Storage::open(&tmp);
        let _ = std::fs::remove_file(&tmp);
        assert!(open_res.is_err(), "corrupt DB must return Err");
    }

    #[test]
    fn m14_backup_and_isolated_restore_preserves_active_db_on_corrupt_file() {
        let dir = std::env::temp_dir().join(format!(
            "fosterm_m14_backup_{}",
            uuid::Uuid::new_v4().simple()
        ));
        std::fs::create_dir_all(&dir).unwrap();
        let active_db = dir.join("fosterm.db");
        let backup_db = dir.join("backup.db");
        let corrupt_file = dir.join("corrupt.db");
        let empty_schema_db = dir.join("wrong_schema.db");

        let mut st = Storage::open(&active_db).unwrap();
        let s1 = SessionConfig::new_ssh("Prod-Core", "10.0.0.1", 22, "ops");
        let s2 = SessionConfig::new_ssh("Prod-Edge", "10.0.0.2", 2222, "ops");
        st.upsert_session(&s1).unwrap();
        st.upsert_session(&s2).unwrap();

        let tun = StandaloneTunnel::new("DB-Fwd", &s1.id, 15432, "127.0.0.1", 5432);
        st.save_tunnels(&[tun.clone()]).unwrap();
        let pb = PlaybookProfile::new("HealthCheck", "Check uptime", "uptime\n@delay 100ms\ndf -h");
        st.save_playbooks(&[pb.clone()]).unwrap();

        // 1. Consistent WAL-safe backup
        st.backup_to_file(&backup_db).unwrap();
        assert_eq!(Storage::validate_backup_file(&backup_db).unwrap(), 2);

        // 2. Corrupt file restore MUST fail and leave active DB 100% untouched!
        std::fs::write(&corrupt_file, b"CORRUPTED_GARBAGE_PAYLOAD_0123456789".repeat(10)).unwrap();
        assert!(st.restore_from_file(&corrupt_file).is_err());
        assert_eq!(st.list_sessions().unwrap().len(), 2);

        // 3. Valid SQLite file missing FOSTerm schema MUST fail and leave active DB untouched!
        {
            let other = Connection::open(&empty_schema_db).unwrap();
            other.execute("CREATE TABLE unrelated (id INTEGER)", []).unwrap();
        }
        assert!(st.restore_from_file(&empty_schema_db).is_err());
        assert_eq!(st.list_sessions().unwrap().len(), 2);

        assert!(st.backup_to_file(&active_db).is_err());
        assert!(st.restore_from_file(&active_db).is_err());
        Connection::open(&empty_schema_db).unwrap().execute_batch(
            "CREATE TABLE sessions(id TEXT); INSERT INTO sessions VALUES ('wrong');"
        ).unwrap();
        assert!(st.restore_from_file(&empty_schema_db).is_err());
        assert_eq!(st.list_sessions().unwrap().len(), 2);

        // 4. Mutate active DB, then restore from valid backup -> restores exact prior state!
        let s3 = SessionConfig::new_ssh("Temp-Extra", "10.0.0.9", 22, "root");
        st.upsert_session(&s3).unwrap();
        st.delete_session(&s2.id).unwrap();
        assert_eq!(st.list_sessions().unwrap().len(), 2);
        assert!(st.list_sessions().unwrap().iter().any(|s| s.name == "Temp-Extra"));

        let safety = active_db.with_extension("pre-restore.bak");
        std::fs::create_dir(&safety).unwrap();
        assert!(st.restore_from_file(&backup_db).is_err());
        assert!(st.list_sessions().unwrap().iter().any(|s| s.name == "Temp-Extra"));
        std::fs::remove_dir(&safety).unwrap();

        // A concurrent writer prevents publication. The existing handle and file stay usable.
        let blocker = Connection::open(&active_db).unwrap();
        blocker.execute_batch("BEGIN IMMEDIATE").unwrap();
        st.conn.busy_timeout(std::time::Duration::from_millis(50)).unwrap();
        assert!(st.restore_from_file(&backup_db).is_err());
        blocker.execute_batch("ROLLBACK").unwrap();
        drop(blocker);
        assert!(st.list_sessions().unwrap().iter().any(|s| s.name == "Temp-Extra"));
        assert!(Storage::open(&active_db).unwrap().list_sessions().unwrap()
            .iter().any(|s| s.name == "Temp-Extra"));

        let restored_count = st.restore_from_file(&backup_db).unwrap();
        assert_eq!(restored_count, 2);
        assert!(Storage::open(&safety).unwrap().list_sessions().unwrap()
            .iter().any(|s| s.name == "Temp-Extra"));
        let after = st.list_sessions().unwrap();
        assert_eq!(after.len(), 2);
        assert!(after.iter().any(|s| s.name == "Prod-Core"));
        assert!(after.iter().any(|s| s.name == "Prod-Edge"));
        assert!(!after.iter().any(|s| s.name == "Temp-Extra"));
        assert_eq!(st.load_tunnels().unwrap(), vec![tun]);
        assert_eq!(st.load_playbooks().unwrap(), vec![pb]);

        drop(st);
        let _ = std::fs::remove_dir_all(&dir);
    }
}
