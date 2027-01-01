//! Terminal input preferences, TUI right-click policies, and per-session override resolution.

use serde::{Deserialize, Serialize};

/// Right-click behavior when a terminal application has enabled mouse tracking (TUI mode).
#[derive(Debug, Clone, Copy, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "snake_case")]
pub enum TuiRightClickMode {
    /// Right-click pastes immediately; middle-click & Alt+Right-click send app right-click (button 2).
    PasteMiddleMenu,
    /// Right-click passes straight through to the TUI app (button 2); middle-click pastes.
    AppPassthrough,
    /// Single right-click pastes after ~220ms; double right-click cancels paste and sends app right-click.
    SinglePasteDoubleApp,
}

impl Default for TuiRightClickMode {
    fn default() -> Self {
        Self::PasteMiddleMenu
    }
}

impl TuiRightClickMode {
    pub fn as_str(&self) -> &'static str {
        match self {
            Self::PasteMiddleMenu => "paste_middle_menu",
            Self::AppPassthrough => "app_passthrough",
            Self::SinglePasteDoubleApp => "single_paste_double_app",
        }
    }

    pub fn from_index(idx: usize) -> Self {
        match idx {
            1 => Self::AppPassthrough,
            2 => Self::SinglePasteDoubleApp,
            _ => Self::PasteMiddleMenu,
        }
    }

    pub fn to_index(self) -> usize {
        match self {
            Self::PasteMiddleMenu => 0,
            Self::AppPassthrough => 1,
            Self::SinglePasteDoubleApp => 2,
        }
    }
}

/// Global terminal input behavior settings (stored inside `AppSettings`).
#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
#[serde(default)]
pub struct InputSettings {
    /// Default right-click policy when TUI mouse tracking is active.
    pub tui_right_click_mode: TuiRightClickMode,
    /// If true, Ctrl+V pastes clipboard even inside TUI apps; if false (Herdr priority),
    /// Ctrl+V is forwarded to the terminal and Ctrl+Shift+V / Shift+Insert paste locally.
    pub ctrl_v_paste_in_tui: bool,
    /// Allow OSC 52 clipboard write sequences from remote apps (read `?` is always blocked).
    pub allow_osc52_write: bool,
    /// Maximum decoded byte size accepted for a single OSC 52 write (default 128 KiB).
    pub osc52_max_bytes: usize,
    /// Translate mouse wheel to Up/Down arrows on alt-screen when app mouse tracking is off
    /// and DEC 1007 (`ALTERNATE_SCROLL`) is enabled.
    pub alternate_scroll: bool,
    /// Delay in milliseconds for `SinglePasteDoubleApp` before single-click paste fires.
    pub right_click_double_delay_ms: u64,
}

impl Default for InputSettings {
    fn default() -> Self {
        Self {
            tui_right_click_mode: TuiRightClickMode::PasteMiddleMenu,
            ctrl_v_paste_in_tui: false,
            allow_osc52_write: true,
            osc52_max_bytes: 128 * 1024,
            alternate_scroll: true,
            right_click_double_delay_ms: 220,
        }
    }
}

impl InputSettings {
    /// Convenience preset optimized for Herdr / tmux / Neovim workflows.
    pub fn herdr_priority() -> Self {
        Self {
            tui_right_click_mode: TuiRightClickMode::AppPassthrough,
            ctrl_v_paste_in_tui: false,
            allow_osc52_write: true,
            osc52_max_bytes: 128 * 1024,
            alternate_scroll: true,
            right_click_double_delay_ms: 220,
        }
    }
}

/// Optional per-session input overrides (`None` = inherit global `AppSettings::input`).
#[derive(Debug, Clone, Default, PartialEq, Eq, Serialize, Deserialize)]
#[serde(default)]
pub struct SessionInputOverrides {
    pub tui_right_click_mode: Option<TuiRightClickMode>,
    pub ctrl_v_paste_in_tui: Option<bool>,
    pub allow_osc52_write: Option<bool>,
}

/// Resolve effective input settings for a pane without mutating global or session defaults.
pub fn resolve_effective_input_settings(
    global: &InputSettings,
    overrides: &SessionInputOverrides,
) -> InputSettings {
    InputSettings {
        tui_right_click_mode: overrides
            .tui_right_click_mode
            .unwrap_or(global.tui_right_click_mode),
        ctrl_v_paste_in_tui: overrides
            .ctrl_v_paste_in_tui
            .unwrap_or(global.ctrl_v_paste_in_tui),
        allow_osc52_write: overrides
            .allow_osc52_write
            .unwrap_or(global.allow_osc52_write),
        osc52_max_bytes: global.osc52_max_bytes,
        alternate_scroll: global.alternate_scroll,
        right_click_double_delay_ms: global.right_click_double_delay_ms,
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn inherit_does_not_freeze_global_default() {
        let mut global = InputSettings::default();
        let overrides = SessionInputOverrides::default();

        assert_eq!(
            resolve_effective_input_settings(&global, &overrides).tui_right_click_mode,
            TuiRightClickMode::PasteMiddleMenu
        );

        global.tui_right_click_mode = TuiRightClickMode::AppPassthrough;
        assert_eq!(
            resolve_effective_input_settings(&global, &overrides).tui_right_click_mode,
            TuiRightClickMode::AppPassthrough
        );
    }

    #[test]
    fn session_override_wins_over_global() {
        let global = InputSettings::default();
        let overrides = SessionInputOverrides {
            tui_right_click_mode: Some(TuiRightClickMode::SinglePasteDoubleApp),
            ctrl_v_paste_in_tui: Some(true),
            allow_osc52_write: Some(false),
        };
        let eff = resolve_effective_input_settings(&global, &overrides);
        assert_eq!(eff.tui_right_click_mode, TuiRightClickMode::SinglePasteDoubleApp);
        assert!(eff.ctrl_v_paste_in_tui);
        assert!(!eff.allow_osc52_write);
    }
}
