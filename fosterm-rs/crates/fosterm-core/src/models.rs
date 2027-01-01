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

/// Recognized local shell variant parsed from quick-connect input.
#[derive(Debug, Clone, PartialEq, Eq)]
pub enum LocalShellKind {
    PowerShell,
    Pwsh,
    Cmd,
    GitBash,
    Wsl(Option<String>),
}

/// Parsed quick-connect target (e.g. `user@10.0.0.1:2222`, `COM5:115200`, `cmd`, `wsl:Ubuntu`).
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct QuickConnectTarget {
    pub protocol: Protocol,
    pub host: String,
    pub port: u16,
    pub username: String,
    pub local_kind: Option<LocalShellKind>,
    pub serial_baud: Option<u32>,
}

/// Strictly parse and validate a user-entered quick-connect string.
/// Rejects unsupported URI schemes and invalid ports instead of silently falling back to SSH.
pub fn parse_quick_connect_checked(input: &str) -> Result<QuickConnectTarget, String> {
    let trimmed = input.trim();
    if trimmed.is_empty() {
        return Err("请输入连接目标（如 root@10.0.0.1:22、COM5、cmd、pwsh、wsl:Ubuntu）".to_string());
    }
    let lower = trimmed.to_ascii_lowercase();

    // 1. Local shell / WSL dispatch
    if lower == "local" || lower == "powershell" || lower == "ps" || lower == "shell" {
        return Ok(QuickConnectTarget {
            protocol: Protocol::LocalShell,
            host: "PowerShell".to_string(),
            port: 0,
            username: String::new(),
            local_kind: Some(LocalShellKind::PowerShell),
            serial_baud: None,
        });
    }
    if lower == "pwsh" || lower == "powershell7" {
        return Ok(QuickConnectTarget {
            protocol: Protocol::LocalShell,
            host: "PowerShell 7 (pwsh)".to_string(),
            port: 0,
            username: String::new(),
            local_kind: Some(LocalShellKind::Pwsh),
            serial_baud: None,
        });
    }
    if lower == "cmd" || lower == "cmd.exe" {
        return Ok(QuickConnectTarget {
            protocol: Protocol::LocalShell,
            host: "Command Prompt (cmd)".to_string(),
            port: 0,
            username: String::new(),
            local_kind: Some(LocalShellKind::Cmd),
            serial_baud: None,
        });
    }
    if lower == "gitbash" || lower == "git-bash" || lower == "bash" {
        return Ok(QuickConnectTarget {
            protocol: Protocol::LocalShell,
            host: "Git Bash".to_string(),
            port: 0,
            username: String::new(),
            local_kind: Some(LocalShellKind::GitBash),
            serial_baud: None,
        });
    }
    if lower == "wsl" {
        return Ok(QuickConnectTarget {
            protocol: Protocol::LocalShell,
            host: "WSL".to_string(),
            port: 0,
            username: String::new(),
            local_kind: Some(LocalShellKind::Wsl(None)),
            serial_baud: None,
        });
    }
    if let Some(rest) = trimmed
        .strip_prefix("wsl:")
        .or_else(|| trimmed.strip_prefix("WSL:"))
        .or_else(|| trimmed.strip_prefix("wsl://"))
        .or_else(|| trimmed.strip_prefix("WSL://"))
    {
        let distro = rest.trim().trim_matches('/');
        if distro.is_empty() {
            return Err("WSL 发行版名称不能为空，示例：wsl:Ubuntu".to_string());
        }
        return Ok(QuickConnectTarget {
            protocol: Protocol::LocalShell,
            host: format!("WSL ({distro})"),
            port: 0,
            username: String::new(),
            local_kind: Some(LocalShellKind::Wsl(Some(distro.to_string()))),
            serial_baud: None,
        });
    }

    // 2. Serial port (`COM5` or `COM5:9600`)
    if lower.starts_with("com") {
        let (port_part, baud_part) = match trimmed.split_once(':') {
            Some((p, b)) => (p.trim(), Some(b.trim())),
            None => (trimmed, None),
        };
        let port_digits = &port_part[3..];
        if !port_digits.is_empty() && port_digits.chars().all(|c| c.is_ascii_digit()) {
            let baud = if let Some(b_str) = baud_part {
                let parsed: u32 = b_str
                    .parse()
                    .map_err(|_| format!("无效的串口波特率: '{b_str}'"))?;
                if parsed == 0 {
                    return Err("串口波特率必须大于 0".to_string());
                }
                Some(parsed)
            } else {
                None
            };
            return Ok(QuickConnectTarget {
                protocol: Protocol::Serial,
                host: port_part.to_ascii_uppercase(),
                port: 0,
                username: String::new(),
                local_kind: None,
                serial_baud: baud,
            });
        }
    }

    // 3. Reject unsupported URI schemes cleanly instead of falling back to SSH
    if let Some((scheme, _)) = trimmed.split_once("://") {
        if !scheme.eq_ignore_ascii_case("ssh") {
            return Err(format!(
                "快速连接暂不支持 '{scheme}://' 协议（支持 ssh://、COM 串口、cmd、pwsh、powershell、gitbash、wsl:<发行版>）"
            ));
        }
    }

    let stripped = trimmed
        .strip_prefix("ssh://")
        .or_else(|| trimmed.strip_prefix("SSH://"))
        .unwrap_or(trimmed);

    let (username, host_port) = match stripped.rsplit_once('@') {
        Some((u, hp)) => {
            let u = u.trim();
            if u.is_empty() {
                return Err("SSH 用户名不能为空".to_string());
            }
            (u.to_string(), hp.trim())
        }
        None => ("root".to_string(), stripped),
    };

    if host_port.is_empty() {
        return Err("SSH 主机地址不能为空".to_string());
    }

    // Handle bracketed IPv6 like `[2001:db8::1]:2222`.
    let (host, port) = if let Some(rest) = host_port.strip_prefix('[') {
        let Some((ipv6, tail)) = rest.split_once(']') else {
            return Err("IPv6 地址缺少右括号 ']'".to_string());
        };
        let port = if tail.is_empty() {
            22
        } else if let Some(p_str) = tail.strip_prefix(':') {
            parse_valid_port(p_str)?
        } else {
            return Err(format!("IPv6 地址后包含无效字符: '{tail}'"));
        };
        (ipv6.trim().to_string(), port)
    } else if host_port.matches(':').count() == 1 {
        let (h, p_str) = host_port.split_once(':').unwrap();
        let port = parse_valid_port(p_str)?;
        (h.trim().to_string(), port)
    } else if host_port.matches(':').count() > 1 {
        // Unbracketed IPv6 address without port.
        (host_port.to_string(), 22)
    } else {
        (host_port.to_string(), 22)
    };

    if host.is_empty() || host.contains(char::is_whitespace) {
        return Err(format!("无效的主机地址: '{host}'"));
    }

    Ok(QuickConnectTarget {
        protocol: Protocol::Ssh,
        host,
        port,
        username,
        local_kind: None,
        serial_baud: None,
    })
}

