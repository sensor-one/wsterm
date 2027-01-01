//! Importers for legacy FOSTerm databases, SecureCRT (sessions & button bars),
//! WindTerm sessions, and XShell session directories.

pub mod legacy;
pub mod qt_settings;
pub mod securecrt;
pub mod windterm;
pub mod xshell;

pub use securecrt::{
    decode_legacy_text_bytes, find_default_securecrt_sessions_dir, import_securecrt_sessions_dir,
    parse_securecrt_buttonbar_file, parse_securecrt_buttonbar_ini, parse_securecrt_buttonbar_text,
    parse_securecrt_from_path, parse_securecrt_session_ini, parse_securecrt_sessions_dir,
    parse_securecrt_xml_file, parse_securecrt_xml_str, CrtButtonBarParseResult,
    SecureCrtParseResult,
};
pub use windterm::{
    discover_windterm_session_files, find_default_windterm_session_files, parse_windterm_from_path,
    parse_windterm_json_bytes, parse_windterm_json_str, parse_windterm_session_array,
    parse_windterm_sessions_json, WindTermParseResult, WindTermSkippedItem,
};
pub use xshell::{
    find_default_xshell_sessions_dirs, parse_xshell_session_bytes, parse_xshell_sessions_dir,
    XShellParseResult,
};

use thiserror::Error;

#[derive(Debug, Error)]
pub enum ImportError {
    #[error("io error: {0}")]
    Io(#[from] std::io::Error),
    #[error("json parse error: {0}")]
    Json(#[from] serde_json::Error),
}

#[cfg(test)]
mod tests {
    use super::*;
    use fosterm_core::{Protocol, SerialFlowControl, SerialParity};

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

    #[test]
    fn securecrt_v4_buttonbar_and_telnet_serial_parity_regression() {
        let ini = "Z:\"Default\"=00000002\r\n SEND,ls -la\\r,ll,00000000,,,0,4,\r\n SEND,\\003,Ctrl+C,00ff0000,,,0,0,\r\n";
        let cmds = parse_securecrt_buttonbar_ini(ini);
        assert_eq!(cmds.len(), 2);
        assert_eq!(cmds[0].command, "ls -la");
        assert!(cmds[0].auto_enter);

        let telnet_ini =
            "S:\"Protocol Name\"=Telnet\r\nS:\"Hostname\"=192.168.50.1\r\nD:\"Port\"=00000909\r\n";
        let t = parse_securecrt_session_ini("Core-SW1", "Lab/Switches", telnet_ini).unwrap();
        assert_eq!(t.protocol, Protocol::Telnet);
        assert_eq!(t.port, 2313);
    }
}
