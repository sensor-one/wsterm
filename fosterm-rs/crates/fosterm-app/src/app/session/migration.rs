use crate::app::*;

impl MainApp {
    pub(in crate::app) fn import_legacy_db(&mut self) {
        if let Some(file) = rfd::FileDialog::new()
            .add_filter("旧版 FOSTerm 资料库 (server.db)", &["db"])
            .pick_file()
        {
            match preview_legacy_server_db(&file) {
                Ok(preview) => {
                    if let Some(policy) = show_import_preview_dialog(self.hinst, self.hwnd, &preview) {
                        let existing_names: HashSet<String> =
                            self.sessions.iter().map(|s| s.name.clone()).collect();
                        let plan = resolve_import_duplicates(&preview.sessions, &existing_names, policy);
                        if let Err(e) = self.storage.import_sessions(&plan.to_insert) {
                            self.toast_msg = format!("旧版迁移失败，已回滚本批会话 ({e})");
                            self.update_status_bar();
                            return;
                        }
                        self.sessions = match self.storage.list_sessions() {
                            Ok(s) => s,
                            Err(e) => {
                                self.toast_msg = format!("迁移已写入，会话刷新失败 ({e})");
                                self.update_status_bar();
                                return;
                            }
                        };
                        let blocked = plan.to_insert.iter()
                            .filter(|s| s.ssh_route(&self.sessions).is_err()).count();
                        self.refresh_session_tree();
                        self.toast_msg = format!(
                            "旧版迁移完成：导入 {} 个，跳过同名 {} 个，重命名 {} 个，暂不支持 {} 个，跳板机需重新配置 {blocked} 个",
                            plan.to_insert.len(),
                            plan.skipped_duplicates.len(),
                            plan.renamed_duplicates.len(),
                            preview.unsupported_items.len(),
                        );
                        self.update_status_bar();
                    }
                }
                Err(e) => {
                    let w_msg = to_wide(&e);
                    let w_ttl = to_wide("旧版资料库导入失败");
                    unsafe { MessageBoxW(self.hwnd, w_msg.as_ptr(), w_ttl.as_ptr(), MB_OK | MB_ICONWARNING) };
                }
            }
        }
    }
}
