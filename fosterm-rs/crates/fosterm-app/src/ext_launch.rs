//! Native Windows RDP (`.rdp` + `mstsc.exe`), VNC (`.vnc` + installed VNC viewer),
//! and Web (Edge `--app=` isolated window / system browser) launchers (M15).
//!
//! Keeps FOSTerm's single-binary footprint lightweight (~9 MB, zero ActiveX/WebView2/Qt DLL bloat
//! and GPU-less VM friendly) while preserving unified launch parameters, M8-imported session
//! compatibility, clipboard redirection, and strict shell-injection guards.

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

/// Validate a VNC host/port pair and return normalized `(host, port, target_spec)`.
/// Uses `host::port` (standard TigerVNC/RealVNC/TightVNC explicit TCP port syntax).
pub fn build_vnc_connection_spec(session: &SessionConfig) -> Result<(String, u16, String), String> {
    let host = session.host.trim();
    if host.is_empty()
        || host.chars().any(|c| c.is_whitespace() || "\"'`$&|;<>".contains(c))
    {
        return Err(format!("无效的 VNC 主机地址: '{host}'"));
    }
    let port = if session.port == 0 { 5900 } else { session.port };
    let target = if host.contains(':') && !host.starts_with('[') {
        format!("[{host}]::{port}")
    } else {
        format!("{host}::{port}")
    };
    Ok((host.to_string(), port, target))
}

/// Render a deterministic `.vnc` connection file (no plaintext password ever written).
#[cfg(test)]
pub fn build_vnc_file_content(session: &SessionConfig) -> Result<String, String> {
    let (host, port, _) = build_vnc_connection_spec(session)?;
    Ok(format!(
        "[connection]\r\nhost={host}\r\nport={port}\r\n[options]\r\nviewonly=0\r\nfullscreen=0\r\n"
    ))
}

/// Discover an installed Windows VNC viewer binary (TigerVNC / RealVNC / TightVNC / UltraVNC).
pub fn discover_vnc_viewer_path() -> Option<PathBuf> {
    let candidates = [
        r"C:\Program Files\TigerVNC\vncviewer.exe",
        r"C:\Program Files (x86)\TigerVNC\vncviewer.exe",
        r"C:\Program Files\RealVNC\VNC Viewer\vncviewer.exe",
        r"C:\Program Files (x86)\RealVNC\VNC Viewer\vncviewer.exe",
        r"C:\Program Files\TightVNC\tvnviewer.exe",
        r"C:\Program Files (x86)\TightVNC\tvnviewer.exe",
        r"C:\Program Files\uvnc bvba\UltraVNC\vncviewer.exe",
    ];
    for c in candidates {
        let p = PathBuf::from(c);
        if p.is_file() {
            return Some(p);
        }
    }
    if let Some(path_var) = std::env::var_os("PATH") {
        for dir in std::env::split_paths(&path_var) {
            for exe in ["vncviewer.exe", "tvnviewer.exe"] {
                let cand = dir.join(exe);
                if cand.is_file() {
                    return Some(cand);
                }
            }
        }
    }
    None
}

/// Launch a VNC session via installed native Windows VNC viewer (fallback guidance if not installed).
pub fn launch_vnc_session(session: &SessionConfig) -> Result<String, String> {
    let (host, port, target) = build_vnc_connection_spec(session)?;
    if let Some(viewer) = discover_vnc_viewer_path() {
        Command::new(&viewer)
            .arg(&target)
            .spawn()
            .map_err(|e| format!("启动外部 VNC 客户端 ({}) 失败: {e}", viewer.display()))?;
        return Ok(format!(
            "已通过外部 VNC 客户端启动 {host}:{port}（非内嵌标签）"
        ));
    }
    Err(format!(
        "未检测到本机 VNC 客户端（支持 TigerVNC / RealVNC / TightVNC / UltraVNC），无法打开 {host}:{port}；安装后即可直接启动"
    ))
}

/// Validate a Web session URL (strictly requires `http://` or `https://` and blocks shell metacharacters).
pub fn validate_web_url(raw: &str) -> Result<String, String> {
    let trimmed = raw.trim();
    let lower = trimmed.to_ascii_lowercase();
    if !(lower.starts_with("https://") || lower.starts_with("http://")) {
        return Err("Web 会话地址必须以 https:// 或 http:// 开头".to_string());
    }
    if trimmed.len() <= 8
        || trimmed
            .chars()
            .any(|c| c.is_whitespace() || "\"'`$|;<>".contains(c))
    {
        return Err(format!("无效的 Web 地址: '{trimmed}'"));
    }
    Ok(trimmed.to_string())
}

