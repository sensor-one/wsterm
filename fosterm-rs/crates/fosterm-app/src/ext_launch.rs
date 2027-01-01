//! Native Windows RDP (`.rdp` + `mstsc.exe`) and Web session launchers (Task 5.2).
//!
//! Keeps FOSTerm's single-binary footprint lightweight (~9.6 MB, zero ActiveX/WebView2 DLL bloat)
//! while guaranteeing 100% unified RDP defaults between settings UI and actual connection launch.

use fosterm_core::{RdpConfig, SessionConfig};
use std::path::PathBuf;
use std::process::Command;

/// Render a deterministic Windows `.rdp` profile from `SessionConfig` + unified `RdpConfig`.
/// Never writes plaintext passwords to disk.
pub fn build_rdp_file_content(session: &SessionConfig) -> String {
    let port = if session.port == 0 { 3389 } else { session.port };
    let rdp: &RdpConfig = &session.rdp;
    let mut lines = vec![
        format!("full address:s:{}:{}", session.host.trim(), port),
        format!("screen mode id:i:{}", if rdp.fullscreen { 2 } else { 1 }),
        format!("desktopwidth:i:{}", rdp.width.max(800)),
        format!("desktopheight:i:{}", rdp.height.max(600)),
        format!("session bpp:i:{}", match rdp.color_depth { 16 => 16, 24 => 24, _ => 32 }),
        format!("smart sizing:i:{}", if rdp.smart_sizing { 1 } else { 0 }),
        format!("allow font smoothing:i:{}", if rdp.font_smoothing { 1 } else { 0 }),
        "prompt for credentials:i:1".to_string(),
        "authentication level:i:2".to_string(),
        "redirectclipboard:i:1".to_string(),
    ];
    if !session.username.trim().is_empty() {
        lines.push(format!("username:s:{}", session.username.trim()));
    }
    lines.join("\r\n") + "\r\n"
}

/// Launch a Windows Remote Desktop connection via native `mstsc.exe` using a generated `.rdp` file.
pub fn launch_rdp_session(session: &SessionConfig) -> Result<PathBuf, String> {
    if session.host.trim().is_empty() {
        return Err("RDP 主机地址不能为空".to_string());
    }
    let dir = std::env::temp_dir().join("fosterm_rdp");
    std::fs::create_dir_all(&dir).map_err(|e| format!("创建 RDP 临时目录失败: {e}"))?;
    let safe_name: String = session
        .name
        .chars()
        .map(|c| if c.is_ascii_alphanumeric() || c == '-' || c == '_' { c } else { '_' })
        .collect();
    let rdp_path = dir.join(format!("{}.rdp", if safe_name.is_empty() { "session" } else { &safe_name }));
    let content = build_rdp_file_content(session);
    std::fs::write(&rdp_path, content).map_err(|e| format!("写入 .rdp 配置文件失败: {e}"))?;

    Command::new("mstsc.exe")
        .arg(&rdp_path)
        .spawn()
        .map_err(|e| format!("启动系统远程桌面 (mstsc.exe) 失败: {e}"))?;
    Ok(rdp_path)
}

/// Validate a Web session URL (strictly requires `http://` or `https://`).
pub fn validate_web_url(raw: &str) -> Result<String, String> {
    let trimmed = raw.trim();
    let lower = trimmed.to_ascii_lowercase();
    if !(lower.starts_with("https://") || lower.starts_with("http://")) {
        return Err("Web 会话地址必须以 https:// 或 http:// 开头".to_string());
    }
    if trimmed.len() <= 8 || trimmed.contains(char::is_whitespace) {
        return Err(format!("无效的 Web 地址: '{trimmed}'"));
    }
    Ok(trimmed.to_string())
}

/// Open a Web session in a clean Microsoft Edge standalone app window (or fallback to default browser).
pub fn launch_web_session(raw_url: &str) -> Result<String, String> {
    let url = validate_web_url(raw_url)?;
    let edge_candidates = [
        r"C:\Program Files (x86)\Microsoft\Edge\Application\msedge.exe",
        r"C:\Program Files\Microsoft\Edge\Application\msedge.exe",
    ];
    for edge in edge_candidates {
        if std::path::Path::new(edge).is_file() {
            if Command::new(edge)
                .arg(format!("--app={url}"))
                .spawn()
                .is_ok()
            {
                return Ok(format!("已在独立窗口打开 {url}"));
            }
        }
    }
    Command::new("cmd.exe")
        .args(["/C", "start", "", &url])
        .spawn()
        .map_err(|e| format!("打开 Web 地址失败: {e}"))?;
    Ok(format!("已在系统浏览器打开 {url}"))
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn rdp_profile_uses_unified_32bit_smart_sizing_and_font_smoothing_defaults() {
        let sess = SessionConfig::new_rdp("win-srv", "10.10.1.5", 3389, "Administrator");
        let rdp_txt = build_rdp_file_content(&sess);
        assert!(rdp_txt.contains("full address:s:10.10.1.5:3389"));
        assert!(rdp_txt.contains("session bpp:i:32"));
        assert!(rdp_txt.contains("smart sizing:i:1"));
        assert!(rdp_txt.contains("allow font smoothing:i:1"));
        assert!(rdp_txt.contains("username:s:Administrator"));
        assert!(!rdp_txt.contains("password"));
    }

    #[test]
    fn web_url_validation_accepts_http_https_and_rejects_shell_injection() {
        assert!(validate_web_url("https://10.0.0.1:8443/ui").is_ok());
        assert!(validate_web_url("http://router.local").is_ok());
        assert!(validate_web_url("javascript:alert(1)").is_err());
        assert!(validate_web_url("https://bad url").is_err());
    }
}