fn parse_valid_port(raw: &str) -> Result<u16, String> {
    let trimmed = raw.trim();
    let p: u16 = trimmed
        .parse()
        .map_err(|_| format!("端口号 '{trimmed}' 无效（必须是 1~65535 的整数）"))?;
    if p == 0 {
        return Err("端口号必须在 1~65535 之间".to_string());
    }
    Ok(p)
}

/// Convenience wrapper returning `Option<QuickConnectTarget>`.
pub fn parse_quick_connect(input: &str) -> Option<QuickConnectTarget> {
    parse_quick_connect_checked(input).ok()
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

        let com = parse_quick_connect("com5:9600").unwrap();
        assert_eq!(com.protocol, Protocol::Serial);
        assert_eq!(com.host, "COM5");
        assert_eq!(com.serial_baud, Some(9600));

        let cmd = parse_quick_connect("cmd").unwrap();
        assert_eq!(cmd.protocol, Protocol::LocalShell);
        assert_eq!(cmd.local_kind, Some(LocalShellKind::Cmd));

        let pwsh = parse_quick_connect("pwsh").unwrap();
        assert_eq!(pwsh.local_kind, Some(LocalShellKind::Pwsh));

        let wsl = parse_quick_connect("wsl:Ubuntu-22.04").unwrap();
        assert_eq!(
            wsl.local_kind,
            Some(LocalShellKind::Wsl(Some("Ubuntu-22.04".into())))
        );

        // Invalid ports & unsupported URIs must return Err instead of silently falling back to SSH!
        assert!(parse_quick_connect_checked("root@10.0.0.1:0").is_err());
        assert!(parse_quick_connect_checked("root@10.0.0.1:99999").is_err());
        assert!(parse_quick_connect_checked("root@10.0.0.1:abc").is_err());
        assert!(parse_quick_connect_checked("http://example.com").is_err());
        assert!(parse_quick_connect_checked("rdp://10.0.0.2").is_err());
    }

    #[test]
    fn term_type_normalization() {
        assert_eq!(normalize_term_type("VT100"), "vt100");
        assert_eq!(normalize_term_type("  "), "xterm-256color");
        assert_eq!(normalize_term_type("unknown-term"), "xterm-256color");
    }
}
