use crate::input_settings::{InputSettings, SessionInputOverrides};
use chrono::{DateTime, Utc};
use serde::{Deserialize, Serialize};
use uuid::Uuid;

/// Supported terminal transport protocols in FOSTerm Stage 1.
#[derive(Debug, Clone, Copy, PartialEq, Eq, Hash, Serialize, Deserialize)]
#[serde(rename_all = "snake_case")]
pub enum Protocol {
    Ssh,
    Serial,
    LocalShell,
}

impl Protocol {
    pub fn label(&self) -> &'static str {
        match self {
            Protocol::Ssh => "SSH",
            Protocol::Serial => "Serial",
            Protocol::LocalShell => "Local",
        }
    }
}

/// Supported `$TERM` values (curated dropdown options).
pub const SUPPORTED_TERM_TYPES: &[&str] = &[
    "xterm-256color",
    "xterm",
    "vt100",
    "vt220",
    "linux",
    "screen-256color",
    "tmux-256color",
    "ansi",
    "dumb",
];

pub const DEFAULT_TERM_TYPE: &str = "xterm-256color";

pub fn normalize_term_type(raw: &str) -> String {
    let trimmed = raw.trim();
    if trimmed.is_empty() {
        return DEFAULT_TERM_TYPE.to_string();
    }
    for &known in SUPPORTED_TERM_TYPES {
        if known.eq_ignore_ascii_case(trimmed) {
            return known.to_string();
        }
    }
    DEFAULT_TERM_TYPE.to_string()
}

/// Authentication method for SSH sessions.
#[derive(Debug, Clone, Copy, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "snake_case")]
pub enum AuthMethod {
    Password,
    PrivateKey,
    KeyboardInteractive,
}

/// Serial port flow control setting.
#[derive(Debug, Clone, Copy, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "snake_case")]
pub enum SerialFlowControl {
    None,
    Software,
    Hardware,
}

/// Serial port parity setting.
#[derive(Debug, Clone, Copy, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "snake_case")]
pub enum SerialParity {
    None,
    Odd,
    Even,
}

/// Serial port parameters.
#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
pub struct SerialConfig {
    pub port_name: String,
    pub baud_rate: u32,
    pub data_bits: u8,
    pub stop_bits: u8,
    pub parity: SerialParity,
    pub flow_control: SerialFlowControl,
}

impl Default for SerialConfig {
    fn default() -> Self {
        Self {
            port_name: String::new(),
            baud_rate: 115200,
            data_bits: 8,
            stop_bits: 1,
            parity: SerialParity::None,
            flow_control: SerialFlowControl::None,
        }
    }
}

/// Local shell configuration (Windows ConPTY / Unix PTY).
#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
pub struct LocalShellConfig {
    /// Executable path or name (e.g., `powershell.exe`, `cmd.exe`, `pwsh.exe`).
    pub program: String,
    pub args: Vec<String>,
    pub working_dir: Option<String>,
}

impl Default for LocalShellConfig {
    fn default() -> Self {
        #[cfg(windows)]
        let program = "powershell.exe".to_string();
        #[cfg(not(windows))]
        let program = "/bin/bash".to_string();
        Self {
            program,
            args: Vec::new(),
            working_dir: None,
        }
    }
}

/// A saved connection session (SSH, Serial, or Local Shell).
#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
pub struct SessionConfig {
    pub id: String,
    pub name: String,
    /// Hierarchical group path separated by `/`, e.g. `"Default"` or `"Prod/Core"`.
    pub group: String,
    pub protocol: Protocol,
    pub host: String,
    pub port: u16,
    pub username: String,
    pub auth_method: AuthMethod,
    /// Encrypted password blob (base64-encoded ciphertext from `fosterm-vault`).
    pub encrypted_password: Option<String>,
    /// Optional path to private key file.
    pub private_key_path: Option<String>,
    /// Encrypted passphrase for private key.
    pub encrypted_passphrase: Option<String>,
    /// Terminal type advertised to remote PTY (`$TERM`).
    pub term_type: String,
    /// Character encoding name (default `"UTF-8"`).
    pub encoding: String,
    /// Optional serial port parameters when `protocol == Protocol::Serial`.
    pub serial: SerialConfig,
    /// Optional local shell parameters when `protocol == Protocol::LocalShell`.
    pub local_shell: LocalShellConfig,
    /// Remembered quick-command group name for this session.
    pub quick_cmd_group: Option<String>,
    /// Per-session terminal input overrides (None fields inherit global AppSettings::input).
    #[serde(default)]
    pub input_overrides: SessionInputOverrides,
    /// Notes / description.
    pub description: String,
    pub updated_at: DateTime<Utc>,
}

