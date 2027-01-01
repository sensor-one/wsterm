use crate::app::*;
use crate::dialogs::{show_import_preview_dialog_titled, show_windterm_source_dialog};
use fosterm_import::{
    find_default_windterm_session_files, legacy::DuplicatePolicy, parse_windterm_from_path,
};
use std::path::Path;

/// Outcome summary of committing an import preview atomically into `Storage`.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct ImportCommitSummary {
    pub parsed_count: usize,
    pub writable_count: usize,
    pub written_count: usize,
    pub skipped_duplicates: usize,
    pub renamed_duplicates: usize,
    pub unsupported_count: usize,
    pub skipped_items_count: usize,
    pub blocked_jump_count: usize,
}

/// Apply conflict policy and commit an import preview into `Storage` in a single atomic transaction.
pub fn commit_import_preview(
    storage: &Storage,
    preview: &fosterm_import::legacy::LegacyImportPreview,
    policy: DuplicatePolicy,
) -> Result<ImportCommitSummary, String> {
    let existing = storage
        .list_sessions()
        .map_err(|e| format!("读取现有会话失败: {e}"))?;
    let existing_names: HashSet<String> = existing.iter().map(|s| s.name.clone()).collect();
    let plan = resolve_import_duplicates(&preview.sessions, &existing_names, policy);
    storage
        .import_sessions(&plan.to_insert)
        .map_err(|e| format!("导入失败，已回滚本批会话 ({e})"))?;
    let reloaded = storage
        .list_sessions()
        .map_err(|e| format!("导入已写入，会话刷新失败 ({e})"))?;
    let blocked_jump_count = plan
        .to_insert
        .iter()
        .filter(|s| s.ssh_route(&reloaded).is_err())
        .count();
    Ok(ImportCommitSummary {
        parsed_count: if preview.parsed_count > 0 {
            preview.parsed_count
        } else {
            preview.sessions.len() + preview.unsupported_items.len()
        },
        writable_count: preview.sessions.len(),
        written_count: plan.to_insert.len(),
        skipped_duplicates: plan.skipped_duplicates.len(),
        renamed_duplicates: plan.renamed_duplicates.len(),
        unsupported_count: preview.unsupported_items.len(),
        skipped_items_count: preview.skipped_items.len(),
        blocked_jump_count,
    })
}

/// Parse a WindTerm file or directory and convert into a preview ready for UI confirmation.
pub fn preview_windterm_path(
    path: &Path,
) -> Result<fosterm_import::legacy::LegacyImportPreview, String> {
    if !path.exists() {
        return Err(format!("找不到 WindTerm 路径: {}", path.display()));
    }
    let parsed = parse_windterm_from_path(path);
    if parsed.sessions.is_empty() && parsed.unsupported_connect_items.is_empty() {
        let detail = if let Some(w) = parsed.warnings.first() {
            format!("未找到可导入的 WindTerm 会话：{w}")
        } else {
            "未找到可导入的 WindTerm 会话。".to_string()
        };
        return Err(detail);
    }
    Ok(parsed.to_import_preview(path.display().to_string()))
}

impl MainApp {
    pub(in crate::app) fn import_legacy_db(&mut self) {
        if let Some(file) = rfd::FileDialog::new()
            .add_filter("旧版 FOSTerm 资料库 (server.db)", &["db"])
            .pick_file()
        {
            match preview_legacy_server_db(&file) {
                Ok(preview) => {
                    if let Some(policy) = show_import_preview_dialog(self.hinst, self.hwnd, &preview)
                    {
                        match commit_import_preview(&self.storage, &preview, policy) {
                            Ok(summary) => {
                                self.sessions =
                                    self.storage.list_sessions().unwrap_or_else(|_| Vec::new());
                                self.refresh_session_tree();
                                self.toast_msg = format!(
                                    "旧版迁移完成：导入 {} 个，跳过同名 {} 个，重命名 {} 个，暂不支持 {} 个，跳板机需重新配置 {} 个",
                                    summary.written_count,
                                    summary.skipped_duplicates,
                                    summary.renamed_duplicates,
                                    summary.unsupported_count,
                                    summary.blocked_jump_count,
                                );
                            }
                            Err(e) => {
                                self.toast_msg = e;
                            }
                        }
                        self.update_status_bar();
                    }
                }
                Err(e) => {
                    let w_msg = to_wide(&e);
                    let w_ttl = to_wide("旧版资料库导入失败");
                    unsafe {
                        MessageBoxW(self.hwnd, w_msg.as_ptr(), w_ttl.as_ptr(), MB_OK | MB_ICONWARNING)
                    };
                }
            }
        }
    }

