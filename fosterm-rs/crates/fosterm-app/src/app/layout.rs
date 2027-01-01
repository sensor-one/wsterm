use crate::app::*;

impl MainApp {
    pub(in crate::app) fn relayout(&mut self) {
        let mut rc = zero_rect();
        unsafe { GetClientRect(self.hwnd, &mut rc) };
        let w = (rc.right - rc.left).max(320);
        let h = (rc.bottom - rc.top).max(240);
        let dpi = window_dpi(self.hwnd);
        let s = |v| scale_px(v, dpi);

        let qc_h = s(30);
        let status_h = s(22);
        let qcmd_h = if self.settings.show_quick_cmd_bar { s(28) } else { 0 };
        let bc_h = if self.show_broadcast_bar { s(94) } else { 0 };
        let split_w = s(5);
        let tab_h = s(28);
        let hdr_h = s(24);

        unsafe {
            let mut x = s(6);
            let y = s(4);
            let bh = s(22);
            MoveWindow(self.qc_lbl_target, x, y + s(3), s(62), bh, 1);
            x += s(64);
            let target_w = s(220).min((w - s(360)).max(s(120)));
            MoveWindow(self.qc_target, x, y, target_w, bh, 1);
            x += target_w + s(8);
            MoveWindow(self.qc_lbl_pwd, x, y + s(3), s(36), bh, 1);
            x += s(38);
            MoveWindow(self.qc_pwd, x, y, s(110), bh, 1);
            x += s(116);
            MoveWindow(self.qc_btn_connect, x, y, s(56), bh, 1);
            x += s(62);
            MoveWindow(self.qc_btn_local, x, y, s(78), bh, 1);
        }

        let body_top = qc_h;
        let body_bottom = (h - status_h - qcmd_h - bc_h).max(body_top + s(80));
        let body_h = body_bottom - body_top;

        let max_side = (w / 2).max(s(150));
        let left_w_px = if self.show_left {
            scale_px(self.left_w, dpi).clamp(s(150), max_side)
        } else {
            0
        };
        let right_w_px = if self.show_right {
            scale_px(self.right_w, dpi).clamp(s(180), max_side)
        } else {
            0
        };

        let left_rc = RECT { left: 0, top: body_top, right: left_w_px, bottom: body_bottom };
        self.left_splitter_rc = if self.show_left {
            RECT { left: left_w_px, top: body_top, right: left_w_px + split_w, bottom: body_bottom }
        } else {
            zero_rect()
        };

        let right_rc = RECT {
            left: (w - right_w_px).max(left_w_px + split_w),
            top: body_top,
            right: w,
            bottom: body_bottom,
        };
        self.right_splitter_rc = if self.show_right {
            RECT { left: right_rc.left - split_w, top: body_top, right: right_rc.left, bottom: body_bottom }
        } else {
            zero_rect()
        };

        let center_left = if self.show_left { left_w_px + split_w } else { 0 };
        let center_right = if self.show_right {
            (right_rc.left - split_w).max(center_left + s(120))
        } else {
            w
        };
        let center_w = (center_right - center_left).max(s(120));

        self.session_header_rc = zero_rect();
        self.sftp_header_rc = zero_rect();

        let place_side = |this: &mut Self, kind: SidePanelKind, visible: bool, r: RECT| {
            let host = match kind {
                SidePanelKind::Sessions => this.sess_host,
                SidePanelKind::Sftp => this.sftp_host,
            };
            unsafe { ShowWindow(host, if visible { SW_SHOW } else { SW_HIDE }) };
            if !visible {
                return;
            }
            let header_r = RECT { left: r.left, top: r.top, right: r.right, bottom: r.top + hdr_h };
            match kind {
                SidePanelKind::Sessions => this.session_header_rc = header_r,
                SidePanelKind::Sftp => this.sftp_header_rc = header_r,
            }
            let host_top = r.top + hdr_h;
            let host_w = (r.right - r.left).max(10);
            let host_h = (r.bottom - host_top).max(10);
            unsafe { MoveWindow(host, r.left, host_top, host_w, host_h, 1) };
            match kind {
                SidePanelKind::Sessions => this.layout_sessions_panel(host_w, host_h, dpi),
                SidePanelKind::Sftp => this.layout_sftp_panel(host_w, host_h, dpi),
            }
        };

        let left_kind = self.left_panel;
        let right_kind = self.right_panel;
        let show_l = self.show_left;
        let show_r = self.show_right;
        place_side(self, left_kind, show_l, left_rc);
        place_side(self, right_kind, show_r, right_rc);

        let find_h = if self.find_bar_visible { s(28) } else { 0 };
        unsafe {
            MoveWindow(self.tab_strip, center_left, body_top, center_w, tab_h, 1);
            if self.find_bar_visible {
                let fy = body_top + tab_h + s(3);
                let bh = s(22);
                let close_w = s(24);
                let count_w = s(52);
                let nav_w = s(52);
                let case_w = s(86);
                let edit_w = (center_w - s(24) - close_w - count_w - nav_w * 2 - case_w).max(s(80));
                let mut fx = center_left + s(4);
                MoveWindow(self.find_edit, fx, fy, edit_w, bh, 1);
                fx += edit_w + s(4);
                MoveWindow(self.find_case_chk, fx, fy, case_w, bh, 1);
                fx += case_w + s(4);
                MoveWindow(self.find_prev_btn, fx, fy, nav_w, bh, 1);
                fx += nav_w + s(3);
                MoveWindow(self.find_next_btn, fx, fy, nav_w, bh, 1);
                fx += nav_w + s(4);
                MoveWindow(self.find_count_lbl, fx, fy + s(3), count_w, bh, 1);
                MoveWindow(self.find_close_btn, center_left + center_w - close_w - s(4), fy, close_w, bh, 1);
            }
            self.center_canvas_rc = RECT {
                left: center_left,
                top: body_top + tab_h + find_h,
                right: center_left + center_w,
                bottom: body_top + tab_h + find_h + (body_h - tab_h - find_h).max(40),
            };
        }

        self.layout_visible_canvases();
        self.layout_broadcast_bar(w, body_bottom, bc_h, dpi);
        self.layout_quick_cmd_bar(w, body_bottom + bc_h, qcmd_h, dpi);

        unsafe {
            MoveWindow(self.status_bar, 0, h - status_h, w, status_h, 1);
            InvalidateRect(self.hwnd, ptr::null(), 1);
        }
    }