impl SessionConfig {
    pub fn new_ssh(name: impl Into<String>, host: impl Into<String>, port: u16, username: impl Into<String>) -> Self {
        Self {
            id: Uuid::new_v4().to_string(),
            name: name.into(),
            group: "Default".to_string(),
            protocol: Protocol::Ssh,
            host: host.into(),
            port,
            username: username.into(),
            auth_method: AuthMethod::Password,
            encrypted_password: None,
            private_key_path: None,
            encrypted_passphrase: None,
            term_type: DEFAULT_TERM_TYPE.to_string(),
            encoding: "UTF-8".to_string(),
            serial: SerialConfig::default(),
            local_shell: LocalShellConfig::default(),
            quick_cmd_group: None,
            input_overrides: SessionInputOverrides::default(),
            description: String::new(),
            updated_at: Utc::now(),
        }
    }

    pub fn new_serial(name: impl Into<String>, port_name: impl Into<String>, baud_rate: u32) -> Self {
        let mut s = Self::new_ssh(name, "", 0, "");
        s.protocol = Protocol::Serial;
        s.serial.port_name = port_name.into();
        s.serial.baud_rate = baud_rate;
        s
    }

    pub fn new_local(name: impl Into<String>) -> Self {
        let mut s = Self::new_ssh(name, "localhost", 0, "");
        s.protocol = Protocol::LocalShell;
        s
    }
}

/// Quick command button entry displayed in the Quick Command Bar.
#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
pub struct QuickCommand {
    pub id: String,
    pub group: String,
    pub label: String,
    pub command: String,
    pub auto_enter: bool,
    pub parse_escapes: bool,
    pub securecrt_mode: bool,
    pub description: String,
    pub sort_order: i32,
}

impl QuickCommand {
    pub fn new(group: impl Into<String>, label: impl Into<String>, command: impl Into<String>) -> Self {
        Self {
            id: Uuid::new_v4().to_string(),
            group: group.into(),
            label: label.into(),
            command: command.into(),
            auto_enter: true,
            parse_escapes: false,
            securecrt_mode: false,
            description: String::new(),
            sort_order: 0,
        }
    }
}

/// Visual theme selection.
#[derive(Debug, Clone, Copy, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "snake_case")]
pub enum AppTheme {
    Dark,
    Obsidian,
    Light,
}

/// Persisted global application settings.
#[derive(Debug, Clone, PartialEq, Serialize, Deserialize)]
#[serde(default)]
pub struct AppSettings {
    pub theme: AppTheme,
    pub font_family: String,
    pub font_size: f32,
    pub scrollback_lines: usize,
    pub default_term_type: String,
    pub auto_connect_sftp: bool,
    pub output_highlight_enabled: bool,
    pub autocomplete_enabled: bool,
    pub quick_cmd_button_width: u32,
    pub show_quick_cmd_bar: bool,
    pub show_session_sidebar: bool,
    pub show_sftp_sidebar: bool,
    pub ssh_keepalive_secs: u64,
    pub tab_min_width: u32,
    pub tab_max_width: u32,
    pub input: InputSettings,
}