    pub(in crate::app) fn import_windterm(&mut self) {
        let detected = find_default_windterm_session_files();
        let default_path = detected.first().map(|p| p.as_path());
        let Some(selected_path) = show_windterm_source_dialog(self.hinst, self.hwnd, default_path)
        else {
            return;
        };

        match preview_windterm_path(&selected_path) {
            Ok(preview) => {
                let Some(policy) = show_import_preview_dialog_titled(
                    self.hinst,
                    self.hwnd,
                    "预览并导入 WindTerm 会话",
                    &preview,
                ) else {
                    self.toast_msg = "已取消 WindTerm 会话导入".to_string();
                    self.update_status_bar();
                    return;
                };

                match commit_import_preview(&self.storage, &preview, policy) {
                    Ok(summary) => {
                        self.sessions =
                            self.storage.list_sessions().unwrap_or_else(|_| Vec::new());
                        self.refresh_session_tree();
                        self.toast_msg = format!(
                            "WindTerm 导入完成：解析 {} / 可写 {} / 已写 {}，跳过同名 {}，重命名 {}，暂不支持 {}，跳过 {}，跳板需确认 {}",
                            summary.parsed_count,
                            summary.writable_count,
                            summary.written_count,
                            summary.skipped_duplicates,
                            summary.renamed_duplicates,
                            summary.unsupported_count,
                            summary.skipped_items_count,
                            summary.blocked_jump_count,
                        );
                    }
                    Err(e) => {
                        self.toast_msg = e;
                    }
                }
                self.update_status_bar();
            }
            Err(e) => {
                let w_msg = to_wide(&e);
                let w_ttl = to_wide("导入 WindTerm 会话失败");
                unsafe {
                    MessageBoxW(self.hwnd, w_msg.as_ptr(), w_ttl.as_ptr(), MB_OK | MB_ICONWARNING)
                };
            }
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use fosterm_core::{SerialFlowControl, SerialParity};

    #[test]
    fn m8_1d_windterm_file_and_dir_persist_reopen_jump_and_rollback() {
        let tmp_dir =
            std::env::temp_dir().join(format!("fosterm_m8_1d_{}", Uuid::new_v4().simple()));
        let wt_dir = tmp_dir.join("windterm_profile").join("terminal");
        std::fs::create_dir_all(&wt_dir).unwrap();

        let json_path = wt_dir.join("user.sessions");
        std::fs::write(
            &json_path,
            r#"[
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
                "session.label": "App-GBK",
                "session.group": "\\Production\\Apps\\",
                "session.protocol": "SSH2",
                "session.target": "deploy@10.0.1.20",
                "session.port": 2200,
                "session.jumpServer": "{11111111-1111-1111-1111-111111111111}",
                "session.note": "Legacy GBK service",
                "terminal.encoding": "GB18030",
                "terminal.term": "VT220"
              },
              {
                "session.label": "Files-SFTP",
                "session.group": ["Team", "Storage"],
                "session.protocol": "SFTP",
                "session.jumpServer": "{11111111-1111-1111-1111-111111111111}",
                "session.target": "sftp://fileadm@10.0.2.30:2223/data"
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
                "session.label": "OrphanJump",
                "session.protocol": "SSH",
                "session.target": "10.9.9.9",
                "session.jumpServer": "{missing-uuid}"
              }
            ]"#,
        )
        .unwrap();

        let db_path = tmp_dir.join("fosterm.db");

        // 1. Preview from directory path and commit atomically
        let preview = preview_windterm_path(&tmp_dir.join("windterm_profile")).unwrap();
        assert_eq!(preview.parsed_count, 5);
        assert_eq!(preview.sessions.len(), 4);
        assert_eq!(preview.unsupported_items.len(), 1);
        assert_eq!(preview.skipped_items.len(), 2);

        {
            let storage = Storage::open(&db_path).unwrap();
            let sum = commit_import_preview(&storage, &preview, DuplicatePolicy::Skip).unwrap();
            assert_eq!(sum.parsed_count, 5);
            assert_eq!(sum.writable_count, 4);
            assert_eq!(sum.written_count, 4);
            assert_eq!(sum.unsupported_count, 1);
            assert_eq!(sum.skipped_items_count, 2);
            assert_eq!(sum.blocked_jump_count, 0);
        }

        // 2. Close & reopen temp DB, verify every persisted field and jump chain!
        {
            let reopened = Storage::open(&db_path).unwrap();
            let list = reopened.list_sessions().unwrap();
            assert_eq!(list.len(), 4, "VNC/Shell/OrphanJump must not be written");

            let bastion = list.iter().find(|s| s.name == "Bastion-01").unwrap();
            assert_eq!(bastion.protocol, Protocol::Ssh);
            assert_eq!(bastion.host, "10.0.0.10");
            assert_eq!(bastion.port, 2222);
            assert_eq!(bastion.username, "ops");
            assert_eq!(bastion.group, "Production/Core");
            assert_eq!(bastion.description, "Primary jump host");

            let app = list.iter().find(|s| s.name == "App-GBK").unwrap();
            assert_eq!(app.encoding, "GB18030");
            assert_eq!(app.term_type, "vt220");
            let app_route = app.ssh_route(&list).unwrap();
            assert_eq!(app_route.len(), 2);
            assert_eq!(app_route[1].id, bastion.id);

            let sftp = list.iter().find(|s| s.name == "Files-SFTP").unwrap();
            assert_eq!(sftp.protocol, Protocol::Sftp);
            assert_eq!(sftp.port, 2223);
            assert_eq!(sftp.username, "fileadm");
            let sftp_route = sftp.ssh_route(&list).unwrap();
            assert_eq!(sftp_route.len(), 2);
            assert_eq!(sftp_route[1].id, bastion.id);

            let ser = list.iter().find(|s| s.name == "Cisco-Console").unwrap();
            assert_eq!(ser.protocol, Protocol::Serial);
            assert_eq!(ser.serial.port_name, "COM5");
            assert_eq!(ser.serial.baud_rate, 115200);
            assert_eq!(ser.serial.parity, SerialParity::Even);
            assert_eq!(ser.serial.stop_bits, 2);
            assert_eq!(ser.serial.flow_control, SerialFlowControl::Hardware);

            // 3. Re-import same file with Skip policy -> 100% idempotent
            let file_preview = preview_windterm_path(&json_path).unwrap();
            let sum_skip =
                commit_import_preview(&reopened, &file_preview, DuplicatePolicy::Skip).unwrap();
            assert_eq!(sum_skip.written_count, 0);
            assert_eq!(sum_skip.skipped_duplicates, 4);
            assert_eq!(reopened.list_sessions().unwrap().len(), 4);

            // 4. Re-import with Rename policy -> keeps renamed Bastion-01 (2) jump chain intact
            let sum_ren =
                commit_import_preview(&reopened, &file_preview, DuplicatePolicy::Rename).unwrap();
            assert_eq!(sum_ren.written_count, 4);
            assert_eq!(sum_ren.renamed_duplicates, 4);
            assert_eq!(sum_ren.blocked_jump_count, 0);
            let after_ren = reopened.list_sessions().unwrap();
            assert_eq!(after_ren.len(), 8);
            let sftp2 = after_ren.iter().find(|s| s.name == "Files-SFTP (2)").unwrap();
            let route2 = sftp2.ssh_route(&after_ren).unwrap();
            assert_eq!(route2[1].name, "Bastion-01 (2)");

            // 5. Verify atomic rollback when a batch fails mid-way
            let before_count = after_ren.len();
            let ok_new = SessionConfig::new_ssh("RollbackCheck-1", "10.0.0.99", 22, "ops");
            let dup_bad = SessionConfig::new_ssh("Bastion-01", "10.0.0.100", 22, "ops");
            assert!(reopened.import_sessions(&[ok_new, dup_bad]).is_err());
            assert_eq!(
                reopened.list_sessions().unwrap().len(),
                before_count,
                "failed batch must roll back completely"
            );
        }

        let _ = std::fs::remove_dir_all(&tmp_dir);
    }
}
