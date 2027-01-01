//! Importers for legacy FOSTerm databases, SecureCRT (sessions & button bars), and WindTerm sessions.

mod qt_settings;
pub mod legacy;

use fosterm_core::{
    normalize_term_type, Protocol, QuickCommand, SerialFlowControl, SerialParity, SessionConfig,
};
use std::path::Path;
use thiserror::Error;

#[derive(Debug, Error)]
pub enum ImportError {
    #[error("io error: {0}")]
    Io(#[from] std::io::Error),
    #[error("json parse error: {0}")]
    Json(#[from] serde_json::Error),
}

/// Parse a SecureCRT ButtonBar `.ini` (e.g. `ButtonBarV4.ini` or any custom-named `.ini`)
/// into FOSTerm `QuickCommand` entries with `securecrt_mode = true`.
pub fn parse_securecrt_buttonbar_ini(content: &str) -> Vec<QuickCommand> {
    let mut commands = Vec::new();
    let mut current_group = "Default".to_string();
    let mut sort_order = 0i32;

    for raw_line in content.lines() {
        let line = raw_line.trim().trim_start_matches('\u{feff}');
        if line.is_empty() || line.starts_with('#') || line.starts_with(';') {
            continue;
        }
        if line.starts_with('[') && line.ends_with(']') {
            let section = line[1..line.len() - 1].trim();
            if !section.is_empty() {
                current_group = section.to_string();
                sort_order = 0;
            }
            continue;
        }

        // SecureCRT format: `Z:"ButtonBarName"=...` or `S:"..."=SEND_STRING:cmd,label,color,...`
        // Also supports `SEND_STRING:` directly inside button bar entries.
        let value = match line.split_once('=') {
            Some((_, v)) => v.trim(),
            None => continue,
        };

        // ButtonBarV4 stores entries like `SEND_STRING:show version\r,Show Ver,0,0,0`
        if let Some(rest) = value.strip_prefix("SEND_STRING:") {
            let parts: Vec<&str> = rest.split(',').collect();
            let raw_cmd = parts.first().copied().unwrap_or("").trim();
            let label = parts
                .get(1)
                .map(|s| s.trim())
                .filter(|s| !s.is_empty())
                .unwrap_or(raw_cmd);
            if raw_cmd.is_empty() {
                continue;
            }
            let mut qc = QuickCommand::new(&current_group, label, raw_cmd);
            qc.auto_enter = false; // SecureCRT commands explicitly encode `\r` when needed.
            qc.parse_escapes = true;
            qc.securecrt_mode = true;
            qc.sort_order = sort_order;
            sort_order += 1;
            commands.push(qc);
        }
    }

    commands
}

/// Parse a single SecureCRT session `.ini` file (SSH2 or Serial).
pub fn parse_securecrt_session_ini(
    session_name: &str,
    group_path: &str,
    content: &str,
) -> Option<SessionConfig> {
    let mut protocol = String::new();
    let mut hostname = String::new();
    let mut username = String::new();
    let mut ssh2_port: u16 = 22;
    let mut com_port = String::new();
    let mut baud_rate: u32 = 115200;
    let mut data_bits: u8 = 8;
    let mut stop_bits: u8 = 1;
    let mut parity = SerialParity::None;
    let mut flow_control = SerialFlowControl::None;
    let mut emulation = String::new();

    for raw_line in content.lines() {
        let line = raw_line.trim().trim_start_matches('\u{feff}');
        let Some((lhs, rhs)) = line.split_once('=') else {
            continue;
        };
        let key = lhs
            .trim()
            .trim_start_matches("S:\"")
            .trim_start_matches("D:\"")
            .trim_end_matches('"');
        let val = rhs.trim();

        match key {
            "Protocol Name" => protocol = val.to_string(),
            "Hostname" => hostname = val.to_string(),
            "Username" => username = val.to_string(),
            "[SSH2] Port" | "Port" => {
                if let Ok(p) = u16::from_str_radix(val, 16) {
                    if p > 0 {
                        ssh2_port = p;
                    }
                } else if let Ok(p) = val.parse::<u16>() {
                    if p > 0 {
                        ssh2_port = p;
                    }
                }
            }
            "Com Port" => com_port = val.to_string(),
            "Baud Rate" => {
                if let Ok(b) = u32::from_str_radix(val, 16) {
                    if b > 0 {
                        baud_rate = b;
                    }
                }
            }
            "Data Bits" => {
                if let Ok(d) = u8::from_str_radix(val, 16) {
                    if (5..=8).contains(&d) {
                        data_bits = d;
                    }
                }
            }
            "Stop Bits" => {
                if let Ok(s) = u8::from_str_radix(val, 16) {
                    stop_bits = if s == 2 { 2 } else { 1 };
                }
            }
            "Parity" => {
                parity = match val {
                    "00000001" => SerialParity::Odd,
                    "00000002" => SerialParity::Even,
                    _ => SerialParity::None,
                };
            }
            "RTS/CTS" => {
                if val == "00000001" {
                    flow_control = SerialFlowControl::Hardware;
                }
            }
            "XON/XOFF" => {
                if val == "00000001" && flow_control == SerialFlowControl::None {
                    flow_control = SerialFlowControl::Software;
                }
            }
            "Emulation" => emulation = val.to_string(),
            _ => {}
        }
    }

    let group = if group_path.trim().is_empty() {
        "Default".to_string()
    } else {
        group_path.trim().to_string()
    };

    if protocol.eq_ignore_ascii_case("Serial") {
        if com_port.is_empty() {
            return None;
        }
        let mut s = SessionConfig::new_serial(session_name, com_port, baud_rate);
        s.group = group;
        s.serial.data_bits = data_bits;
        s.serial.stop_bits = stop_bits;
        s.serial.parity = parity;
        s.serial.flow_control = flow_control;
        s.term_type = map_securecrt_emulation(&emulation);
        return Some(s);
    }

    if protocol.eq_ignore_ascii_case("SSH2") || protocol.eq_ignore_ascii_case("SSH1") {
        if hostname.is_empty() {
            return None;
        }
        let mut s = SessionConfig::new_ssh(
            session_name,
            hostname,
            ssh2_port,
            if username.is_empty() { "root" } else { &username },
        );
        s.group = group;
        s.term_type = map_securecrt_emulation(&emulation);
        return Some(s);
    }

    None
}

fn map_securecrt_emulation(emulation: &str) -> String {
    let lower = emulation.trim().to_ascii_lowercase();
    if lower.contains("vt100") {
        "vt100".to_string()
    } else if lower.contains("vt220") {
        "vt220".to_string()
    } else if lower.contains("linux") {
        "linux".to_string()
    } else if lower.contains("ansi") {
        "ansi".to_string()
    } else if lower.contains("dumb") {
        "dumb".to_string()
    } else {
        "xterm-256color".to_string()
    }
}

/// Recursively import a SecureCRT `Sessions` directory preserving multi-level groups.
pub fn import_securecrt_sessions_dir(root: &Path) -> Result<Vec<SessionConfig>, ImportError> {
    let mut sessions = Vec::new();
    walk_securecrt_dir(root, root, &mut sessions)?;
    Ok(sessions)
}

fn walk_securecrt_dir(
    root: &Path,
    dir: &Path,
    out: &mut Vec<SessionConfig>,
) -> Result<(), ImportError> {
    for entry in std::fs::read_dir(dir)? {
        let entry = entry?;
        let path = entry.path();
        if path.is_dir() {
            walk_securecrt_dir(root, &path, out)?;
        } else if path
            .extension()
            .and_then(|e| e.to_str())
            .map(|e| e.eq_ignore_ascii_case("ini"))
            .unwrap_or(false)
        {
            let stem = path
                .file_stem()
                .and_then(|s| s.to_str())
                .unwrap_or("");
            if stem.is_empty() || stem.eq_ignore_ascii_case("__FolderData__") || stem.eq_ignore_ascii_case("Default") {
                continue;
            }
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
            if let Ok(content) = std::fs::read_to_string(&path) {
                if let Some(s) = parse_securecrt_session_ini(stem, &rel_group, &content) {
                    out.push(s);
                }
            }
        }
    }
    Ok(())
}

/// Import WindTerm `user.sessions` JSON content into FOSTerm `SessionConfig` entries.
pub fn parse_windterm_sessions_json(content: &str) -> Result<Vec<SessionConfig>, ImportError> {
    let val: serde_json::Value = serde_json::from_str(content)?;
    let arr = match val.as_array() {
        Some(a) => a,
        None => return Ok(Vec::new()),
    };

    let mut sessions = Vec::new();
    for item in arr {
        let proto = item
            .get("session.protocol")
            .and_then(|v| v.as_str())
            .unwrap_or("");
        let label = item
            .get("session.label")
            .and_then(|v| v.as_str())
            .unwrap_or("")
            .trim();
        let group = item
            .get("session.group")
            .and_then(|v| v.as_str())
            .unwrap_or("Default")
            .replace('>', "/");
        let target = item
            .get("session.target")
            .and_then(|v| v.as_str())
            .unwrap_or("")
            .trim();
        let port = item
            .get("session.port")
            .and_then(|v| v.as_u64())
            .unwrap_or(22) as u16;
        let user = item
            .get("session.userName")
            .and_then(|v| v.as_str())
            .unwrap_or("root");
        let term = item
            .get("terminal.type")
            .and_then(|v| v.as_str())
            .unwrap_or("xterm-256color");

        let name = if !label.is_empty() {
            label.to_string()
        } else if !target.is_empty() {
            target.to_string()
        } else {
            continue;
        };

        let mut cfg = if proto.eq_ignore_ascii_case("SSH") {
            if target.is_empty() {
                continue;
            }
            SessionConfig::new_ssh(name, target, if port == 0 { 22 } else { port }, user)
        } else if proto.eq_ignore_ascii_case("Serial") {
            if target.is_empty() {
                continue;
            }
            let baud = item
                .get("serial.baudRate")
                .and_then(|v| v.as_u64())
                .unwrap_or(115200) as u32;
            SessionConfig::new_serial(name, target, baud)
        } else if proto.eq_ignore_ascii_case("LocalShell") {
            SessionConfig::new_local(name)
        } else {
            continue;
        };

        cfg.group = if group.trim().is_empty() {
            "Default".to_string()
        } else {
            group.trim().to_string()
        };
        cfg.term_type = normalize_term_type(term);
        if cfg.protocol == Protocol::Ssh || cfg.protocol == Protocol::Serial || cfg.protocol == Protocol::LocalShell {
            sessions.push(cfg);
        }
    }

    Ok(sessions)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn parses_securecrt_buttonbar_with_delays() {
        let ini = r#"
[Cisco Switch]
S:"btn1"=SEND_STRING:enable\r\pconfigure terminal\r,Enable Conf,0,0,0
S:"btn2"=SEND_STRING:show ip int brief\r,Interfaces,0,0,0
"#;
        let cmds = parse_securecrt_buttonbar_ini(ini);
        assert_eq!(cmds.len(), 2);
        assert_eq!(cmds[0].group, "Cisco Switch");
        assert_eq!(cmds[0].label, "Enable Conf");
        assert!(cmds[0].securecrt_mode);
        assert!(!cmds[0].auto_enter);
    }

    #[test]
    fn parses_securecrt_ssh2_non22_and_serial_ini() {
        let ssh_ini = r#"
S:"Protocol Name"=SSH2
S:"Hostname"=10.10.1.5
S:"Username"=ops
D:"[SSH2] Port"=000008ae
S:"Emulation"=VT100
"#;
        let s = parse_securecrt_session_ini("core-sw", "DC1/Net", ssh_ini).unwrap();
        assert_eq!(s.protocol, Protocol::Ssh);
        assert_eq!(s.port, 2222);
        assert_eq!(s.group, "DC1/Net");
        assert_eq!(s.term_type, "vt100");

        let ser_ini = r#"
S:"Protocol Name"=Serial
S:"Com Port"=COM7
D:"Baud Rate"=00002580
"#;
        let ser = parse_securecrt_session_ini("console-1", "Lab", ser_ini).unwrap();
        assert_eq!(ser.protocol, Protocol::Serial);
        assert_eq!(ser.serial.port_name, "COM7");
        assert_eq!(ser.serial.baud_rate, 9600);
    }

    #[test]
    fn parses_windterm_sessions() {
        let json = r#"[
            {
                "session.protocol": "SSH",
                "session.label": "web-01",
                "session.group": "Prod>Web",
                "session.target": "192.168.50.10",
                "session.port": 2202,
                "session.userName": "ubuntu",
                "terminal.type": "xterm-256color"
            }
        ]"#;
        let list = parse_windterm_sessions_json(json).unwrap();
        assert_eq!(list.len(), 1);
        assert_eq!(list[0].group, "Prod/Web");
        assert_eq!(list[0].port, 2202);
        assert_eq!(list[0].username, "ubuntu");
    }
}
