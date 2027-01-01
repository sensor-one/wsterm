//! SSH current-working-directory tracking via OSC 7 and prompt heuristics.

use regex::Regex;
use std::sync::OnceLock;

/// Per-session SSH directory tracking state.
#[derive(Debug, Clone, Default)]
pub struct SshPathState {
    pub osc7_cwd: Option<String>,
    pub current_cwd: Option<String>,
    pub previous_cwd: Option<String>,
}

pub struct SshPathResolver;

impl SshPathResolver {
    /// Parse an OSC 7 URI such as `file://hostname/home/user/my%20dir`.
    pub fn parse_osc7_uri(uri: &str) -> Option<String> {
        let rest = uri
            .trim()
            .strip_prefix("file://")
            .or_else(|| uri.trim().strip_prefix("FILE://"))?;
        let slash = rest.find('/')?;
        let raw_path = &rest[slash..];
        let decoded = percent_decode(raw_path);
        if decoded.starts_with('/') {
            Some(normalize_posix_path(&decoded))
        } else {
            None
        }
    }

    /// Update state from an OSC 7 report (highest authority).
    pub fn apply_osc7(state: &mut SshPathState, uri: &str) -> Option<String> {
        let path = Self::parse_osc7_uri(uri)?;
        if state.current_cwd.as_deref() != Some(path.as_str()) {
            state.previous_cwd = state.current_cwd.clone();
        }
        state.osc7_cwd = Some(path.clone());
        state.current_cwd = Some(path.clone());
        Some(path)
    }

    /// Extract a full POSIX path from common shell prompts (e.g. `user@host:/srv/app$`).
    pub fn extract_prompt_path(line: &str) -> Option<String> {
        static PROMPT_RE: OnceLock<Regex> = OnceLock::new();
        let re = PROMPT_RE.get_or_init(|| {
            Regex::new(r"^[A-Za-z0-9._-]+@[A-Za-z0-9._-]+:(~(?:/[^\s#$%>]*)?|/[^\s#$%>]*)\s*[#$%>]\s*$")
                .expect("valid prompt regex")
        });
        let trimmed = line.trim();
        let caps = re.captures(trimmed)?;
        let path = caps.get(1)?.as_str();
        Some(normalize_posix_path(path))
    }

    /// Apply a successfully executed `cd <arg>` command (only when no error followed).
    pub fn apply_cd(state: &mut SshPathState, arg: &str) -> Option<String> {
        let target = arg.trim().trim_matches(&['"', '\''][..]);
        let next = if target.is_empty() || target == "~" {
            "~".to_string()
        } else if target == "-" {
            state.previous_cwd.clone()?
        } else if target.starts_with('/') || target.starts_with("~/") {
            normalize_posix_path(target)
        } else {
            let base = state.current_cwd.as_deref().unwrap_or("~");
            normalize_posix_path(&format!("{}/{}", base.trim_end_matches('/'), target))
        };

        if state.current_cwd.as_deref() != Some(next.as_str()) {
            state.previous_cwd = state.current_cwd.clone();
        }
        state.current_cwd = Some(next.clone());
        Some(next)
    }

    /// Best known remote working directory for SFTP sync/locate.
    pub fn current_dir(state: &SshPathState) -> Option<&str> {
        state.osc7_cwd.as_deref().or(state.current_cwd.as_deref())
    }
}

pub fn normalize_posix_path(path: &str) -> String {
    let is_home = path == "~" || path.starts_with("~/");
    let is_abs = path.starts_with('/');
    let mut stack: Vec<&str> = Vec::new();
    for seg in path.split('/') {
        match seg {
            "" | "." => {}
            "~" if stack.is_empty() && is_home => stack.push("~"),
            ".." => {
                if let Some(&last) = stack.last() {
                    if last != "~" && last != ".." {
                        stack.pop();
                    }
                } else if !is_abs {
                    stack.push("..");
                }
            }
            other => stack.push(other),
        }
    }
    if is_abs {
        format!("/{}", stack.join("/"))
    } else if stack.is_empty() {
        ".".to_string()
    } else {
        stack.join("/")
    }
}

fn percent_decode(input: &str) -> String {
    let bytes = input.as_bytes();
    let mut out = Vec::with_capacity(bytes.len());
    let mut i = 0;
    while i < bytes.len() {
        if bytes[i] == b'%' && i + 2 < bytes.len() {
            if let Ok(hex) = std::str::from_utf8(&bytes[i + 1..i + 3]) {
                if let Ok(v) = u8::from_str_radix(hex, 16) {
                    out.push(v);
                    i += 3;
                    continue;
                }
            }
        }
        out.push(bytes[i]);
        i += 1;
    }
    String::from_utf8_lossy(&out).into_owned()
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn osc7_percent_decodes_spaces_and_utf8() {
        let p = SshPathResolver::parse_osc7_uri("file://myhost/home/dev/my%20dir/%E4%B8%AD%E6%96%87").unwrap();
        assert_eq!(p, "/home/dev/my dir/中文");
    }

    #[test]
    fn cd_minus_preserves_previous_dir() {
        let mut st = SshPathState::default();
        assert_eq!(SshPathResolver::apply_cd(&mut st, "/srv/one").as_deref(), Some("/srv/one"));
        assert_eq!(SshPathResolver::apply_cd(&mut st, "/srv/two").as_deref(), Some("/srv/two"));
        assert_eq!(SshPathResolver::apply_cd(&mut st, "-").as_deref(), Some("/srv/one"));
    }

    #[test]
    fn prompt_extract_ignores_shell_redirection() {
        assert_eq!(
            SshPathResolver::extract_prompt_path("ubuntu@host:/var/log$ ").as_deref(),
            Some("/var/log")
        );
        assert!(SshPathResolver::extract_prompt_path("ubuntu@host:~$ echo ok > notes.txt").is_none());
    }
}
