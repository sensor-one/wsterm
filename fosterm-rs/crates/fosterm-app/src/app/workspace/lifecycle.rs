use crate::app::*;

impl MainApp {
    pub(in crate::app) fn active_pane_id(&self) -> Option<PaneId> {
        self.workspaces.get(self.active_tab).map(|w| w.focused_pane)
    }

    pub(in crate::app) fn pane_by_id(&self, id: PaneId) -> Option<&TerminalPane> {
        self.panes.iter().find(|p| p.pane_id == id)
    }

    pub(in crate::app) fn pane_by_id_mut(&mut self, id: PaneId) -> Option<&mut TerminalPane> {
        self.panes.iter_mut().find(|p| p.pane_id == id)
    }

    pub(in crate::app) fn active_pane_ref(&self) -> Option<&TerminalPane> {
        self.active_pane_id().and_then(|id| self.pane_by_id(id))
    }

    pub(in crate::app) fn active_pane_mut(&mut self) -> Option<&mut TerminalPane> {
        let id = self.active_pane_id()?;
        self.pane_by_id_mut(id)
    }

    pub(in crate::app) fn active_canvas_hwnd(&self) -> HWND {
        self.active_pane_ref()
            .map(|p| p.canvas_hwnd)
            .unwrap_or(ptr::null_mut())
    }

    pub(in crate::app) fn focus_active_canvas(&self) {
        let h = self.active_canvas_hwnd();
        if !h.is_null() {
            unsafe { SetFocus(h) };
        }
    }

    pub(in crate::app) fn is_pane_visible(&self, pane_id: PaneId) -> bool {
        self.floating.contains_key(&pane_id) || self.workspaces
            .get(self.active_tab)
            .map(|w| w.contains(pane_id))
            .unwrap_or(false)
    }

    pub(in crate::app) fn workspace_index_of_pane(&self, pane_id: PaneId) -> Option<usize> {
        self.workspaces.iter().position(|w| w.contains(pane_id))
    }

    pub(in crate::app) fn sync_pane_snapshot(&self, pane_id: PaneId) {
        let Some(pane) = self.pane_by_id(pane_id) else {
            return;
        };
        let is_focused_split = self
            .workspaces
            .get(self.active_tab)
            .map(|w| w.is_split() && w.focused_pane == pane_id)
            .unwrap_or(false);
        if let Some(cs) = canvas_state_mut(pane.canvas_hwnd) {
            let snap = pane.engine.snapshot(self.settings.output_highlight_enabled);
            let highlights = pane
                .engine
                .visible_search_highlights(&pane.search_matches, pane.active_match);
            cs.is_focused_split = is_focused_split;
            cs.set_snapshot(Some(snap), pane.selection.normalized(), highlights);
        }
        invalidate_canvas(pane.canvas_hwnd);
    }

    pub(in crate::app) fn sync_canvas_snapshot(&self) {
        if let Some(ws) = self.workspaces.get(self.active_tab) {
            for pid in ws.pane_ids() {
                self.sync_pane_snapshot(pid);
            }
        }
    }

    pub(in crate::app) fn create_pane(
        &mut self,
        session: &SessionConfig,
        override_password: Option<String>,
        initial_rect: RECT,
        sftp_only_tab: bool,
    ) -> PaneId {
        let pane_id = PaneId(self.next_pane_id);
        self.next_pane_id += 1;
        let epoch = ConnectionEpoch(self.next_epoch);
        self.next_epoch += 1;

        let canvas_hwnd = create_canvas_window(
            self.hinst,
            self.hwnd,
            Box::new(CanvasState::new(
                self.hwnd,
                pane_id.0,
                self.settings.font_family.clone(),
                self.settings.font_size.round() as i32,
            )),
        );
        unsafe {
            MoveWindow(
                canvas_hwnd,
                initial_rect.left,
                initial_rect.top,
                (initial_rect.right - initial_rect.left).max(120),
                (initial_rect.bottom - initial_rect.top).max(80),
                0,
            );
        }

        let (cols, rows, cell_w, cell_h) = canvas_state_mut(canvas_hwnd)
            .map(|cs| {
                let (c, r) = cs.measure_grid(canvas_hwnd);
                (c as usize, r as usize, cs.cell_w.max(1) as u16, cs.cell_h.max(1) as u16)
            })
            .unwrap_or((100, 30, 8, 16));

        let mut engine = TerminalEngine::new(cols, rows, self.settings.scrollback_lines);
        engine.set_cell_metrics(cell_w, cell_h);
        if sftp_only_tab {
            let banner = format!(
                "\x1b[36m[独立 SFTP 会话] {} ({}@{}:{})\x1b[0m\r\n\
                 SFTP 子系统正在自动连接，文件浏览/上传/下载/批量队列请直接在侧边 SFTP 面板操作。\r\n\r\n",
                session.name, session.username, session.host, session.port
            );
            let _ = engine.feed(banner.as_bytes());
        }

        let term_type = session.effective_term_type(&self.settings.default_term_type);
        let (transport, event_rx, status, status_text) = self.spawn_transport_for_session(
            session,
            override_password,
            cols as u16,
            rows as u16,
            sftp_only_tab,
        );

        let saved_session_id = if self.sessions.iter().any(|s| s.id == session.id) {
            let _ = self.storage.mark_session_connected(&session.id);
            self.refresh_recent_menu();
            Some(session.id.clone())
        } else {
            None
        };
        let title = if sftp_only_tab {
            format!("[SFTP] {}", session.name)
        } else {
            session.name.clone()
        };
        let pane = TerminalPane {
            pane_id,
            epoch,
            canvas_hwnd,
            alive_token: Arc::new(AtomicBool::new(true)),
            write_token: Arc::new(AtomicBool::new(true)),
            session_id: saved_session_id,
            launch_config: session.clone(),
            title,
            protocol: session.protocol,
            term_type,
            status,
            status_text,
            engine,
            decoder: StreamDecoder::new(TextEncoding::from_name(&session.encoding)),
            input: PaneInputState::new(),
            input_overrides: session.input_overrides.clone(),
            selection: PaneSelection::default(),
            read_only: false,
            logger: None,
            paced_paste_cancel: None,
            search_matches: Vec::new(),
            active_match: None,
            transport,
            event_rx,
            sftp: TabSftpState::new(),
            sftp_only_tab,
            quick_cmd_group: session.quick_cmd_group.clone(),
            last_pty_size: (cols as u16, rows as u16),
        };
        self.panes.push(pane);
        pane_id
    }

    pub(in crate::app) fn destroy_pane_by_id(&mut self, pane_id: PaneId) {
        if let Some(pos) = self.panes.iter().position(|p| p.pane_id == pane_id) {
            let mut pane = self.panes.remove(pos);
            let floating = self.floating.remove(&pane_id);
            pane.shutdown();
            if !pane.canvas_hwnd.is_null() {
                unsafe { DestroyWindow(pane.canvas_hwnd) };
            }
            if let Some(host) = floating {
                unsafe { DestroyWindow(host) };
            }
        }
    }
}
