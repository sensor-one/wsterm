use crate::app::*;
use crate::dialogs::{
    show_import_preview_dialog_titled, show_securecrt_source_dialog, show_windterm_source_dialog,
    show_xshell_source_dialog,
};
use fosterm_import::{
    find_default_securecrt_sessions_dir, find_default_windterm_session_files,
    find_default_xshell_sessions_dirs, legacy::DuplicatePolicy, parse_securecrt_buttonbar_file,
    parse_securecrt_from_path, parse_windterm_from_path, parse_xshell_sessions_dir,
};
use std::path::Path;

/// Outcome summary of committing an import preview atomically into `Storage`.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct ImportCommitSummary {
    pub parsed_count: usize,
    pub writable_count: usize,
    pub written_count: usize,
    pub quick_commands_written: usize,
    pub skipped_duplicates: usize,
    pub renamed_duplicates: usize,
    pub unsupported_count: usize,
    pub skipped_items_count: usize,
    pub blocked_jump_count: usize,
}

/// Apply conflict policy and commit an import preview into `Storage` in atomic transactions.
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

    // Idempotently import quick commands from sibling legacy cfg (deduplicating by group+label+command).
    let mut quick_commands_written = 0usize;
    if !preview.quick_commands.is_empty() {
        let existing_qcs = storage.list_quick_commands().unwrap_or_default();
        let seen: HashSet<(String, String, String)> = existing_qcs
            .iter()
            .map(|q| (q.group.clone(), q.label.clone(), q.command.clone()))
            .collect();
        let new_qcs: Vec<QuickCommand> = preview
            .quick_commands
            .iter()
            .filter(|q| !seen.contains(&(q.group.clone(), q.label.clone(), q.command.clone())))
            .cloned()
            .collect();
        if !new_qcs.is_empty() {
            storage
                .import_quick_commands(&new_qcs)
                .map_err(|e| format!("导入快捷命令失败，已回滚 ({e})"))?;
            quick_commands_written = new_qcs.len();
        }
    }

    // Apply migrated legacy preferences if detected.
    if let Some(prefs) = &preview.preferences {
        if !prefs.is_empty() {
            let mut settings = storage.load_settings().unwrap_or_default();
            if let Some(w) = prefs.quick_cmd_button_width {
                settings.quick_cmd_button_width = w;
            }
            if let Some(vis) = prefs.show_quick_cmd_bar {
                settings.show_quick_cmd_bar = vis;
            }
            if let Some(ref term) = prefs.default_term_type {
                settings.default_term_type = term.clone();
            }
            if let Some(ref font) = prefs.font_family {
                settings.font_family = font.clone();
            }
            if let Some(sz) = prefs.font_size {
                settings.font_size = sz;
            }
            if let Some(lines) = prefs.scrollback_lines {
                settings.scrollback_lines = lines;
            }
            if let Some(lang) = prefs.language {
                settings.language = lang;
            }
            let _ = storage.save_settings(&settings);
        }
    }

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
        quick_commands_written,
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

/// Parse a SecureCRT directory or XML file and convert into a preview ready for UI confirmation.
pub fn preview_securecrt_path(
    path: &Path,
) -> Result<fosterm_import::legacy::LegacyImportPreview, String> {
    if !path.exists() {
        return Err(format!("找不到 SecureCRT 路径: {}", path.display()));
    }
    let parsed = parse_securecrt_from_path(path);
    if parsed.sessions.is_empty() {
        let detail = if let Some(w) = parsed.warnings.first() {
            format!("未找到可导入的 SecureCRT 会话：{w}")
        } else {
            "未找到可导入的 SecureCRT 会话。".to_string()
        };
        return Err(detail);
    }
    Ok(parsed.to_import_preview(path.display().to_string()))
}

