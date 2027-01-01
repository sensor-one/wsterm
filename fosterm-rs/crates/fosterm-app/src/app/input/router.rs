use crate::app::*;

impl MainApp {
    pub(in crate::app) fn handle_canvas_event(&mut self, pane_id: PaneId, ev: &CanvasEvent) {
        // Clicking / focusing / typing inside any split pane switches focus to that pane first!
        let should_focus = match ev {
            CanvasEvent::FocusChanged(true)
            | CanvasEvent::Key(_)
            | CanvasEvent::Utf16Char { .. } => true,
            CanvasEvent::Mouse(m) => matches!(
                m.action,
                fosterm_term::MouseAction::Down(_) | fosterm_term::MouseAction::DoubleClick(_)
            ),
            _ => false,
        };
        if matches!(ev, CanvasEvent::Key(_) | CanvasEvent::Utf16Char { .. } | CanvasEvent::Mouse(_))
            && !self.is_pane_visible(pane_id) {
            return;
        }
        if should_focus && self.is_pane_visible(pane_id) && self.active_pane_id() != Some(pane_id) {
            if self.floating.contains_key(&pane_id) {
                if let Some(tab) = self.workspace_index_of_pane(pane_id) {
                    if tab != self.active_tab {
                        self.workspaces[tab].focused_pane = pane_id;
                        self.activate_tab(tab);
                    }
                }
            }
            self.focus_split_pane(pane_id);
        }

        match ev {
            CanvasEvent::Resize { cols, rows, cell_w, cell_h } => {
                if let Some(pane) = self.pane_by_id_mut(pane_id) {
                    pane.engine.set_cell_metrics(*cell_w, *cell_h);
                    pane.resize_pty_if_changed(*cols, *rows);
                }
                self.sync_pane_snapshot(pane_id);
                if self.active_pane_id() == Some(pane_id) {
                    self.update_status_bar();
                }
            }
            CanvasEvent::FocusChanged(focused) => {
                if !*focused {
                    self.hide_autocomplete();
                }
                if let Some(pane) = self.pane_by_id_mut(pane_id) {
                    let modes = pane.engine.mode_snapshot();
                    if let Some(bytes) = pane.input.on_focus_change(*focused, &modes) {
                        pane.send_bytes(bytes);
                    }
                }
            }
            CanvasEvent::Zoom(step) => {
                self.adjust_font_zoom(*step);
            }
            CanvasEvent::CaptureLost => {
                if self.pending_paste_timer.as_ref().is_some_and(|p| p.target.pane_id == pane_id) {
                    self.cancel_right_click_paste_timer();
                }
                if let Some(pane) = self.pane_by_id_mut(pane_id) {
                    let modes = pane.engine.mode_snapshot();
                    if let Some(rel) = pane
                        .input
                        .mouse
                        .cancel_gestures(modes.mouse_tracking != fosterm_term::MouseTrackingMode::None)
                    {
                        pane.send_user_bytes(rel);
                    }
                }
            }
            CanvasEvent::Key(key_ev) => {
                // Autocomplete navigation/acceptance when popup is visible (non-TUI only).
                if key_ev.kind != KeyEventKind::Release
                    && self.autocomplete.as_ref().map(|a| a.is_visible()).unwrap_or(false)
                {
                    match key_ev.code {
                        KeyCode::Down => {
                            if let Some(ac) = self.autocomplete.as_ref() {
                                ac.move_selection(1);
                            }
                            return;
                        }
                        KeyCode::Up => {
                            if let Some(ac) = self.autocomplete.as_ref() {
                                ac.move_selection(-1);
                            }
                            return;
                        }
                        KeyCode::Tab => {
                            self.accept_autocomplete();
                            return;
                        }
                        KeyCode::Escape => {
                            self.hide_autocomplete();
                            return;
                        }
                        _ => {}
                    }
                }

                let global_in = self.settings.input.clone();
                let mut completed_cmd: Option<String> = None;
                let mut need_copy = false;
                let mut need_paste = false;
                let mut need_redraw = false;
                let mut blocked_ro = false;
                let mut refresh_ac = false;

                if let Some(pane) = self.pane_by_id_mut(pane_id) {
                    let modes = pane.engine.mode_snapshot();
                    let eff = pane.effective_input_settings(&global_in);
                    let has_sel = pane.selection.has_selection();
                    let (decision, cmd) = pane.input.handle_key(*key_ev, &modes, &eff, has_sel);
                    completed_cmd = cmd;
                    match decision {
                        KeyDecision::SendBytes(bytes) => {
                            if pane.read_only {
                                blocked_ro = true;
                            } else {
                                pane.engine.scroll_to_bottom();
                                if pane.selection.has_selection() {
                                    pane.selection.clear();
                                    need_redraw = true;
                                }
                                pane.send_user_bytes(bytes);
                                if key_ev.code == KeyCode::Backspace {
                                    refresh_ac = true;
                                }
                            }
                        }
                        KeyDecision::LocalCopy => need_copy = true,
                        KeyDecision::LocalPaste => need_paste = true,
                        KeyDecision::None => {}
                    }
                }

                if blocked_ro {
                    self.toast_msg = "当前标签处于只读模式（编辑 → 只读模式 可解除）".to_string();
                    self.update_status_bar();
                }
                if need_copy {
                    self.copy_active_selection();
                }
                if need_paste {
                    self.paste_into_active_pane();
                }
                if let Some(cmd) = completed_cmd {
                    self.hide_autocomplete();
                    if self.settings.autocomplete_enabled {
                        let _ = self.storage.record_command_history(&cmd);
                    }
                } else if refresh_ac {
                    self.refresh_autocomplete();
                } else if key_ev.kind != KeyEventKind::Release {
                    self.hide_autocomplete();
                }
                if need_redraw {
                    self.sync_pane_snapshot(pane_id);
                }
            }
            CanvasEvent::Utf16Char { unit } => {
                let mut need_redraw = false;
                let mut blocked_ro = false;
                let mut typed = false;
                if let Some(pane) = self.pane_by_id_mut(pane_id) {
                    if let Some(ch) = pane.input.feed_utf16_unit(*unit) {
                        if pane.read_only {
                            blocked_ro = true;
                        } else {
                            let mut buf = [0u8; 4];
                            let s = ch.encode_utf8(&mut buf);
                            let modes = pane.engine.mode_snapshot();
                            pane.input.record_text_input(s, &modes);
                            pane.engine.scroll_to_bottom();
                            if pane.selection.has_selection() {
                                pane.selection.clear();
                                need_redraw = true;
                            }
                            pane.send_user_text(s);
                            typed = true;
                        }
                    }
                }
                if blocked_ro {
                    self.toast_msg = "当前标签处于只读模式（编辑 → 只读模式 可解除）".to_string();
                    self.update_status_bar();
                }
                if need_redraw {
                    self.sync_pane_snapshot(pane_id);
                }
                if typed {
                    self.refresh_autocomplete();
                }
            }
            CanvasEvent::Mouse(mouse_ev) => {
                let global_in = self.settings.input.clone();
                let decision = if let Some(pane) = self.pane_by_id_mut(pane_id) {
                    let modes = pane.engine.mode_snapshot();
                    let eff = pane.effective_input_settings(&global_in);
                    Some((pane.target(), pane.input.mouse.handle_event(*mouse_ev, &modes, &eff)))
                } else {
                    None
                };

                if let Some((target, dec)) = decision {
                    match dec {
                        MouseDecision::None => {}
                        MouseDecision::SendBytes(bytes) => {
                            if let Some(pane) = self.pane_by_id_mut(pane_id) {
                                pane.send_user_bytes(bytes);
                            }
                        }
                        MouseDecision::LocalStartSelection(cell) => {
                            if let Some(pane) = self.pane_by_id_mut(pane_id) {
                                pane.selection.anchor = Some(cell);
                                pane.selection.current = Some(cell);
                            }
                            self.sync_pane_snapshot(pane_id);
                        }
                        MouseDecision::LocalUpdateSelection(cell) => {
                            if let Some(pane) = self.pane_by_id_mut(pane_id) {
                                if pane.selection.anchor.is_none() {
                                    pane.selection.anchor = Some(cell);
                                }
                                pane.selection.current = Some(cell);
                            }
                            self.sync_pane_snapshot(pane_id);
                        }
                        MouseDecision::LocalEndSelection | MouseDecision::LocalPaste
                        | MouseDecision::LocalContextMenu(_) | MouseDecision::ScheduleRightClickPaste { .. }
                            if self.active_pane_id() != Some(pane_id) => return,
                        MouseDecision::LocalEndSelection => {
                            self.copy_active_selection();
                        }
                        MouseDecision::LocalPaste => {
                            self.paste_into_active_pane();
                        }
                        MouseDecision::LocalContextMenu(_) => {
                            self.show_terminal_context_menu();
                        }
                        MouseDecision::LocalScroll(lines) => {
                            if let Some(pane) = self.pane_by_id_mut(pane_id) {
                                pane.engine.scroll_display(lines);
                            }
                            self.sync_pane_snapshot(pane_id);
                        }
                        MouseDecision::ScheduleRightClickPaste { seq, delay_ms } => {
                            self.cancel_right_click_paste_timer();
                            self.pending_paste_timer = Some(PendingPasteTimer { target, seq });
                            unsafe {
                                SetTimer(
                                    self.hwnd,
                                    TIMER_ID_RIGHT_CLICK_PASTE,
                                    delay_ms.min(u32::MAX as u64) as u32,
                                    None,
                                );
                            }
                        }
                    }
                }
            }
        }
    }