    fn layout_sessions_panel(&self, w: i32, h: i32, dpi: u32) {
        let s = |v| scale_px(v, dpi);
        let pad = s(4);
        let row_h = s(22);
        unsafe {
            let swap_w = s(26);
            let new_w = s(48);
            let filter_w = (w - pad * 4 - new_w - swap_w).max(s(40));
            MoveWindow(self.sess_filter, pad, pad, filter_w, row_h, 1);
            MoveWindow(self.sess_btn_new, pad * 2 + filter_w, pad, new_w, row_h, 1);
            MoveWindow(self.sess_btn_swap, pad * 3 + filter_w + new_w, pad, swap_w, row_h, 1);
            let tree_top = pad * 2 + row_h;
            MoveWindow(self.sess_tree, pad, tree_top, (w - pad * 2).max(20), (h - tree_top - pad).max(20), 1);
        }
    }

    fn layout_sftp_panel(&self, w: i32, h: i32, dpi: u32) {
        let s = |v| scale_px(v, dpi);
        let pad = s(4);
        let bh = s(22);

        unsafe {
            let mut x = pad;
            let y1 = pad;
            for &(btn, bw) in &[
                (self.sftp_btn_home, s(22)),
                (self.sftp_btn_up, s(22)),
                (self.sftp_btn_refresh, s(38)),
                (self.sftp_btn_locate, s(38)),
                (self.sftp_btn_hidden, s(24)),
                (self.sftp_btn_connect, s(50)),
                (self.sftp_btn_swap, s(24)),
            ] {
                MoveWindow(btn, x, y1, bw, bh, 1);
                x += bw + s(3);
            }

            let y2 = y1 + bh + s(3);
            let mut x2 = pad;
            for &(btn, bw) in &[
                (self.sftp_btn_upload, s(42)),
                (self.sftp_btn_upload_dir, s(52)),
                (self.sftp_btn_download, s(42)),
                (self.sftp_btn_mkdir, s(46)),
                (self.sftp_btn_queue, s(42)),
            ] {
                MoveWindow(btn, x2, y2, bw, bh, 1);
                x2 += bw + s(3);
            }

            let y3 = y2 + bh + s(4);
            let go_w = s(38);
            MoveWindow(self.sftp_path_edit, pad, y3, (w - pad * 3 - go_w).max(40), bh, 1);
            MoveWindow(self.sftp_btn_go, w - pad - go_w, y3, go_w, bh, 1);

            let show_queue_bar = self
                .active_pane_ref()
                .map(|t| t.sftp.is_scanning() || t.sftp.queue.has_active_work() || t.sftp.queue.failed_count() > 0)
                .unwrap_or(false);
            let footer_h = if show_queue_bar { s(48) } else { s(22) };
            let list_top = y3 + bh + s(4);
            let list_h = (h - list_top - footer_h - pad).max(40);
            MoveWindow(self.sftp_list, pad, list_top, (w - pad * 2).max(40), list_h, 1);

            let fy = list_top + list_h + s(4);
            MoveWindow(self.sftp_prog_lbl, pad, fy, (w - pad * 2).max(40), s(18), 1);
            if show_queue_bar {
                ShowWindow(self.sftp_prog_bar, SW_SHOW);
                ShowWindow(self.sftp_btn_pause, SW_SHOW);
                ShowWindow(self.sftp_btn_retry, SW_SHOW);
                ShowWindow(self.sftp_btn_cancel, SW_SHOW);
                let btn_w = s(40);
                let right_btns = btn_w * 3 + s(6);
                MoveWindow(
                    self.sftp_prog_bar,
                    pad,
                    fy + s(20),
                    (w - pad * 3 - right_btns).max(36),
                    s(18),
                    1,
                );
                let bx = w - pad - right_btns;
                MoveWindow(self.sftp_btn_pause, bx, fy + s(19), btn_w, s(20), 1);
                MoveWindow(self.sftp_btn_retry, bx + btn_w + s(3), fy + s(19), btn_w, s(20), 1);
                MoveWindow(self.sftp_btn_cancel, bx + (btn_w + s(3)) * 2, fy + s(19), btn_w, s(20), 1);
            } else {
                ShowWindow(self.sftp_prog_bar, SW_HIDE);
                ShowWindow(self.sftp_btn_pause, SW_HIDE);
                ShowWindow(self.sftp_btn_retry, SW_HIDE);
                ShowWindow(self.sftp_btn_cancel, SW_HIDE);
            }
        }
    }

