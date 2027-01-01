//! Importers for legacy FOSTerm databases, SecureCRT (sessions & button bars), and WindTerm sessions.

mod qt_settings;
pub mod legacy;
pub mod windterm;

pub use windterm::{
    discover_windterm_session_files, find_default_windterm_session_files, parse_windterm_from_path,
    parse_windterm_json_bytes, parse_windterm_json_str, parse_windterm_session_array,
    parse_windterm_sessions_json, WindTermParseResult, WindTermSkippedItem,
};

use fosterm_core::{
    QuickCommand, SerialFlowControl, SerialParity, SessionConfig,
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

#[cfg(test)]
mod tests {
    use super::*;
    use fosterm_core::Protocol;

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

    #[test]
    fn windterm_first_10_records_parity_regression() {
        let json = r#"[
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
            "session.uuid": "{22222222-2222-2222-2222-222222222222}",
            "session.label": "App-GBK",
            "session.group": "\\Production\\Apps\\",
            "session.protocol": "SSH2",
            "session.target": "deploy@10.0.1.20",
            "session.port": 2200,
            "session.jumpServer": "{11111111-1111-1111-1111-111111111111}",
            "session.note": "Legacy GBK service",
            "terminal.encoding": "GB18030"
          },
          {
            "session.label": "Files-SFTP",
            "session.group": ["Team", "Storage"],
            "session.protocol": "SFTP",
            "session.jumpServer": "{11111111-1111-1111-1111-111111111111}",
            "session.target": "sftp://fileadm@10.0.2.30:2223/data"
          },
          {
            "session.label": "Switch-Telnet",
            "session.protocol": "Telnet",
            "session.target": "192.168.1.254"
          },
          {
            "session.label": "Legacy-RLogin",
            "session.protocol": "RLogin",
            "session.target": "admin@192.168.2.5"
          },
          {
            "session.label": "Win-RDP",
            "session.protocol": "RDP",
            "session.target": "Administrator@10.1.1.50"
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
            "session.label": "FolderOnly",
            "session.group": "Production"
          }
        ]"#;
        let list = parse_windterm_sessions_json(json).unwrap();
        assert_eq!(list.len(), 8);
        assert_eq!(list[0].host, "10.0.0.10");
        assert_eq!(list[0].port, 2222);
        assert_eq!(list[0].username, "ops");
        assert_eq!(list[0].group, "Production/Core");
        assert_eq!(list[0].description, "Primary jump host");
        assert_eq!(list[7].serial.parity, SerialParity::Even);
        assert_eq!(list[7].serial.stop_bits, 2);
        assert_eq!(list[7].serial.flow_control, SerialFlowControl::Hardware);
    }
}