    pub(in crate::app) fn handle_timer(&mut self, timer_id: usize) {
        if timer_id == TIMER_ID_SYNC_FLUSH {
            let now = Instant::now();
            let mut dirty_panes = Vec::new();
            for idx in 0..self.panes.len() {
                if let Some(res) = self.panes[idx].engine.flush_sync_if_expired(now) {
                    let pid = self.panes[idx].pane_id;
                    self.apply_feed_side_effects(idx, res);
                    if self.is_pane_visible(pid) {
                        dirty_panes.push(pid);
                    }
                }
            }
            for pid in dirty_panes {
                self.sync_pane_snapshot(pid);
            }
            self.update_sync_flush_timer();
        } else if timer_id == TIMER_ID_RIGHT_CLICK_PASTE {
            unsafe { KillTimer(self.hwnd, TIMER_ID_RIGHT_CLICK_PASTE) };
            if let Some(pending) = self.pending_paste_timer.take() {
                if let Some(pane) = self.panes.iter_mut().find(|p| p.matches_target(pending.target)) {
                    if pane.input.mouse.on_right_click_timer(pending.seq) == MouseDecision::LocalPaste {
                        if let Some(text) = clipboard_get_text(self.hwnd) {
                            let bytes = encode_paste_bytes(&text, pane.engine.is_bracketed_paste());
                            pane.engine.scroll_to_bottom();
                            pane.send_user_bytes(bytes);
                        }
                    }
                }
            }
        }
    }