    pub(in crate::app) fn swap_sidebars(&mut self) {
        std::mem::swap(&mut self.left_panel, &mut self.right_panel);
        std::mem::swap(&mut self.left_w, &mut self.right_w);
        self.settings.sidebars_swapped = self.left_panel == SidePanelKind::Sftp;
        self.settings.left_sidebar_width = self.left_w;
        self.settings.right_sidebar_width = self.right_w;
        let _ = self.storage.save_settings(&self.settings);
        self.toast_msg = tr(
            self.settings.language,
            "已互换左右侧栏位置",
            "Swapped left and right sidebars",
        )
        .to_string();
        self.relayout();
        self.update_status_bar();
    }

    pub(in crate::app) fn paint_chrome(&self) {
        unsafe {
            let mut ps: PAINTSTRUCT = std::mem::zeroed();
            let hdc = BeginPaint(self.hwnd, &mut ps);
            let mut rc = zero_rect();
            GetClientRect(self.hwnd, &mut rc);
            FillRect(hdc, &rc, self.bg_brush);

            let (hdr_bg, hdr_fg, split_col) = if self.dark_mode {
                (rgb(45, 48, 55), rgb(224, 228, 236), rgb(64, 68, 76))
            } else {
                (rgb(220, 225, 233), rgb(30, 34, 40), rgb(188, 194, 204))
            };

            let hdr_br = CreateSolidBrush(hdr_bg);
            let split_br = CreateSolidBrush(split_col);
            let border_pen = CreatePen(PS_SOLID as i32, 1, split_col);
            let old_pen = SelectObject(hdc, border_pen);
            let old_font = SelectObject(hdc, self.ui_font_bold);
            SetBkMode(hdc, TRANSPARENT as i32);
            SetTextColor(hdc, hdr_fg);

            if self.show_left {
                FillRect(hdc, &self.left_splitter_rc, split_br);
            }
            if self.show_right {
                FillRect(hdc, &self.right_splitter_rc, split_br);
            }

            let draw_header = |r: RECT, title: &str| {
                if r.right <= r.left {
                    return;
                }
                FillRect(hdc, &r, hdr_br);
                MoveToEx(hdc, r.left, r.bottom - 1, ptr::null_mut());
                LineTo(hdc, r.right, r.bottom - 1);
                let mut tr = RECT {
                    left: r.left + 8,
                    top: r.top,
                    right: r.right - 6,
                    bottom: r.bottom,
                };
                let w = to_wide(title);
                DrawTextW(
                    hdc,
                    w.as_ptr(),
                    (w.len() - 1) as i32,
                    &mut tr,
                    DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX,
                );
            };

            let ui = UiChromeLabels::for_lang(self.settings.language);
            draw_header(self.session_header_rc, ui.sessions_header);
            draw_header(self.sftp_header_rc, ui.sftp_header);

            SelectObject(hdc, old_font);
            SelectObject(hdc, old_pen);
            DeleteObject(border_pen);
            DeleteObject(hdr_br);
            DeleteObject(split_br);
            EndPaint(self.hwnd, &ps);
        }
    }

