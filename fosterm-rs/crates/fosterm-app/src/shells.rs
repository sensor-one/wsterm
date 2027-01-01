//! Windows local shell, WSL distribution, and serial port discovery (Task 1.3).

use fosterm_core::{LocalShellConfig, LocalShellKind, SessionConfig};
use std::path::PathBuf;
use std::process::Command;

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct DiscoveredShell {
    pub label: String,
    pub kind: LocalShellKind,
    pub program: String,
    pub args: Vec<String>,
}

/// Resolve a `LocalShellKind` into an actual executable and arguments on this machine,
/// returning a clear error if the requested shell or WSL distribution is missing.
pub fn resolve_local_shell(kind: &LocalShellKind) -> Result<LocalShellConfig, String> {
    match kind {
        LocalShellKind::PowerShell => Ok(LocalShellConfig {
            program: "powershell.exe".to_string(),
            args: Vec::new(),
            working_dir: None,
        }),
        LocalShellKind::Cmd => Ok(LocalShellConfig {
            program: "cmd.exe".to_string(),
            args: Vec::new(),
            working_dir: None,
        }),
        LocalShellKind::Pwsh => {
            if let Some(p) = find_on_path_or_candidates(
                "pwsh.exe",
                &[
                    r"C:\Program Files\PowerShell\7\pwsh.exe",
                    r"C:\Program Files\PowerShell\7-preview\pwsh.exe",
                ],
            ) {
                Ok(LocalShellConfig {
                    program: p,
                    args: Vec::new(),
                    working_dir: None,
                })
            } else {
                Err("未在本机找到 PowerShell 7 (pwsh.exe)，请确认已安装或改用 powershell".to_string())
            }
        }
        LocalShellKind::GitBash => {
            if let Some(p) = find_on_path_or_candidates(
                "bash.exe",
                &[
                    r"C:\Program Files\Git\bin\bash.exe",
                    r"C:\Program Files\Git\usr\bin\bash.exe",
                    r"C:\Program Files (x86)\Git\bin\bash.exe",
                ],
            ) {
                Ok(LocalShellConfig {
                    program: p,
                    args: vec!["--login".to_string(), "-i".to_string()],
                    working_dir: None,
                })
            } else {
                Err("未在本机找到 Git Bash (bash.exe)，请确认已安装 Git for Windows".to_string())
            }
        }
        LocalShellKind::Wsl(distro) => {
            let Some(wsl_exe) = find_on_path_or_candidates(
                "wsl.exe",
                &[r"C:\Windows\System32\wsl.exe"],
            ) else {
                return Err("未在本机找到 wsl.exe，请确认已启用 WSL".to_string());
            };
            if let Some(name) = distro {
                let installed = discover_wsl_distros();
                if !installed.is_empty()
                    && !installed.iter().any(|d| d.eq_ignore_ascii_case(name))
                {
                    return Err(format!(
                        "未找到 WSL 发行版 '{name}'（本机可用: {}）",
                        installed.join(", ")
                    ));
                }
                Ok(LocalShellConfig {
                    program: wsl_exe,
                    args: vec!["-d".to_string(), name.clone()],
                    working_dir: None,
                })
            } else {
                Ok(LocalShellConfig {
                    program: wsl_exe,
                    args: Vec::new(),
                    working_dir: None,
                })
            }
        }
    }
}

/// Build a ready-to-launch `SessionConfig` for a `LocalShellKind`.
pub fn build_local_shell_session(
    kind: &LocalShellKind,
    default_term: &str,
) -> Result<SessionConfig, String> {
    let cfg = resolve_local_shell(kind)?;
    let title = match kind {
        LocalShellKind::PowerShell => "PowerShell".to_string(),
        LocalShellKind::Pwsh => "PowerShell 7".to_string(),
        LocalShellKind::Cmd => "CMD".to_string(),
        LocalShellKind::GitBash => "Git Bash".to_string(),
        LocalShellKind::Wsl(None) => "WSL".to_string(),
        LocalShellKind::Wsl(Some(d)) => format!("WSL ({d})"),
    };
    let mut s = SessionConfig::new_local(title);
    s.local_shell = cfg;
    s.term_type = default_term.to_string();
    Ok(s)
}

