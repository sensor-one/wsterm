//! Lightweight monospace font setup; CJK glyphs are resolved on demand by
//! `eframe`'s built-in `system_fonts` provider without preloading 20+ MB font collections.

use egui::{FontData, FontDefinitions, FontFamily};
use std::path::Path;
use std::sync::Arc;

pub fn configure_fonts(ctx: &egui::Context) {
    let mut fonts = FontDefinitions::default();

    // Load a lightweight monospace font (~300-450 KB) for crisp terminal columns.
    let mono_candidates = [
        r"C:\Windows\Fonts\CascadiaMono.ttf",
        r"C:\Windows\Fonts\consola.ttf",
    ];
    for path in mono_candidates {
        if let Some(data) = load_font_file(path) {
            fonts.font_data.insert("fosterm_mono".to_owned(), Arc::new(data));
            fonts
                .families
                .entry(FontFamily::Monospace)
                .or_default()
                .insert(0, "fosterm_mono".to_owned());
            break;
        }
    }

    ctx.set_fonts(fonts);
}

fn load_font_file(path: &str) -> Option<FontData> {
    let p = Path::new(path);
    if !p.exists() {
        return None;
    }
    let bytes = std::fs::read(p).ok()?;
    Some(FontData::from_owned(bytes))
}
