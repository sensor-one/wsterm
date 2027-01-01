use crate::input_settings::{InputSettings, SessionInputOverrides};
use chrono::{DateTime, Utc};
use serde::{Deserialize, Serialize};
use uuid::Uuid;

/// Supported terminal and remote session protocols in FOSTerm.
#[derive(Debug, Clone, Copy, PartialEq, Eq, Hash, Serialize, Deserialize)]
#[serde(rename_all = "snake_case")]
pub enum Protocol {
    Ssh,
    Sftp,
    Serial,
    LocalShell,
    Telnet,
    RLogin,
    Rdp,
    Vnc,
    Web,
}

impl Protocol {
    pub fn label(&self) -> &'static str {
        match self {
            Protocol::Ssh => "SSH",
            Protocol::Sftp => "SFTP",
            Protocol::Serial => "Serial",
            Protocol::LocalShell => "Local",
            Protocol::Telnet => "Telnet",
            Protocol::RLogin => "RLogin",
            Protocol::Rdp => "RDP",
            Protocol::Vnc => "VNC",
            Protocol::Web => "Web",
        }
    }

    pub fn is_ssh_family(&self) -> bool {
        matches!(self, Protocol::Ssh | Protocol::Sftp)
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
    if trimmed.len() <= 64 && trimmed.bytes().all(|c| c.is_ascii_alphanumeric() || b"._+-".contains(&c)) {
        trimmed.to_string()
    } else {
        DEFAULT_TERM_TYPE.to_string()
    }
}