    pub(in crate::app) fn cancel_right_click_paste_timer(&mut self) {
        if self.pending_paste_timer.take().is_some() {
            unsafe { KillTimer(self.hwnd, TIMER_ID_RIGHT_CLICK_PASTE) };
        }
    }

    pub(in crate::app) fn update_sync_flush_timer(&mut self) {
        let any_sync_pending = self.panes.iter().any(|p| p.engine.sync_deadline().is_some());
        if any_sync_pending && !self.sync_timer_active {
            unsafe { SetTimer(self.hwnd, TIMER_ID_SYNC_FLUSH, 30, None) };
            self.sync_timer_active = true;
        } else if !any_sync_pending && self.sync_timer_active {
            unsafe { KillTimer(self.hwnd, TIMER_ID_SYNC_FLUSH) };
            self.sync_timer_active = false;
        }
    }

    pub(in crate::app) fn hide_autocomplete(&mut self) {
        if let Some(ac) = self.autocomplete.as_mut() {
            ac.hide();
        }
    }

    fn refresh_autocomplete(&mut self) {
        if !self.settings.autocomplete_enabled {
            self.hide_autocomplete();
            return;
        }
        let prefix = match self.active_pane_ref() {
            Some(p) if !p.read_only && !p.engine.mode_snapshot().is_tui_active() => {
                p.input.current_input_prefix().to_string()
            }
            _ => {
                self.hide_autocomplete();
                return;
            }
        };
        if prefix.chars().count() < 2 {
            self.hide_autocomplete();
            return;
        }
        let candidates = self.storage.search_command_history(&prefix, 5).unwrap_or_default();
        if candidates.is_empty() {
            self.hide_autocomplete();
            return;
        }
        let hwnd_canvas = self.active_canvas_hwnd();
        let pos = canvas_state_mut(hwnd_canvas).and_then(|cs| cs.cursor_screen_pos(hwnd_canvas));
        if let (Some((sx, sy)), Some(ac)) = (pos, self.autocomplete.as_mut()) {
            ac.show_at(sx, sy, candidates);
        }
    }

