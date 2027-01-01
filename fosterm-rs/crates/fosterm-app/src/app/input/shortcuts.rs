//! Main-loop accelerators. Only the focused shell or main window owns these keys.
use crate::app::*;
use windows_sys::Win32::UI::Input::KeyboardAndMouse::{
    GetKeyState, VK_CONTROL, VK_F1, VK_MENU, VK_OEM_MINUS, VK_OEM_PLUS, VK_SHIFT, VK_TAB,
};
use windows_sys::Win32::UI::WindowsAndMessaging::{MSG, WM_KEYDOWN, WM_KEYUP};

const DEFAULTS: [(&str, &str); 10] = [
    ("next", "Ctrl+Tab"),
    ("previous", "Ctrl+Shift+Tab"),
    ("new", "Ctrl+Shift+T"),
    ("close", "Ctrl+Shift+W"),
    ("find", "Ctrl+Shift+F"),
    ("fullscreen", "F11"),
    ("zoom_in", "Ctrl+="),
    ("zoom_out", "Ctrl+-"),
    ("zoom_reset", "Ctrl+0"),
    ("broadcast", "Ctrl+Shift+B"),
];

#[derive(PartialEq, Eq)]
struct Chord(u16, bool, bool);

fn parse(key: &str) -> Option<Chord> {
    let key = key.to_ascii_uppercase();
    let ctrl = key.starts_with("CTRL+");
    let rest = key.strip_prefix("CTRL+").unwrap_or(&key);
    let shift = rest.starts_with("SHIFT+");
    let base = rest.strip_prefix("SHIFT+").unwrap_or(rest);
    let vk = match base {
        "TAB" if ctrl => VK_TAB,
        "=" if ctrl => VK_OEM_PLUS,
        "-" if ctrl => VK_OEM_MINUS,
        k if ctrl && k.len() == 1 && k.as_bytes()[0].is_ascii_alphanumeric() => {
            k.as_bytes()[0] as u16
        }
        k => {
            VK_F1
                + k.strip_prefix('F')?
                    .parse::<u16>()
                    .ok()
                    .filter(|n| (1..=12).contains(n))?
                - 1
        }
    };
    Some(Chord(vk, ctrl, shift))
}

pub(in crate::app) struct Bindings(Vec<(Option<Chord>, String)>);

impl Bindings {
    fn from_config(text: &str) -> Result<Self, String> {
        let mut values = DEFAULTS.map(|(_, key)| key.to_string());
        for line in text
            .lines()
            .map(str::trim)
            .filter(|s| !s.is_empty() && !s.starts_with('#'))
        {
            let (name, key) = line.split_once('=').ok_or_else(|| line.to_string())?;
            let index = DEFAULTS
                .iter()
                .position(|(n, _)| *n == name.trim())
                .ok_or_else(|| name.to_string())?;
            values[index] = key.trim().to_string();
        }
        let mut entries = Vec::new();
        for key in values {
            let chord = if key.is_empty() {
                None
            } else {
                Some(parse(&key).ok_or_else(|| key.clone())?)
            };
            if chord.is_some() && entries.iter().any(|(c, _)| c == &chord) {
                return Err(format!("快捷键冲突 {key}"));
            }
            entries.push((chord, key));
        }
        Ok(Self(entries))
    }

    pub(in crate::app) fn load(toast: &mut String) -> Self {
        let path = Storage::default_data_dir().join("shortcuts.conf");
        let config = match std::fs::read_to_string(path) {
            Ok(s) => Ok(s),
            Err(e) if e.kind() == std::io::ErrorKind::NotFound => Ok(String::new()),
            Err(e) => Err(e.to_string()),
        };
        config
            .and_then(|s| Self::from_config(&s))
            .unwrap_or_else(|e| {
                *toast = format!("shortcuts.conf 无效，已禁用外层快捷键 ({e})");
                Self(DEFAULTS.iter().map(|_| (None, String::new())).collect())
            })
    }

    pub(in crate::app) fn label(&self, code: usize, label: &str) -> String {
        let key = &self.0[code - 1].1;
        if key.is_empty() {
            label.into()
        } else {
            format!("{label}\t{key}")
        }
    }