/// Map an external emulator / `$TERM` name (from WindTerm, SecureCRT, etc.) to a sanitized
/// FOSTerm `$TERM` value, matching C++ `WoTerminalType::mapExternalEmulation`.
/// Returns `None` for empty, `"Default"`, `"auto"`, or invalid strings so callers can leave
/// the default/inherited terminal type unchanged.
pub fn map_external_term_type(raw: &str) -> Option<String> {
    if raw.contains('\r') || raw.contains('\n') {
        return None;
    }
    let trimmed = raw.trim();
    if trimmed.is_empty() || trimmed.len() > 64 {
        return None;
    }
    let lower = trimmed.to_ascii_lowercase();
    if lower == "default" || lower == "auto" {
        return None;
    }
    if lower == "xterm-256color" || lower == "xterm-256" {
        return Some("xterm-256color".to_string());
    }
    if matches!(
        lower.as_str(),
        "xterm"
            | "xterm-color"
            | "vt100"
            | "vt102"
            | "vt220"
            | "ansi"
            | "linux"
            | "dumb"
            | "scoansi"
            | "wyse50"
            | "wyse60"
            | "screen"
            | "screen-256color"
            | "tmux"
            | "tmux-256color"
    ) {
        return Some(lower);
    }
    if trimmed
        .bytes()
        .all(|c| c.is_ascii_alphanumeric() || b"-_.+".contains(&c))
    {
        Some(trimmed.to_string())
    } else {
        None
    }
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

/// SSH local port forwarding rule (`-L local_host:local_port:remote_host:remote_port`).
#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
pub struct SshTunnelRule {
    pub local_host: String,
    pub local_port: u16,
    pub remote_host: String,
    pub remote_port: u16,
}

impl SshTunnelRule {
    pub fn format_spec(&self) -> String {
        format!(
            "{}:{}->{}:{}",
            self.local_host, self.local_port, self.remote_host, self.remote_port
        )
    }
}

/// Parse comma/semicolon/newline-separated SSH local tunnel rules.
/// Accepts `127.0.0.1:8080->10.0.0.2:80`, `8080->10.0.0.2:80`, or `8080:10.0.0.2:80`.
pub fn parse_tunnel_rules(raw: &str) -> Result<Vec<SshTunnelRule>, String> {
    let mut out = Vec::new();
    for piece in raw.split([',', ';', '\n', '\r']) {
        let s = piece.trim();
        if s.is_empty() {
            continue;
        }
        let (left, right) = if let Some((l, r)) = s.split_once("->") {
            (l.trim(), r.trim())
        } else {
            let parts: Vec<&str> = s.split(':').collect();
            match parts.as_slice() {
                [lp, rh, rp] => {
                    let local_port = parse_valid_port(lp)?;
                    let remote_port = parse_valid_port(rp)?;
                    let remote_host = rh.trim();
                    if remote_host.is_empty() {
                        return Err(format!("隧道目标主机不能为空: '{s}'"));
                    }
                    out.push(SshTunnelRule {
                        local_host: "127.0.0.1".to_string(),
                        local_port,
                        remote_host: remote_host.to_string(),
                        remote_port,
                    });
                    continue;
                }
                [lh, lp, rh, rp] => {
                    let local_port = parse_valid_port(lp)?;
                    let remote_port = parse_valid_port(rp)?;
                    let local_host = if lh.trim().is_empty() { "127.0.0.1" } else { lh.trim() };
                    let remote_host = rh.trim();
                    if remote_host.is_empty() {
                        return Err(format!("隧道目标主机不能为空: '{s}'"));
                    }
                    out.push(SshTunnelRule {
                        local_host: local_host.to_string(),
                        local_port,
                        remote_host: remote_host.to_string(),
                        remote_port,
                    });
                    continue;
                }
                _ => {
                    return Err(format!(
                        "隧道格式无效: '{s}'（示例：127.0.0.1:8080->10.0.0.2:80 或 8080:10.0.0.2:80）"
                    ));
                }
            }
        };

        let (local_host, local_port) = match left.rsplit_once(':') {
            Some((h, p)) => (
                if h.trim().is_empty() { "127.0.0.1" } else { h.trim() }.to_string(),
                parse_valid_port(p)?,
            ),
            None => ("127.0.0.1".to_string(), parse_valid_port(left)?),
        };
        let Some((rh, rp)) = right.rsplit_once(':') else {
            return Err(format!("隧道目标缺少端口: '{right}'"));
        };
        let remote_host = rh.trim().trim_matches(|c| c == '[' || c == ']').to_string();
        if remote_host.is_empty() {
            return Err(format!("隧道目标主机不能为空: '{s}'"));
        }
        let remote_port = parse_valid_port(rp)?;
        out.push(SshTunnelRule {
            local_host,
            local_port,
            remote_host,
            remote_port,
        });
    }
    Ok(out)
}

pub fn format_tunnel_rules(rules: &[SshTunnelRule]) -> String {
    rules
        .iter()
        .map(SshTunnelRule::format_spec)
        .collect::<Vec<_>>()
        .join(", ")
}

/// Unified RDP parameters shared across settings UI and launcher (zero mismatch!).
#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
#[serde(default)]
pub struct RdpConfig {
    pub color_depth: u8,
    pub smart_sizing: bool,
    pub font_smoothing: bool,
    pub fullscreen: bool,
    pub width: u16,
    pub height: u16,
}

impl Default for RdpConfig {
    fn default() -> Self {
        Self {
            color_depth: 32,
            smart_sizing: true,
            font_smoothing: true,
            fullscreen: false,
            width: 1440,
            height: 900,
        }
    }
}

/// A saved connection session (SSH, Telnet, RLogin, Serial, Local Shell, RDP, or Web).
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
    /// Optional SSH ProxyJump bastion session ID (Task 5.1).
    #[serde(default)]
    pub jump_session_id: Option<String>,
    /// Optional SSH local port forwarding rules (`-L`, Task 5.1).
    #[serde(default)]
    pub local_forwards: Vec<SshTunnelRule>,
    /// Unified RDP parameters when `protocol == Protocol::Rdp` (Task 5.2).
    #[serde(default)]
    pub rdp: RdpConfig,
    /// Remembered quick-command group name for this session.
    pub quick_cmd_group: Option<String>,
    /// Per-session terminal input overrides (None fields inherit global AppSettings::input).
    #[serde(default)]
    pub input_overrides: SessionInputOverrides,
    /// Display sort order within a group (lower comes first).
    #[serde(default)]
    pub sort_order: i32,
    /// Notes / description.
    pub description: String,
    pub updated_at: DateTime<Utc>,
}

