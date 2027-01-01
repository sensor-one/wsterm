//! Visual themes (Dark, Obsidian, Light) aligned with modern terminal workstations.

use egui::{Color32, Stroke, Visuals};
use fosterm_core::AppTheme;

pub fn apply_theme(ctx: &egui::Context, theme: AppTheme) {
    let mut visuals = match theme {
        AppTheme::Light => Visuals::light(),
        AppTheme::Dark => {
            let mut v = Visuals::dark();
            v.panel_fill = Color32::from_rgb(37, 37, 38);
            v.window_fill = Color32::from_rgb(37, 37, 38);
            v.extreme_bg_color = Color32::from_rgb(30, 30, 30);
            v.faint_bg_color = Color32::from_rgb(45, 45, 48);
            v.selection.bg_fill = Color32::from_rgb(9, 71, 113);
            v.selection.stroke = Stroke::new(1.0, Color32::from_rgb(0, 122, 204));
            v.widgets.noninteractive.bg_stroke = Stroke::new(1.0, Color32::from_rgb(60, 60, 64));
            v.widgets.inactive.bg_fill = Color32::from_rgb(45, 45, 48);
            v.widgets.hovered.bg_fill = Color32::from_rgb(58, 61, 65);
            v.widgets.active.bg_fill = Color32::from_rgb(0, 122, 204);
            v
        }
        AppTheme::Obsidian => {
            let mut v = Visuals::dark();
            v.panel_fill = Color32::from_rgb(19, 23, 32);
            v.window_fill = Color32::from_rgb(19, 23, 32);
            v.extreme_bg_color = Color32::from_rgb(12, 16, 24);
            v.faint_bg_color = Color32::from_rgb(26, 32, 46);
            v.selection.bg_fill = Color32::from_rgb(29, 59, 98);
            v.selection.stroke = Stroke::new(1.0, Color32::from_rgb(47, 129, 247));
            v.widgets.noninteractive.bg_stroke = Stroke::new(1.0, Color32::from_rgb(46, 55, 74));
            v.widgets.inactive.bg_fill = Color32::from_rgb(26, 32, 46);
            v.widgets.hovered.bg_fill = Color32::from_rgb(38, 47, 66);
            v.widgets.active.bg_fill = Color32::from_rgb(47, 129, 247);
            v
        }
    };
    visuals.window_stroke = Stroke::new(1.0, Color32::from_rgb(69, 69, 74));
    ctx.set_visuals(visuals);
}

pub fn dock_style(ui: &egui::Ui, theme: AppTheme) -> egui_dock::Style {
    let mut style = egui_dock::Style::from_egui(ui.style().as_ref());
    match theme {
        AppTheme::Dark => {
            style.tab_bar.bg_fill = Color32::from_rgb(24, 24, 26);
            style.tab.active.bg_fill = Color32::from_rgb(30, 30, 30);
            style.tab.inactive.bg_fill = Color32::from_rgb(43, 45, 49);
            style.tab.tab_body.bg_fill = Color32::from_rgb(30, 30, 30);
        }
        AppTheme::Obsidian => {
            style.tab_bar.bg_fill = Color32::from_rgb(14, 17, 24);
            style.tab.active.bg_fill = Color32::from_rgb(12, 16, 24);
            style.tab.inactive.bg_fill = Color32::from_rgb(24, 30, 42);
            style.tab.tab_body.bg_fill = Color32::from_rgb(12, 16, 24);
        }
        AppTheme::Light => {}
    }
    style
}