impl Default for AppSettings {
    fn default() -> Self {
        Self {
            theme: AppTheme::Dark,
            font_family: "Cascadia Mono".to_string(),
            font_size: 14.0,
            scrollback_lines: 10_000,
            default_term_type: DEFAULT_TERM_TYPE.to_string(),
            auto_connect_sftp: false,
            output_highlight_enabled: true,
            autocomplete_enabled: true,
            quick_cmd_button_width: 0, // 0 = auto fit
            show_quick_cmd_bar: true,
            show_session_sidebar: true,
            show_sftp_sidebar: true,
            ssh_keepalive_secs: 30,
            tab_min_width: 96,
            tab_max_width: 220,
            input: InputSettings::default(),
        }
    }
}

/// Parsed quick-connect target (e.g. `user@10.0.0.1:2222` or `COM5` or `local`).
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct QuickConnectTarget {
    pub protocol: Protocol,
    pub host: String,
    pub port: u16,
    pub username: String,
}

/// Parse a user-entered quick-connect string into a structured target.
pub fn parse_quick_connect(input: &str) -> Option<QuickConnectTarget> {
    let trimmed = input.trim();
    if trimmed.is_empty() {
        return None;
    }
    let lower = trimmed.to_ascii_lowercase();
    if lower == "local" || lower == "powershell" || lower == "cmd" || lower == "shell" {
        return Some(QuickConnectTarget {
            protocol: Protocol::LocalShell,
            host: trimmed.to_string(),
            port: 0,
            username: String::new(),
        });
    }
    if lower.starts_with("com") && lower[3..].chars().all(|c| c.is_ascii_digit()) && lower.len() > 3 {
        return Some(QuickConnectTarget {
            protocol: Protocol::Serial,
            host: trimmed.to_ascii_uppercase(),
            port: 0,
            username: String::new(),
        });
    }

    let stripped = trimmed
        .strip_prefix("ssh://")
        .or_else(|| trimmed.strip_prefix("SSH://"))
        .unwrap_or(trimmed);

    let (username, host_port) = match stripped.rsplit_once('@') {
        Some((u, hp)) => (u.trim().to_string(), hp.trim()),
        None => ("root".to_string(), stripped),
    };

    if host_port.is_empty() {
        return None;
    }

    // Handle bracketed IPv6 like `[2001:db8::1]:2222`.
    let (host, port) = if let Some(rest) = host_port.strip_prefix('[') {
        if let Some((ipv6, tail)) = rest.split_once(']') {
            let port = tail
                .strip_prefix(':')
                .and_then(|p| p.parse::<u16>().ok())
                .unwrap_or(22);
            (ipv6.to_string(), port)
        } else {
            return None;
        }
    } else if host_port.matches(':').count() == 1 {
        let (h, p) = host_port.split_once(':').unwrap();
        let port = p.parse::<u16>().unwrap_or(22);
        (h.to_string(), port)
    } else {
        (host_port.to_string(), 22)
    };

    if host.is_empty() {
        return None;
    }

    Some(QuickConnectTarget {
        protocol: Protocol::Ssh,
        host,
        port,
        username,
    })
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn quick_connect_parsing() {
        let t = parse_quick_connect("admin@192.168.1.10:2222").unwrap();
        assert_eq!(t.protocol, Protocol::Ssh);
        assert_eq!(t.username, "admin");
        assert_eq!(t.host, "192.168.1.10");
        assert_eq!(t.port, 2222);

        let ipv6 = parse_quick_connect("ssh://ops@[2001:db8::1]:2200").unwrap();
        assert_eq!(ipv6.host, "2001:db8::1");
        assert_eq!(ipv6.port, 2200);
        assert_eq!(ipv6.username, "ops");

        let com = parse_quick_connect("com5").unwrap();
        assert_eq!(com.protocol, Protocol::Serial);
        assert_eq!(com.host, "COM5");

        let loc = parse_quick_connect("local").unwrap();
        assert_eq!(loc.protocol, Protocol::LocalShell);
    }

    #[test]
    fn term_type_normalization() {
        assert_eq!(normalize_term_type("VT100"), "vt100");
        assert_eq!(normalize_term_type("  "), "xterm-256color");
        assert_eq!(normalize_term_type("unknown-term"), "xterm-256color");
    }
}