/// Parse an XShell Sessions directory and convert into a preview ready for UI confirmation.
pub fn preview_xshell_path(
    path: &Path,
) -> Result<fosterm_import::legacy::LegacyImportPreview, String> {
    if !path.is_dir() {
        return Err(format!("请选择有效的 XShell Sessions 目录: {}", path.display()));
    }
    let parsed = parse_xshell_sessions_dir(path);
    if parsed.sessions.is_empty() {
        let detail = if let Some(w) = parsed.warnings.first() {
            format!("未找到可导入的 XShell 会话：{w}")
        } else {
            "未找到可导入的 XShell 会话（*.xsh）。".to_string()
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
                                self.quick_commands =
                                    self.storage.list_quick_commands().unwrap_or_default();
                                if let Ok(s) = self.storage.load_settings() {
                                    self.settings = s;
                                }
                                self.refresh_session_tree();
                                self.refresh_quick_cmd_groups();
                                self.relayout();
                                self.toast_msg = format!(
                                    "旧版迁移完成：导入会话 {} 个，快捷命令 {} 个，跳过同名 {} 个，重命名 {} 个，暂不支持 {} 个，跳板需确认 {} 个",
                                    summary.written_count,
                                    summary.quick_commands_written,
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

    pub(in crate::app) fn import_securecrt_sessions(&mut self) {
        let detected = find_default_securecrt_sessions_dir();
        let Some(selected_path) =
            show_securecrt_source_dialog(self.hinst, self.hwnd, detected.as_deref())
        else {
            return;
        };

        match preview_securecrt_path(&selected_path) {
            Ok(preview) => {
                let Some(policy) = show_import_preview_dialog_titled(
                    self.hinst,
                    self.hwnd,
                    "预览并导入 SecureCRT 会话",
                    &preview,
                ) else {
                    self.toast_msg = "已取消 SecureCRT 会话导入".to_string();
                    self.update_status_bar();
                    return;
                };

                match commit_import_preview(&self.storage, &preview, policy) {
                    Ok(summary) => {
                        self.sessions =
                            self.storage.list_sessions().unwrap_or_else(|_| Vec::new());
                        self.refresh_session_tree();
                        self.toast_msg = format!(
                            "SecureCRT 导入完成：解析 {} / 已写 {}，跳过同名 {}，重命名 {}，跳过条目 {}",
                            summary.parsed_count,
                            summary.written_count,
                            summary.skipped_duplicates,
                            summary.renamed_duplicates,
                            summary.skipped_items_count,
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
                let w_ttl = to_wide("导入 SecureCRT 会话失败");
                unsafe {
                    MessageBoxW(self.hwnd, w_msg.as_ptr(), w_ttl.as_ptr(), MB_OK | MB_ICONWARNING)
                };
            }
        }
    }

    pub(in crate::app) fn import_securecrt_buttons(&mut self) {
        let Some(file) = rfd::FileDialog::new()
            .add_filter("SecureCRT ButtonBar (ButtonBarV4.ini)", &["ini"])
            .pick_file()
        else {
            return;
        };

        match parse_securecrt_buttonbar_file(&file) {
            Ok(res) => {
                if res.buttons.is_empty() {
                    self.toast_msg = format!(
                        "未在按钮栏文件中找到可导入的 SEND 命令（跳过非发送动作 {} 项）",
                        res.skipped_non_send
                    );
                    self.update_status_bar();
                    return;
                }
                if let Err(e) = self.storage.import_quick_commands(&res.buttons) {
                    self.toast_msg = format!("导入 SecureCRT 快捷按钮失败，已回滚 ({e})");
                    self.update_status_bar();
                    return;
                }
                self.quick_commands = self.storage.list_quick_commands().unwrap_or_default();
                self.refresh_quick_cmd_groups();
                self.relayout();
                self.toast_msg = format!(
                    "已导入 {} 个 SecureCRT 快捷按钮（{} 个分组，跳过非发送动作 {} 项）",
                    res.buttons.len(),
                    res.groups.len(),
                    res.skipped_non_send,
                );
                self.update_status_bar();
            }
            Err(e) => {
                self.toast_msg = format!("读取 SecureCRT 快捷按钮文件失败: {e}");
                self.update_status_bar();
            }
        }
    }

    pub(in crate::app) fn import_xshell_sessions(&mut self) {
        let detected = find_default_xshell_sessions_dirs();
        let default_dir = detected.first().map(|p| p.as_path());
        let Some(selected_dir) = show_xshell_source_dialog(self.hinst, self.hwnd, default_dir)
        else {
            return;
        };

        match preview_xshell_path(&selected_dir) {
            Ok(preview) => {
                let Some(policy) = show_import_preview_dialog_titled(
                    self.hinst,
                    self.hwnd,
                    "预览并导入 XShell 会话",
                    &preview,
                ) else {
                    self.toast_msg = "已取消 XShell 会话导入".to_string();
                    self.update_status_bar();
                    return;
                };

                match commit_import_preview(&self.storage, &preview, policy) {
                    Ok(summary) => {
                        self.sessions =
                            self.storage.list_sessions().unwrap_or_else(|_| Vec::new());
                        self.refresh_session_tree();
                        self.toast_msg = format!(
                            "XShell 导入完成：解析 {} / 已写 {}，跳过同名 {}，重命名 {}，跳过条目 {}",
                            summary.parsed_count,
                            summary.written_count,
                            summary.skipped_duplicates,
                            summary.renamed_duplicates,
                            summary.skipped_items_count,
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
                let w_ttl = to_wide("导入 XShell 会话失败");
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

    #[test]
    fn m8_2_securecrt_dir_xml_buttonbar_and_xshell_persist_reopen() {
        let tmp_dir =
            std::env::temp_dir().join(format!("fosterm_m8_2_{}", Uuid::new_v4().simple()));
        let crt_dir = tmp_dir.join("crt_sessions");
        let xsh_dir = tmp_dir.join("xshell_sessions");
        std::fs::create_dir_all(crt_dir.join("Net/Core")).unwrap();
        std::fs::create_dir_all(xsh_dir.join("Cloud")).unwrap();

        std::fs::write(
            crt_dir.join("Net/Core/SW1.ini"),
            "S:\"Protocol Name\"=SSH2\r\nS:\"Hostname\"=10.1.0.1\r\nS:\"Username\"=netops\r\nD:\"[SSH2] Port\"=000008ae\r\nS:\"Emulation\"=VT100\r\n",
        )
        .unwrap();
        let xml_path = tmp_dir.join("crt_export.xml");
        std::fs::write(
            &xml_path,
            r#"<VanDyke><key name="Sessions"><key name="DC2"><key name="Console-COM6"><string name="Protocol Name">Serial</string><string name="Com Port">COM6</string><dword name="Baud Rate">115200</dword><dword name="Parity">2</dword><dword name="Stop Bits">2</dword><dword name="RTS/CTS Flow Control">1</dword></key></key></key></VanDyke>"#,
        )
        .unwrap();
        let btn_path = tmp_dir.join("ButtonBarV4.ini");
        std::fs::write(
            &btn_path,
            "Z:\"NetOps\"=00000001\r\n SEND,conf t\\\\r\\\\psh run\\\\r,Conf,004ec9b0,,,0,0,\r\n",
        )
        .unwrap();
        std::fs::write(
            xsh_dir.join("Cloud/Files.xsh"),
            "[CONNECTION]\r\nProtocol=SFTP\r\nHost=10.2.0.5\r\nPort=2222\r\nUserName=uploader\r\n",
        )
        .unwrap();

        let db_path = tmp_dir.join("fosterm.db");
        {
            let storage = Storage::open(&db_path).unwrap();
            let p_crt_dir = preview_securecrt_path(&crt_dir).unwrap();
            let s1 = commit_import_preview(&storage, &p_crt_dir, DuplicatePolicy::Skip).unwrap();
            assert_eq!(s1.written_count, 1);

            let p_crt_xml = preview_securecrt_path(&xml_path).unwrap();
            let s2 = commit_import_preview(&storage, &p_crt_xml, DuplicatePolicy::Skip).unwrap();
            assert_eq!(s2.written_count, 1);

            let p_xsh = preview_xshell_path(&xsh_dir).unwrap();
            let s3 = commit_import_preview(&storage, &p_xsh, DuplicatePolicy::Skip).unwrap();
            assert_eq!(s3.written_count, 1);

            let btns = parse_securecrt_buttonbar_file(&btn_path).unwrap();
            assert_eq!(btns.buttons.len(), 1);
            storage.import_quick_commands(&btns.buttons).unwrap();
        }

        // Reopen DB and verify every imported session and quick command persisted intact
        {
            let reopened = Storage::open(&db_path).unwrap();
            let sessions = reopened.list_sessions().unwrap();
            assert_eq!(sessions.len(), 3);

            let sw = sessions.iter().find(|s| s.name == "SW1").unwrap();
            assert_eq!(sw.protocol, Protocol::Ssh);
            assert_eq!(sw.port, 2222);
            assert_eq!(sw.group, "Net/Core");
            assert_eq!(sw.term_type, "vt100");

            let ser = sessions.iter().find(|s| s.name == "Console-COM6").unwrap();
            assert_eq!(ser.protocol, Protocol::Serial);
            assert_eq!(ser.group, "DC2");
            assert_eq!(ser.serial.parity, SerialParity::Even);
            assert_eq!(ser.serial.stop_bits, 2);
            assert_eq!(ser.serial.flow_control, SerialFlowControl::Hardware);

            let xsh = sessions.iter().find(|s| s.name == "Files").unwrap();
            assert_eq!(xsh.protocol, Protocol::Sftp);
            assert_eq!(xsh.group, "Cloud");
            assert_eq!(xsh.port, 2222);

            let qcs = reopened.list_quick_commands().unwrap();
            assert_eq!(qcs.len(), 1);
            assert_eq!(qcs[0].group, "NetOps");
            assert_eq!(qcs[0].color, "#4ec9b0");
            assert_eq!(qcs[0].command, "conf t\n@delay 1\nsh run");
            assert!(qcs[0].auto_enter);
            assert!(qcs[0].securecrt_mode);
        }

        let _ = std::fs::remove_dir_all(&tmp_dir);
    }

    #[test]
    fn m8_3_legacy_server_db_and_cfg_full_commit_idempotent_reopen() {
        let tmp_dir =
            std::env::temp_dir().join(format!("fosterm_m8_3_e2e_{}", Uuid::new_v4().simple()));
        std::fs::create_dir_all(&tmp_dir).unwrap();
        let target_db = tmp_dir.join("fosterm.db");

        let mut gw = SessionConfig::new_ssh("gw", "10.0.0.1", 22, "ops");
        gw.group = "Core".to_string();
        gw.term_type = "vt100".to_string();
        let mut sftp_srv = SessionConfig::new_sftp("sftp-srv", "10.0.0.2", 2222, "ftp");
        sftp_srv.group = "Core".to_string();
        sftp_srv.encoding = "GB18030".to_string();
        sftp_srv.jump_session_id = Some(gw.id.clone());

        let mut qc = QuickCommand::new("Net", "Ping", "ping 1.1.1.1");
        qc.color = "#ff0000".to_string();
        qc.parse_escapes = true;

        let mut preview = fosterm_import::legacy::LegacyImportPreview {
            sessions: vec![gw, sftp_srv],
            parsed_count: 2,
            quick_commands: vec![qc],
            source_label: "server.db".to_string(),
            ..Default::default()
        };
        preview.preferences = Some(fosterm_import::qt_settings::LegacyPreferences {
            quick_cmd_button_width: Some(120),
            show_quick_cmd_bar: Some(true),
            default_term_type: Some("vt220".to_string()),
            ..Default::default()
        });

        {
            let storage = Storage::open(&target_db).unwrap();
            let s1 = commit_import_preview(&storage, &preview, DuplicatePolicy::Skip).unwrap();
            assert_eq!(s1.written_count, 2);
            assert_eq!(s1.quick_commands_written, 1);

            // Second import with Skip must be 100% idempotent for both sessions and quick commands!
            let s2 = commit_import_preview(&storage, &preview, DuplicatePolicy::Skip).unwrap();
            assert_eq!(s2.written_count, 0);
            assert_eq!(s2.quick_commands_written, 0);
            assert_eq!(s2.skipped_duplicates, 2);
        }

        {
            let reopened = Storage::open(&target_db).unwrap();
            let sessions = reopened.list_sessions().unwrap();
            assert_eq!(sessions.len(), 2);
            let sftp = sessions.iter().find(|s| s.name == "sftp-srv").unwrap();
            assert_eq!(sftp.protocol, Protocol::Sftp);
            assert_eq!(sftp.encoding, "GB18030");
            assert_eq!(sftp.ssh_route(&sessions).unwrap().len(), 2);

            let qcs = reopened.list_quick_commands().unwrap();
            assert_eq!(qcs.len(), 1);
            assert_eq!(qcs[0].color, "#ff0000");

            let settings = reopened.load_settings().unwrap();
            assert_eq!(settings.quick_cmd_button_width, 120);
            assert_eq!(settings.default_term_type, "vt220");
        }

        let _ = std::fs::remove_dir_all(&tmp_dir);
    }
}