/// Discover available local shells & installed WSL distros on this Windows host.
pub fn discover_available_shells() -> Vec<DiscoveredShell> {
    let mut out = vec![
        DiscoveredShell {
            label: "Windows PowerShell".into(),
            kind: LocalShellKind::PowerShell,
            program: "powershell.exe".into(),
            args: Vec::new(),
        },
        DiscoveredShell {
            label: "命令提示符 (CMD)".into(),
            kind: LocalShellKind::Cmd,
            program: "cmd.exe".into(),
            args: Vec::new(),
        },
    ];
    if let Ok(cfg) = resolve_local_shell(&LocalShellKind::Pwsh) {
        out.push(DiscoveredShell {
            label: "PowerShell 7 (pwsh)".into(),
            kind: LocalShellKind::Pwsh,
            program: cfg.program,
            args: cfg.args,
        });
    }
    if let Ok(cfg) = resolve_local_shell(&LocalShellKind::GitBash) {
        out.push(DiscoveredShell {
            label: "Git Bash".into(),
            kind: LocalShellKind::GitBash,
            program: cfg.program,
            args: cfg.args,
        });
    }
    for distro in discover_wsl_distros() {
        out.push(DiscoveredShell {
            label: format!("WSL: {distro}"),
            kind: LocalShellKind::Wsl(Some(distro.clone())),
            program: "wsl.exe".into(),
            args: vec!["-d".into(), distro],
        });
    }
    out
}

/// Enumerate installed WSL distribution names by parsing `wsl.exe -l -q` (UTF-16LE or UTF-8).
pub fn discover_wsl_distros() -> Vec<String> {
    #[cfg(windows)]
    {
        use std::os::windows::process::CommandExt;
        const CREATE_NO_WINDOW: u32 = 0x0800_0000;
        let Ok(out) = Command::new("wsl.exe")
            .args(["-l", "-q"])
            .creation_flags(CREATE_NO_WINDOW)
            .output()
        else {
            return Vec::new();
        };
        if !out.status.success() {
            return Vec::new();
        }
        parse_wsl_list_output(&out.stdout)
    }
    #[cfg(not(windows))]
    {
        Vec::new()
    }
}

/// Parse `wsl.exe -l -q` output (Windows outputs UTF-16LE with NUL bytes).
pub fn parse_wsl_list_output(raw: &[u8]) -> Vec<String> {
    let text = if raw.len() >= 2 && raw.contains(&0) {
        let mut units = Vec::with_capacity(raw.len() / 2);
        for chunk in raw.chunks_exact(2) {
            units.push(u16::from_le_bytes([chunk[0], chunk[1]]));
        }
        String::from_utf16_lossy(&units)
    } else {
        String::from_utf8_lossy(raw).into_owned()
    };
    text.lines()
        .map(|l| l.trim().trim_start_matches('\u{feff}').to_string())
        .filter(|l| !l.is_empty())
        .collect()
}

fn find_on_path_or_candidates(exe_name: &str, candidates: &[&str]) -> Option<String> {
    for &c in candidates {
        let p = PathBuf::from(c);
        if p.is_file() {
            return Some(c.to_string());
        }
    }
    if let Ok(path_var) = std::env::var("PATH") {
        for dir in std::env::split_paths(&path_var) {
            let full = dir.join(exe_name);
            if full.is_file() {
                return Some(full.display().to_string());
            }
        }
    }
    None
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn parses_utf16le_wsl_distro_list() {
        let mut raw = Vec::new();
        for ch in "\u{feff}Ubuntu-22.04\r\nDebian\r\n\r\n".encode_utf16() {
            raw.extend_from_slice(&ch.to_le_bytes());
        }
        assert_eq!(
            parse_wsl_list_output(&raw),
            vec!["Ubuntu-22.04".to_string(), "Debian".to_string()]
        );
    }

    #[test]
    fn resolves_cmd_and_powershell_distinctly() {
        let cmd = resolve_local_shell(&LocalShellKind::Cmd).unwrap();
        assert_eq!(cmd.program, "cmd.exe");
        let ps = resolve_local_shell(&LocalShellKind::PowerShell).unwrap();
        assert_eq!(ps.program, "powershell.exe");
    }
}