    fn action(
        &self,
        chord: Chord,
        modes: Option<fosterm_term::TerminalModeSnapshot>,
    ) -> Option<usize> {
        if modes
            .is_some_and(|m| m.is_tui_active() || m.kitty_flags != 0 || m.modify_other_keys != 0)
        {
            return None;
        }
        self.0
            .iter()
            .position(|(c, _)| c.as_ref() == Some(&chord))
            .map(|i| i + 1)
    }
}

#[derive(Default)]
pub(crate) struct KeyFilter(std::collections::HashSet<u16>);
impl KeyFilter {
    pub(crate) fn consume(&mut self, hwnd: HWND, msg: &MSG) -> bool {
        let vk = msg.wParam as u16;
        if msg.message == WM_KEYUP {
            return self.0.remove(&vk);
        }
        if msg.message != WM_KEYDOWN {
            return false;
        }
        if msg.lParam & (1 << 30) != 0 {
            return self.0.contains(&vk);
        }
        self.0.remove(&vk);
        let down = |key: u16| unsafe { GetKeyState(key as i32) < 0 };
        if down(VK_MENU) {
            return false;
        }
        // Called by the outer pump before dispatch. Drop the app borrow before SendMessage.
        let Some(app) =
            (unsafe { (GetWindowLongPtrW(hwnd, GWLP_USERDATA) as *const MainApp).as_ref() })
        else {
            return false;
        };
        let modes = if let Some(pane) = app.active_pane_ref() {
            if msg.hwnd != pane.canvas_hwnd {
                return false;
            }
            Some(pane.engine.mode_snapshot())
        } else if msg.hwnd == hwnd {
            None
        } else {
            return false;
        };
        let Some(code) = app
            .bindings
            .action(Chord(vk, down(VK_CONTROL), down(VK_SHIFT)), modes)
        else {
            return false;
        };
        self.0.insert(vk);
        unsafe {
            SendMessageW(hwnd, WM_APP_SHORTCUT, code, 0);
        }
        true
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn shell_accelerators_yield_to_terminal_and_can_be_rebound() {
        let bindings = Bindings::from_config("close=Ctrl+Shift+Q\nfullscreen=").unwrap();
        assert!(Bindings::from_config("close=Ctrl+Shift+T").is_err());
        let mut term = TerminalEngine::new(80, 24, 100);
        assert_eq!(bindings.action(parse("Ctrl+Shift+W").unwrap(), None), None);
        assert_eq!(bindings.action(parse("F11").unwrap(), None), None);
        assert_eq!(
            bindings.action(parse("Ctrl+Shift+Q").unwrap(), Some(term.mode_snapshot())),
            Some(4)
        );
        term.feed(b"\x1b[?1049h");
        assert_eq!(
            bindings.action(parse("Ctrl+Shift+Q").unwrap(), Some(term.mode_snapshot())),
            None
        );
    }
}

impl MainApp {
    pub(in crate::app) fn handle_shortcut(&mut self, code: usize) {
        match code {
            1 => {
                // Ctrl+Tab -> next tab
                if self.workspaces.len() > 1 {
                    let next = (self.active_tab + 1) % self.workspaces.len();
                    self.activate_tab(next);
                }
            }
            2 => {
                // Ctrl+Shift+Tab -> previous tab
                if self.workspaces.len() > 1 {
                    let prev = (self.active_tab + self.workspaces.len() - 1) % self.workspaces.len();
                    self.activate_tab(prev);
                }
            }
            3 => {
                // Ctrl+Shift+T -> new local terminal
                let s = SessionConfig::new_local("PowerShell");
                self.open_session(&s, None);
            }
            4 => {
                // Ctrl+Shift+W -> close focused split pane or active tab
                let _ = self.close_focused_pane();
            }
            5 => {
                // Ctrl+Shift+F -> toggle Find bar
                let show = !self.find_bar_visible;
                self.toggle_find_bar(show);
            }
            6 => self.toggle_fullscreen(),
            7 => self.adjust_font_zoom(1),
            8 => self.adjust_font_zoom(-1),
            9 => self.adjust_font_zoom(0),
            10 => {
                // Ctrl+Shift+B -> toggle Command Input & Broadcast panel
                let show = !self.show_broadcast_bar;
                self.toggle_broadcast_bar(show);
            }
            _ => {}
        }
    }
}
