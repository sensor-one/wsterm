//! GPU-accelerated terminal canvas widget rendered on `egui::Painter`.
//!
//! Handles dynamic PTY resizing, keyboard/special-key encoding (with DECCKM),
//! Windows Chinese IME commits, bracketed paste, scrollback, and output highlighting.

use egui::{
    Align2, Color32, Event, FontId, ImeEvent, Key, Modifiers, Pos2, Rect, Sense, Stroke, Vec2,
};
use fosterm_term::{TerminalEngine, DEFAULT_BG};

pub struct TerminalUiAction {
    pub bytes_to_send: Vec<u8>,
    pub resized: Option<(u16, u16)>,
    pub submitted_command: Option<String>,
}

/// Render the terminal surface inside `ui`, process keyboard/mouse/IME events,
/// and return any bytes to forward to the underlying transport.
pub fn show_terminal_canvas(
    ui: &mut egui::Ui,
    engine: &mut TerminalEngine,
    font_size: f32,
    highlight_enabled: bool,
    focused: bool,
    input_line_buf: &mut String,
) -> TerminalUiAction {
    let mut action = TerminalUiAction {
        bytes_to_send: Vec::new(),
        resized: None,
        submitted_command: None,
    };

    let avail = ui.available_size().max(Vec2::new(160.0, 80.0));
    let (rect, response) = ui.allocate_exact_size(avail, Sense::click_and_drag());

    if response.clicked() {
        ui.memory_mut(|m| m.request_focus(response.id));
    }
    let has_focus = focused || response.has_focus();

    let font_id = FontId::monospace(font_size.clamp(9.0, 32.0));
    let (cell_w, cell_h) = ui.fonts_mut(|f| {
        let w = f.glyph_width(&font_id, 'W').max(font_size * 0.55);
        let h = f.row_height(&font_id).max(font_size * 1.2);
        (w, h)
    });

    let pad = 6.0;
    let inner = rect.shrink(pad);
    let target_cols = ((inner.width() / cell_w).floor() as usize).max(2);
    let target_rows = ((inner.height() / cell_h).floor() as usize).max(1);

    if target_cols != engine.cols() || target_rows != engine.rows() {
        engine.resize(target_cols, target_rows);
        action.resized = Some((target_cols as u16, target_rows as u16));
    }

    // Handle mouse wheel scrollback when hovering terminal.
    if response.hovered() {
        let scroll_y = ui.input(|i| i.smooth_scroll_delta.y);
        if scroll_y.abs() > 1.0 {
            let lines = (scroll_y / cell_h).round() as i32;
            if lines != 0 {
                engine.scroll_display(lines);
            }
        }
    }

    // Handle keyboard, paste, copy, and IME events when focused.
    if has_focus {
        let app_cursor = engine.is_app_cursor();
        let bracketed = engine.is_bracketed_paste();
        let events = ui.input(|i| i.events.clone());

        for ev in events {
            match ev {
                Event::Text(text) => {
                    if !text.is_empty() {
                        engine.scroll_to_bottom();
                        input_line_buf.push_str(&text);
                        action.bytes_to_send.extend_from_slice(text.as_bytes());
                    }
                }
                Event::Ime(ImeEvent::Commit(text)) => {
                    if !text.is_empty() {
                        engine.scroll_to_bottom();
                        input_line_buf.push_str(&text);
                        action.bytes_to_send.extend_from_slice(text.as_bytes());
                    }
                }
                Event::Paste(text) => {
                    if !text.is_empty() {
                        engine.scroll_to_bottom();
                        let sanitized = text.replace("\x1b[201~", "");
                        if bracketed {
                            action.bytes_to_send.extend_from_slice(b"\x1b[200~");
                            action.bytes_to_send.extend_from_slice(sanitized.as_bytes());
                            action.bytes_to_send.extend_from_slice(b"\x1b[201~");
                        } else {
                            action.bytes_to_send.extend_from_slice(sanitized.as_bytes());
                        }
                    }
                }
                Event::Copy => {
                    if let Ok(mut cb) = arboard::Clipboard::new() {
                        let _ = cb.set_text(engine.visible_text());
                    }
                }
                Event::Key {
                    key,
                    pressed: true,
                    modifiers,
                    ..
                } => {
                    // Ctrl+Shift+C copy, Ctrl+Shift+V paste.
                    if modifiers.ctrl && modifiers.shift && key == Key::C {
                        if let Ok(mut cb) = arboard::Clipboard::new() {
                            let _ = cb.set_text(engine.visible_text());
                        }
                        continue;
                    }
                    if modifiers.ctrl && modifiers.shift && key == Key::V {
                        if let Ok(mut cb) = arboard::Clipboard::new() {
                            if let Ok(text) = cb.get_text() {
                                engine.scroll_to_bottom();
                                let sanitized = text.replace("\x1b[201~", "");
                                if bracketed {
                                    action.bytes_to_send.extend_from_slice(b"\x1b[200~");
                                    action.bytes_to_send.extend_from_slice(sanitized.as_bytes());
                                    action.bytes_to_send.extend_from_slice(b"\x1b[201~");
                                } else {
                                    action.bytes_to_send.extend_from_slice(sanitized.as_bytes());
                                }
                            }
                        }
                        continue;
                    }

                    if let Some(seq) = encode_key(key, modifiers, app_cursor) {
                        engine.scroll_to_bottom();
                        if key == Key::Enter {
                            let cmd = input_line_buf.trim().to_string();
                            input_line_buf.clear();
                            if !cmd.is_empty() {
                                action.submitted_command = Some(cmd);
                            }
                        } else if key == Key::Backspace {
                            input_line_buf.pop();
                        } else if modifiers.ctrl && key == Key::C {
                            input_line_buf.clear();
                        }
                        action.bytes_to_send.extend_from_slice(&seq);
                    }
                }
                _ => {}
            }
        }
    }

    // Paint terminal background & visible grid cells.
    let painter = ui.painter_at(rect);
    let default_bg = Color32::from_rgb(DEFAULT_BG[0], DEFAULT_BG[1], DEFAULT_BG[2]);
    painter.rect_filled(rect, 0.0, default_bg);

    let snap = engine.snapshot(highlight_enabled);

    for (r, row) in snap.cells.iter().enumerate() {
        let y = inner.top() + r as f32 * cell_h;
        for (c, cell) in row.iter().enumerate() {
            if cell.wide_spacer {
                continue;
            }
            let x = inner.left() + c as f32 * cell_w;
            let width_mult = if cell.wide { 2.0 } else { 1.0 };
            let cell_rect = Rect::from_min_size(Pos2::new(x, y), Vec2::new(cell_w * width_mult, cell_h));

            let bg = Color32::from_rgb(cell.bg[0], cell.bg[1], cell.bg[2]);
            if bg != default_bg {
                painter.rect_filled(cell_rect, 0.0, bg);
            }

            if cell.c != ' ' && cell.c != '\0' {
                let mut fg = Color32::from_rgb(cell.fg[0], cell.fg[1], cell.fg[2]);
                if cell.dim {
                    fg = fg.linear_multiply(0.65);
                }
                let mut buf = [0u8; 4];
                let glyph = cell.c.encode_utf8(&mut buf);
                painter.text(
                    Pos2::new(x, y),
                    Align2::LEFT_TOP,
                    glyph,
                    font_id.clone(),
                    fg,
                );
                if cell.underline {
                    let uy = y + cell_h - 1.5;
                    painter.line_segment(
                        [Pos2::new(x, uy), Pos2::new(x + cell_w * width_mult, uy)],
                        Stroke::new(1.0, fg),
                    );
                }
            }
        }
    }

    // Draw cursor.
    if snap.cursor_visible {
        let cx = inner.left() + snap.cursor_col as f32 * cell_w;
        let cy = inner.top() + snap.cursor_row as f32 * cell_h;
        let cursor_rect = Rect::from_min_size(Pos2::new(cx, cy), Vec2::new(cell_w, cell_h));
        if has_focus {
            painter.rect_filled(
                cursor_rect,
                0.0,
                Color32::from_rgba_unmultiplied(212, 212, 212, 160),
            );
        } else {
            painter.rect_stroke(
                cursor_rect,
                0.0,
                Stroke::new(1.0, Color32::from_rgb(160, 160, 160)),
                egui::StrokeKind::Inside,
            );
        }
    }

    // Scrollback indicator pill when viewing history.
    if snap.display_offset > 0 {
        let badge_pos = Pos2::new(rect.right() - 10.0, rect.top() + 8.0);
        painter.text(
            badge_pos,
            Align2::RIGHT_TOP,
            format!("Scrollback +{}", snap.display_offset),
            FontId::proportional(11.0),
            Color32::from_rgb(229, 192, 123),
        );
    }

    action
}