/// Build Microsoft Edge standalone app-window CLI arguments.
pub fn build_edge_app_args(url: &str, ignore_cert_errors: bool) -> Vec<String> {
    let mut args = vec![format!("--app={url}")];
    if ignore_cert_errors {
        args.push("--ignore-certificate-errors".to_string());
    }
    args
}

/// Open a Web session in a clean Microsoft Edge standalone app window (or fallback to default browser).
pub fn launch_web_session(raw_url: &str) -> Result<String, String> {
    launch_web_session_with_options(raw_url, true)
}

pub fn launch_web_session_with_options(
    raw_url: &str,
    ignore_cert_errors: bool,
) -> Result<String, String> {
    let url = validate_web_url(raw_url)?;
    let edge_candidates = [
        r"C:\Program Files (x86)\Microsoft\Edge\Application\msedge.exe",
        r"C:\Program Files\Microsoft\Edge\Application\msedge.exe",
    ];
    let args = build_edge_app_args(&url, ignore_cert_errors);
    for edge in edge_candidates {
        if std::path::Path::new(edge).is_file() {
            if Command::new(edge).args(&args).spawn().is_ok() {
                return Ok(format!("已在独立 Edge 窗口打开 {url}（外部进程模式）"));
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
        assert!(rdp_txt.contains("redirectclipboard:i:1"));
        assert!(rdp_txt.contains("username:s:Administrator"));
        assert!(!rdp_txt.contains("password"));
    }

    #[test]
    fn web_url_validation_accepts_http_https_and_rejects_shell_injection() {
        assert!(validate_web_url("https://10.0.0.1:8443/ui?a=1&b=2").is_ok());
        assert!(validate_web_url("http://router.local").is_ok());
        assert!(validate_web_url("javascript:alert(1)").is_err());
        assert!(validate_web_url("https://bad url").is_err());
        assert!(validate_web_url("https://10.0.0.1/ui;calc.exe").is_err());
        assert!(validate_web_url("https://10.0.0.1/ui\" --evil").is_err());
    }

    #[test]
    fn m15_rdp_vnc_web_launch_profiles_and_m8_imported_sessions() {
        // 1. M8-imported RDP with custom port and username
        let rdp = SessionConfig::new_rdp("Win-DC", "10.20.30.40", 13389, "CORP\\admin");
        let rdp_txt = build_rdp_file_content(&rdp);
        assert!(rdp_txt.contains("full address:s:10.20.30.40:13389"));
        assert!(rdp_txt.contains("username:s:CORP\\admin"));

        // 2. M8-imported VNC session spec + IPv6 + injection guard + no plaintext secrets
        let mut vnc = SessionConfig::new_vnc("KVM-01", "10.20.30.41", 5905);
        vnc.encrypted_password = Some("SECRET_SHOULD_NOT_APPEAR".into());
        let (h, p, spec) = build_vnc_connection_spec(&vnc).unwrap();
        assert_eq!((h.as_str(), p, spec.as_str()), ("10.20.30.41", 5905, "10.20.30.41::5905"));
        let vnc_file = build_vnc_file_content(&vnc).unwrap();
        assert!(vnc_file.contains("host=10.20.30.41"));
        assert!(vnc_file.contains("port=5905"));
        assert!(!vnc_file.contains("SECRET"));

        let vnc_v6 = SessionConfig::new_vnc("V6", "2001:db8::9", 5901);
        assert_eq!(build_vnc_connection_spec(&vnc_v6).unwrap().2, "[2001:db8::9]::5901");

        let bad_vnc = SessionConfig::new_vnc("Bad", "10.0.0.1 & calc", 5900);
        assert!(build_vnc_connection_spec(&bad_vnc).is_err());

        // 3. Edge isolated app window args with intranet self-signed cert handling
        let args = build_edge_app_args("https://10.0.0.1:8443/bmc", true);
        assert_eq!(args[0], "--app=https://10.0.0.1:8443/bmc");
        assert!(args.iter().any(|a| a == "--ignore-certificate-errors"));
        let strict_args = build_edge_app_args("https://10.0.0.1:8443/bmc", false);
        assert_eq!(strict_args.len(), 1);
    }
}