    pub(in crate::app) fn adjust_font_zoom(&mut self, delta_pt: i32) {
        let next = if delta_pt == 0 {
            14.0
        } else {
            (self.settings.font_size + delta_pt as f32).clamp(8.0, 28.0)
        };
        if (next - self.settings.font_size).abs() < 0.01 {
            return;
        }
        self.settings.font_size = next;
        let _ = self.storage.save_settings(&self.settings);
        let pt = next.round() as i32;
        for pane in &mut self.panes {
            if let Some(cs) = canvas_state_mut(pane.canvas_hwnd) {
                cs.font_pt = pt;
                cs.rebuild_fonts(pane.canvas_hwnd);
                let (c, r) = cs.measure_grid(pane.canvas_hwnd);
                pane.engine.set_cell_metrics(cs.cell_w.max(1) as u16, cs.cell_h.max(1) as u16);
                pane.resize_pty_if_changed(c, r);
            }
        }
        self.toast_msg = format!("终端字号: {pt} pt");
        self.sync_canvas_snapshot();
        self.update_status_bar();
    }

    pub(in crate::app) fn toggle_fullscreen(&mut self) {
        unsafe {
            if !self.fullscreen {
                GetWindowRect(self.hwnd, &mut self.saved_window_rect);
                let style = GetWindowLongPtrW(self.hwnd, GWL_STYLE) as u32;
                SetWindowLongPtrW(
                    self.hwnd,
                    GWL_STYLE,
                    (style & !WS_OVERLAPPEDWINDOW) as isize,
                );
                let mut mi = MONITORINFO {
                    cbSize: std::mem::size_of::<MONITORINFO>() as u32,
                    rcMonitor: zero_rect(),
                    rcWork: zero_rect(),
                    dwFlags: 0,
                };
                let hmon = MonitorFromWindow(self.hwnd, MONITOR_DEFAULTTONEAREST);
                GetMonitorInfoW(hmon, &mut mi);
                SetWindowPos(
                    self.hwnd,
                    HWND_TOP,
                    mi.rcMonitor.left,
                    mi.rcMonitor.top,
                    mi.rcMonitor.right - mi.rcMonitor.left,
                    mi.rcMonitor.bottom - mi.rcMonitor.top,
                    SWP_NOOWNERZORDER | SWP_FRAMECHANGED,
                );
                self.fullscreen = true;
            } else {
                let style = GetWindowLongPtrW(self.hwnd, GWL_STYLE) as u32;
                SetWindowLongPtrW(
                    self.hwnd,
                    GWL_STYLE,
                    (style | WS_OVERLAPPEDWINDOW) as isize,
                );
                let r = self.saved_window_rect;
                SetWindowPos(
                    self.hwnd,
                    HWND_TOP,
                    r.left,
                    r.top,
                    (r.right - r.left).max(640),
                    (r.bottom - r.top).max(480),
                    SWP_NOOWNERZORDER | SWP_FRAMECHANGED,
                );
                self.fullscreen = false;
            }
        }
        self.sync_action_states();
        self.relayout();
    }
}