fn encode_key(key: Key, mods: Modifiers, app_cursor: bool) -> Option<Vec<u8>> {
    if mods.ctrl && !mods.alt && !mods.shift {
        let ctrl_byte = match key {
            Key::A => Some(0x01),
            Key::B => Some(0x02),
            Key::C => Some(0x03),
            Key::D => Some(0x04),
            Key::E => Some(0x05),
            Key::F => Some(0x06),
            Key::G => Some(0x07),
            Key::H => Some(0x08),
            Key::I => Some(0x09),
            Key::J => Some(0x0A),
            Key::K => Some(0x0B),
            Key::L => Some(0x0C),
            Key::M => Some(0x0D),
            Key::N => Some(0x0E),
            Key::O => Some(0x0F),
            Key::P => Some(0x10),
            Key::Q => Some(0x11),
            Key::R => Some(0x12),
            Key::S => Some(0x13),
            Key::T => Some(0x14),
            Key::U => Some(0x15),
            Key::V => Some(0x16),
            Key::W => Some(0x17),
            Key::X => Some(0x18),
            Key::Y => Some(0x19),
            Key::Z => Some(0x1A),
            Key::OpenBracket => Some(0x1B),
            Key::Backslash => Some(0x1C),
            Key::CloseBracket => Some(0x1D),
            _ => None,
        };
        if let Some(b) = ctrl_byte {
            return Some(vec![b]);
        }
    }

    let bytes: &[u8] = match key {
        Key::Enter => b"\r",
        Key::Backspace => b"\x7f",
        Key::Tab => b"\t",
        Key::Escape => b"\x1b",
        Key::ArrowUp => if app_cursor { b"\x1bOA" } else { b"\x1b[A" },
        Key::ArrowDown => if app_cursor { b"\x1bOB" } else { b"\x1b[B" },
        Key::ArrowRight => if app_cursor { b"\x1bOC" } else { b"\x1b[C" },
        Key::ArrowLeft => if app_cursor { b"\x1bOD" } else { b"\x1b[D" },
        Key::Home => if app_cursor { b"\x1bOH" } else { b"\x1b[H" },
        Key::End => if app_cursor { b"\x1bOF" } else { b"\x1b[F" },
        Key::Insert => b"\x1b[2~",
        Key::Delete => b"\x1b[3~",
        Key::PageUp => b"\x1b[5~",
        Key::PageDown => b"\x1b[6~",
        Key::F1 => b"\x1bOP",
        Key::F2 => b"\x1bOQ",
        Key::F3 => b"\x1bOR",
        Key::F4 => b"\x1bOS",
        Key::F5 => b"\x1b[15~",
        Key::F6 => b"\x1b[17~",
        Key::F7 => b"\x1b[18~",
        Key::F8 => b"\x1b[19~",
        Key::F9 => b"\x1b[20~",
        Key::F10 => b"\x1b[21~",
        Key::F11 => b"\x1b[23~",
        Key::F12 => b"\x1b[24~",
        _ => return None,
    };
    Some(bytes.to_vec())
}