    pub(in crate::app) fn accept_autocomplete(&mut self) {
        let Some(chosen) = self.autocomplete.as_ref().and_then(|ac| ac.selected_candidate()) else {
            return;
        };
        self.hide_autocomplete();
        if let Some(pane) = self.active_pane_mut() {
            if pane.read_only {
                return;
            }
            let prefix = pane.input.current_input_prefix().to_string();
            let suffix = chosen.strip_prefix(&prefix).unwrap_or(&chosen);
            if !suffix.is_empty() {
                let modes = pane.engine.mode_snapshot();
                pane.input.record_text_input(suffix, &modes);
                pane.send_user_text(suffix);
            }
        }
        self.focus_active_canvas();
    }

    pub(in crate::app) fn copy_active_selection(&self) {
        if let Some(pane) = self.active_pane_ref() {
            let snap = pane.engine.snapshot(false);
            if let Some(text) = pane.selection.extract_text(&snap) {
                clipboard_set_text(self.hwnd, &text);
            }
        }
    }

    pub(in crate::app) fn paste_into_active_pane(&mut self) {
        self.hide_autocomplete();
        let Some(text) = clipboard_get_text(self.hwnd) else {
            return;
        };
        if text.is_empty() {
            return;
        }
        let Some((read_only, bracketed, encoding)) = self
            .active_pane_ref()
            .map(|p| (p.read_only, p.engine.is_bracketed_paste(), p.encoding()))
        else {
            return;
        };
        if read_only {
            self.toast_msg = "当前标签处于只读模式，已阻止粘贴".to_string();
            self.update_status_bar();
            return;
        }

        // Bracketed paste (?2004h) ALWAYS sends one sanitized atomic transaction (never split lines!).
        if bracketed {
            if let Some(pane) = self.active_pane_mut() {
                pane.engine.scroll_to_bottom();
                let sanitized = text.replace("\x1b[201~", "").replace("\x1b[200~", "");
                let mut payload = b"\x1b[200~".to_vec();
                payload.extend_from_slice(&encode_text_for_encoding(&sanitized, encoding));
                payload.extend_from_slice(b"\x1b[201~");
                pane.send_user_bytes(payload);
            }
            return;
        }

        // Multi-line plain paste -> show preview & optional paced line-delay dialog (Task 2.3).
        let is_multiline = text.contains('\n') || text.contains('\r');
        if is_multiline {
            let Some(choice) = show_multiline_paste_dialog(self.hinst, self.hwnd, &text) else {
                return;
            };
            if choice.text.is_empty() {
                return;
            }
            if choice.line_delay_ms == 0 {
                if let Some(pane) = self.active_pane_mut() {
                    pane.engine.scroll_to_bottom();
                    let norm = choice.text.replace("\r\n", "\r").replace('\n', "\r");
                    pane.send_user_text(&norm);
                }
            } else {
                let norm = choice.text.replace("\r\n", "\n").replace('\r', "\n");
                let has_trailing_nl = norm.ends_with('\n');
                let lines: Vec<String> = norm.split('\n').map(|s| s.to_string()).collect();
                let cancel = Arc::new(AtomicBool::new(false));
                let Some((tr, alive)) = self.active_pane_mut().and_then(|p| {
                    p.cancel_paced_paste();
                    p.paced_paste_cancel = Some(cancel.clone());
                    p.engine.scroll_to_bottom();
                    p.transport.clone().map(|t| (t, p.write_token.clone()))
                }) else {
                    return;
                };
                self.toast_msg = format!("正在逐行粘贴 {} 行（每行间隔 {} ms）...", lines.len(), choice.line_delay_ms);
                self.sync_action_states();
                self.update_status_bar();
                let delay = choice.line_delay_ms;
                self.rt.spawn(async move {
                    let total = lines.len();
                    for (i, line) in lines.into_iter().enumerate() {
                        if !alive.load(Ordering::Acquire) || cancel.load(Ordering::Acquire) {
                            break;
                        }
                        if i == total - 1 && line.is_empty() && has_trailing_nl {
                            break;
                        }
                        let mut seg = encode_text_for_encoding(&line, encoding);
                        if i + 1 < total || has_trailing_nl {
                            seg.push(b'\r');
                        }
                        if !tr.send_guarded(seg, &alive).await {
                            break;
                        }
                        if i + 1 < total {
                            tokio::time::sleep(std::time::Duration::from_millis(delay)).await;
                        }
                    }
                });
            }
            return;
        }

        if let Some(pane) = self.active_pane_mut() {
            pane.engine.scroll_to_bottom();
            let bytes = encode_paste_bytes(&text, false);
            if encoding == TextEncoding::Gbk {
                pane.send_user_text(&text);
            } else {
                pane.send_user_bytes(bytes);
            }
        }
    }

