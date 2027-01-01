//! Lightweight bilingual (Simplified Chinese / English) UI resource helper (Task 6.1).
//!
//! Zero external gettext/ICU runtime dependency: allows instant live language switching
//! across menus, toolbars, panel headers, and status bar without restarting FOSTerm.

use fosterm_core::AppLanguage;

#[inline]
pub fn tr(lang: AppLanguage, zh: &'static str, en: &'static str) -> &'static str {
    match lang {
        AppLanguage::ZhCn => zh,
        AppLanguage::EnUs => en,
    }
}

pub struct UiChromeLabels {
    pub menu_file: &'static str,
    pub menu_edit: &'static str,
    pub menu_view: &'static str,
    pub menu_tools: &'static str,
    pub menu_help: &'static str,
    pub quick_connect_lbl: &'static str,
    pub password_lbl: &'static str,
    pub connect_btn: &'static str,
    pub new_local_btn: &'static str,
    pub sessions_header: &'static str,
    pub sftp_header: &'static str,
    pub btn_new: &'static str,
    pub btn_refresh: &'static str,
    pub btn_locate: &'static str,
    pub btn_connect_sftp: &'static str,
    pub btn_upload: &'static str,
    pub btn_upload_dir: &'static str,
    pub btn_download: &'static str,
    pub btn_mkdir: &'static str,
    pub btn_queue: &'static str,
    pub btn_go: &'static str,
    pub btn_manage: &'static str,
    pub btn_send: &'static str,
    pub btn_stop: &'static str,
}

impl UiChromeLabels {
    pub fn for_lang(lang: AppLanguage) -> Self {
        Self {
            menu_file: tr(lang, "文件(&F)", "&File"),
            menu_edit: tr(lang, "编辑(&E)", "&Edit"),
            menu_view: tr(lang, "视图(&V)", "&View"),
            menu_tools: tr(lang, "工具(&T)", "&Tools"),
            menu_help: tr(lang, "帮助(&H)", "&Help"),
            quick_connect_lbl: tr(lang, "快速连接:", "Quick:"),
            password_lbl: tr(lang, "密码:", "Pwd:"),
            connect_btn: tr(lang, "连接", "Connect"),
            new_local_btn: tr(lang, "+ 本地终端", "+ Local"),
            sessions_header: tr(
                lang,
                "会话管理  (拖动标题互换左右)",
                "Sessions  (Drag header to swap)",
            ),
            sftp_header: tr(
                lang,
                "SFTP 文件管理  (拖动标题互换左右)",
                "SFTP Files  (Drag header to swap)",
            ),
            btn_new: tr(lang, "+新建", "+New"),
            btn_refresh: tr(lang, "刷新", "Refr"),
            btn_locate: tr(lang, "定位", "CWD"),
            btn_connect_sftp: tr(lang, "连SFTP", "SFTP"),
            btn_upload: tr(lang, "上传", "Up"),
            btn_upload_dir: tr(lang, "传目录", "UpDir"),
            btn_download: tr(lang, "下载", "Down"),
            btn_mkdir: tr(lang, "+目录", "+Dir"),
            btn_queue: tr(lang, "队列", "Queue"),
            btn_go: tr(lang, "前往", "Go"),
            btn_manage: tr(lang, "管理", "Edit"),
            btn_send: tr(lang, "发送命令", "Send"),
            btn_stop: tr(lang, "停止", "Stop"),
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn bilingual_chrome_labels_are_complete_and_distinct() {
        let zh = UiChromeLabels::for_lang(AppLanguage::ZhCn);
        let en = UiChromeLabels::for_lang(AppLanguage::EnUs);
        assert!(!zh.menu_file.is_empty() && !en.menu_file.is_empty());
        assert_ne!(zh.menu_file, en.menu_file);
        assert_ne!(zh.sessions_header, en.sessions_header);
        assert_ne!(zh.sftp_header, en.sftp_header);
        assert_ne!(zh.btn_send, en.btn_send);
    }
}