impl SessionConfig {
    /// Protocol-native default `$TERM` when neither the session nor global settings specify one.
    pub fn protocol_default_term_type(protocol: Protocol) -> &'static str {
        match protocol {
            Protocol::Telnet => "xterm",
            _ => DEFAULT_TERM_TYPE,
        }
    }

    /// Resolve effective `$TERM`:
    /// 1. Explicit per-session override (`!self.term_type.trim().is_empty()`)
    /// 2. Global default (`!global_default.trim().is_empty()`)
    /// 3. Protocol default (`xterm` for Telnet, `xterm-256color` for SSH/RLogin/LocalShell)
    pub fn effective_term_type(&self, global_default: &str) -> String {
        let per_session = self.term_type.trim();
        if !per_session.is_empty() {
            return normalize_term_type(per_session);
        }
        let per_global = global_default.trim();
        if !per_global.is_empty() {
            return normalize_term_type(per_global);
        }
        Self::protocol_default_term_type(self.protocol).to_string()
    }

    /// True when this session inherits the global `$TERM` rather than pinning an explicit override.
    pub fn inherits_global_term_type(&self) -> bool {
        self.term_type.trim().is_empty()
    }

    /// Validate the entire route before credentials are read or a socket is opened.
    pub fn ssh_route<'a>(&'a self, sessions: &'a [Self]) -> Result<Vec<&'a Self>, String> {
        let mut chain = vec![self];
        let mut current = self;
        while let Some(id) = current.jump_session_id.as_deref() {
            if chain.iter().any(|s| s.id == id) {
                return Err(format!("跳板机循环引用 {}", current.name));
            }
            let gateway = sessions.iter().find(|s| s.id == id && s.protocol == Protocol::Ssh)
                .ok_or_else(|| format!("{} 的跳板机无效或不存在，请编辑会话重新选择 ({id})", current.name))?;
            chain.push(gateway);
            current = gateway;
        }
        Ok(chain)
    }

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
            term_type: String::new(),
            encoding: "UTF-8".to_string(),
            serial: SerialConfig::default(),
            local_shell: LocalShellConfig::default(),
            jump_session_id: None,
            local_forwards: Vec::new(),
            rdp: RdpConfig::default(),
            quick_cmd_group: None,
            input_overrides: SessionInputOverrides::default(),
            sort_order: 0,
            description: String::new(),
            updated_at: Utc::now(),
        }
    }

    pub fn new_sftp(
        name: impl Into<String>,
        host: impl Into<String>,
        port: u16,
        username: impl Into<String>,
    ) -> Self {
        let mut s = Self::new_ssh(name, host, if port == 0 { 22 } else { port }, username);
        s.protocol = Protocol::Sftp;
        s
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

    pub fn new_telnet(name: impl Into<String>, host: impl Into<String>, port: u16) -> Self {
        let mut s = Self::new_ssh(name, host, if port == 0 { 23 } else { port }, "");
        s.protocol = Protocol::Telnet;
        s
    }

    pub fn new_rlogin(
        name: impl Into<String>,
        host: impl Into<String>,
        port: u16,
        username: impl Into<String>,
    ) -> Self {
        let mut s = Self::new_ssh(name, host, if port == 0 { 513 } else { port }, username);
        s.protocol = Protocol::RLogin;
        s
    }

    pub fn new_rdp(
        name: impl Into<String>,
        host: impl Into<String>,
        port: u16,
        username: impl Into<String>,
    ) -> Self {
        let mut s = Self::new_ssh(name, host, if port == 0 { 3389 } else { port }, username);
        s.protocol = Protocol::Rdp;
        s
    }

    pub fn new_vnc(name: impl Into<String>, host: impl Into<String>, port: u16) -> Self {
        let mut s = Self::new_ssh(name, host, if port == 0 { 5900 } else { port }, "");
        s.protocol = Protocol::Vnc;
        s
    }

    pub fn new_web(name: impl Into<String>, url: impl Into<String>) -> Self {
        let mut s = Self::new_ssh(name, url, 0, "");
        s.protocol = Protocol::Web;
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
    #[serde(default)]
    pub color: String,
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
            color: String::new(),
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

/// UI display language (Task 6.1).
#[derive(Debug, Clone, Copy, PartialEq, Eq, Default, Serialize, Deserialize)]
#[serde(rename_all = "snake_case")]
pub enum AppLanguage {
    #[default]
    ZhCn,
    EnUs,
}

/// Persisted global application settings.
#[derive(Debug, Clone, PartialEq, Serialize, Deserialize)]
#[serde(default)]
pub struct AppSettings {
    pub theme: AppTheme,
    pub language: AppLanguage,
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
    pub left_sidebar_width: i32,
    pub right_sidebar_width: i32,
    pub sidebars_swapped: bool,
    pub ssh_keepalive_secs: u64,
    pub tab_min_width: u32,
    pub tab_max_width: u32,
    pub input: InputSettings,
    /// M16: Intranet update feed URL (empty -> falls back to sibling `update.json` or default feed).
    pub update_feed_url: String,
    /// M16: Version explicitly skipped by user ("Skip this version").
    pub skipped_update_version: String,
    /// M16: Automatically check for updates on startup when feed is reachable.
    pub auto_check_updates: bool,
}

impl Default for AppSettings {
    fn default() -> Self {
        Self {
            theme: AppTheme::Dark,
            language: AppLanguage::ZhCn,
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
            left_sidebar_width: 225,
            right_sidebar_width: 295,
            sidebars_swapped: false,
            ssh_keepalive_secs: 30,
            tab_min_width: 96,
            tab_max_width: 220,
            input: InputSettings::default(),
            update_feed_url: String::new(),
            skipped_update_version: String::new(),
            auto_check_updates: true,
        }
    }
}

/// Sanitized, secret-free pane descriptor persisted for workspace restart restoration (M13).
/// Never stores plaintext passwords, passphrases, command history, or replayable commands.
#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
pub struct RestorablePane {
    #[serde(default)]
    pub serial: Option<SerialConfig>,
    #[serde(default)]
    pub shell: Option<LocalShellKind>,
    #[serde(default)]
    pub working_dir: Option<String>,
    #[serde(default)]
    pub jump_session_id: Option<String>,
    pub session_id: Option<String>,
    pub protocol: Protocol,
    pub title: String,
    pub host: String,
    pub port: u16,
    pub username: String,
    pub term_type: String,
    pub encoding: String,
    pub sftp_only_tab: bool,
    pub quick_cmd_group: Option<String>,
}

/// Serializable split-pane layout tree for restart workspace restoration (M13).
#[derive(Debug, Clone, PartialEq, Serialize, Deserialize)]
pub enum RestorableSplitNode {
    Leaf(RestorablePane),
    Split {
        vertical: bool,
        ratio: f32,
        first: Box<RestorableSplitNode>,
        second: Box<RestorableSplitNode>,
    },
}

#[derive(Debug, Clone, PartialEq, Serialize, Deserialize)]
pub struct RestorableTab {
    pub root: RestorableSplitNode,
    pub focused_leaf_index: usize,
}

#[derive(Debug, Clone, Default, PartialEq, Serialize, Deserialize)]
pub struct WorkspaceSnapshot {
    pub tabs: Vec<RestorableTab>,
    pub active_tab: usize,
}

/// Recognized local shell variant parsed from quick-connect input.
#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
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

    // 3. Recognize explicit protocol URI schemes (`ssh://`, `telnet://`, `rlogin://`, `rdp://`, `http(s)://`)
    let mut proto = Protocol::Ssh;
    let mut default_port = 22u16;
    let mut default_user = "root";
    let mut stripped = trimmed;

    if let Some((scheme, rest)) = trimmed.split_once("://") {
        let sch = scheme.to_ascii_lowercase();
        match sch.as_str() {
            "ssh" => {
                stripped = rest;
            }
            "telnet" => {
                proto = Protocol::Telnet;
                default_port = 23;
                default_user = "";
                stripped = rest;
            }
            "rlogin" => {
                proto = Protocol::RLogin;
                default_port = 513;
                default_user = "root";
                stripped = rest;
            }
            "rdp" => {
                proto = Protocol::Rdp;
                default_port = 3389;
                default_user = "";
                stripped = rest;
            }
            "vnc" => {
                proto = Protocol::Vnc;
                default_port = 5900;
                default_user = "";
                stripped = rest;
            }
            "http" | "https" => {
                if rest.trim().is_empty() {
                    return Err("Web URL 不能为空".to_string());
                }
                return Ok(QuickConnectTarget {
                    protocol: Protocol::Web,
                    host: trimmed.to_string(),
                    port: 0,
                    username: String::new(),
                    local_kind: None,
                    serial_baud: None,
                });
            }
            _ => {
                return Err(format!(
                    "快速连接暂不支持 '{scheme}://' 协议（支持 ssh://、telnet://、rlogin://、rdp://、https://、COM 串口、cmd、pwsh、wsl:<发行版>）"
                ));
            }
        }
    }

    let (username, host_port) = match stripped.rsplit_once('@') {
        Some((u, hp)) => {
            let u = u.trim();
            if u.is_empty() {
                return Err("用户名不能为空".to_string());
            }
            (u.to_string(), hp.trim())
        }
        None => (default_user.to_string(), stripped),
    };

    if host_port.is_empty() {
        return Err("主机地址不能为空".to_string());
    }

    // Handle bracketed IPv6 like `[2001:db8::1]:2222`.
    let (host, port) = if let Some(rest) = host_port.strip_prefix('[') {
        let Some((ipv6, tail)) = rest.split_once(']') else {
            return Err("IPv6 地址缺少右括号 ']'".to_string());
        };
        let port = if tail.is_empty() {
            default_port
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
        (host_port.to_string(), default_port)
    } else {
        (host_port.to_string(), default_port)
    };

    if host.is_empty() || host.contains(char::is_whitespace) {
        return Err(format!("无效的主机地址: '{host}'"));
    }

    Ok(QuickConnectTarget {
        protocol: proto,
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

/// M14: Standalone SSH port-forwarding tunnel profile persisted independently of active terminal tabs.
#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
pub struct StandaloneTunnel {
    pub id: String,
    pub name: String,
    /// Stable ID of the SSH `SessionConfig` used as the tunnel gateway.
    pub session_id: String,
    pub local_host: String,
    pub local_port: u16,
    pub remote_host: String,
    pub remote_port: u16,
    /// Security guard matching C++ `allowOtherHostConnectToTunnel`: non-loopback binds
    /// (e.g. `0.0.0.0`) are rejected unless explicitly opted in.
    #[serde(default)]
    pub allow_lan: bool,
}

impl StandaloneTunnel {
    pub fn new(
        name: impl Into<String>,
        session_id: impl Into<String>,
        local_port: u16,
        remote_host: impl Into<String>,
        remote_port: u16,
    ) -> Self {
        Self {
            id: Uuid::new_v4().to_string(),
            name: name.into(),
            session_id: session_id.into(),
            local_host: "127.0.0.1".to_string(),
            local_port,
            remote_host: remote_host.into(),
            remote_port,
            allow_lan: false,
        }
    }

    pub fn is_loopback_bind(&self) -> bool {
        let h = self.local_host.trim();
        h.is_empty()
            || h.eq_ignore_ascii_case("localhost")
            || h == "::1"
            || h.starts_with("127.")
    }

    pub fn validate(&self) -> Result<(), String> {
        if self.name.trim().is_empty() {
            return Err("隧道名称不能为空".into());
        }
        if self.local_port == 0 {
            return Err("本地监听端口必须在 1~65535 之间".into());
        }
        if self.remote_host.trim().is_empty() || self.remote_port == 0 {
            return Err("远端目标主机和端口不能为空".into());
        }
        if !self.is_loopback_bind() && !self.allow_lan {
            return Err(format!(
                "安全限制：监听地址 '{}' 属于非本机环回地址，请先勾选允许局域网接入",
                self.local_host
            ));
        }
        Ok(())
    }

    pub fn to_rule(&self) -> SshTunnelRule {
        SshTunnelRule {
            local_host: if self.local_host.trim().is_empty() {
                "127.0.0.1".to_string()
            } else {
                self.local_host.trim().to_string()
            },
            local_port: self.local_port,
            remote_host: self.remote_host.trim().to_string(),
            remote_port: self.remote_port,
        }
    }
}

/// M14: Reusable multi-step automation playbook executed sequentially on the focused pane.
#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
pub struct PlaybookProfile {
    pub id: String,
    pub name: String,
    #[serde(default)]
    pub description: String,
    /// Multi-line steps (supports `@delay 500ms` / `@sleep 1s` and escape sequences).
    pub script: String,
}

impl PlaybookProfile {
    pub fn new(
        name: impl Into<String>,
        description: impl Into<String>,
        script: impl Into<String>,
    ) -> Self {
        Self {
            id: Uuid::new_v4().to_string(),
            name: name.into(),
            description: description.into(),
            script: script.into(),
        }
    }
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

        let tl = parse_quick_connect("telnet://10.0.0.5:2323").unwrap();
        assert_eq!(tl.protocol, Protocol::Telnet);
        assert_eq!(tl.host, "10.0.0.5");
        assert_eq!(tl.port, 2323);

        let rl = parse_quick_connect("rlogin://netops@10.0.0.6").unwrap();
        assert_eq!(rl.protocol, Protocol::RLogin);
        assert_eq!(rl.username, "netops");
        assert_eq!(rl.port, 513);

        let rdp = parse_quick_connect("rdp://Administrator@10.0.0.7").unwrap();
        assert_eq!(rdp.protocol, Protocol::Rdp);
        assert_eq!(rdp.port, 3389);

        let web = parse_quick_connect("https://10.0.0.8:8443/login").unwrap();
        assert_eq!(web.protocol, Protocol::Web);
        assert_eq!(web.host, "https://10.0.0.8:8443/login");

        // Invalid ports & truly unsupported URIs must return Err!
        assert!(parse_quick_connect_checked("root@10.0.0.1:0").is_err());
        assert!(parse_quick_connect_checked("root@10.0.0.1:99999").is_err());
        assert!(parse_quick_connect_checked("root@10.0.0.1:abc").is_err());
        assert!(parse_quick_connect_checked("ftp://example.com").is_err());
    }

    #[test]
    fn tunnel_rules_parse_and_roundtrip() {
        let rules = parse_tunnel_rules("127.0.0.1:8080->10.0.0.2:80, 9090:10.0.0.3:443").unwrap();
        assert_eq!(rules.len(), 2);
        assert_eq!(rules[0].local_port, 8080);
        assert_eq!(rules[0].remote_host, "10.0.0.2");
        assert_eq!(rules[0].remote_port, 80);
        assert_eq!(rules[1].local_host, "127.0.0.1");
        assert_eq!(rules[1].local_port, 9090);
        assert_eq!(rules[1].remote_port, 443);
        assert!(parse_tunnel_rules("bad:rule").is_err());
    }

    #[test]
    fn configured_route_cannot_degrade_to_direct() {
        let mut host = SessionConfig::new_ssh("target", "h", 22, "user");
        let mut gateway = SessionConfig::new_ssh("jump", "gw", 22, "user");
        host.jump_session_id = Some(gateway.id.clone());
        assert!(host.ssh_route(&[]).is_err());
        assert_eq!(host.ssh_route(&[gateway.clone()]).unwrap().len(), 2);
        gateway.protocol = Protocol::Telnet;
        assert!(host.ssh_route(&[gateway.clone()]).is_err());
        gateway.protocol = Protocol::Ssh;
        gateway.jump_session_id = Some(host.id.clone());
        assert!(host.ssh_route(&[gateway]).is_err());
    }

    #[test]
    fn term_type_normalization() {
        assert_eq!(normalize_term_type("VT100"), "vt100");
        assert_eq!(normalize_term_type("  "), "xterm-256color");
        assert_eq!(normalize_term_type("MyTerm"), "MyTerm");
        assert_eq!(normalize_term_type("bad term"), DEFAULT_TERM_TYPE);

        // M10.2: Inheritance vs explicit override vs protocol default
        let mut ssh = SessionConfig::new_ssh("s1", "10.0.0.1", 22, "ops");
        let telnet = SessionConfig::new_telnet("t1", "10.0.0.2", 23);
        assert!(ssh.inherits_global_term_type());
        assert_eq!(ssh.effective_term_type(""), "xterm-256color");
        assert_eq!(telnet.effective_term_type(""), "xterm");
        assert_eq!(ssh.effective_term_type("vt100"), "vt100");
        assert_eq!(telnet.effective_term_type("vt100"), "vt100");
        ssh.term_type = "vt220".to_string();
        assert!(!ssh.inherits_global_term_type());
        assert_eq!(ssh.effective_term_type("dumb"), "vt220");
        ssh.term_type.clear();
        assert_eq!(ssh.effective_term_type("dumb"), "dumb");
    }
}