    fn show_terminal_context_menu(&mut self) {
        let is_ro = self.active_pane_ref().map(|p| p.read_only).unwrap_or(false);
        let mut pt = POINT { x: 0, y: 0 };
        unsafe {
            GetCursorPos(&mut pt);
            let pop = CreatePopupMenu();
            append_menu_item(pop, IDM_CTX_TERM_COPY, "复制选中 (Ctrl+Shift+C)");
            append_menu_item(pop, IDM_CTX_TERM_PASTE, "粘贴 (Ctrl+Shift+V)");
            append_menu_item(pop, IDM_EDIT_COPY_ALL, "复制全部缓冲");
            AppendMenuW(pop, MF_SEPARATOR, 0, ptr::null());
            append_menu_item(pop, IDM_EDIT_FIND, &self.bindings.label(5, "查找..."));
            append_menu_item(pop, IDM_EDIT_CLEAR, "清屏并清空回滚");
            AppendMenuW(pop, MF_SEPARATOR, 0, ptr::null());
            append_menu_item(
                pop,
                IDM_EDIT_READONLY,
                if is_ro { "解除只读模式" } else { "启用只读模式" },
            );
            let cmd = TrackPopupMenu(
                pop,
                TPM_LEFTALIGN | TPM_TOPALIGN | TPM_RETURNCMD | TPM_RIGHTBUTTON,
                pt.x,
                pt.y,
                0,
                self.hwnd,
                ptr::null(),
            ) as u16;
            DestroyMenu(pop);
            match cmd {
                IDM_CTX_TERM_COPY => self.copy_active_selection(),
                IDM_CTX_TERM_PASTE => self.paste_into_active_pane(),
                other => self.handle_command(other, 0),
            }
        }
    }
}
