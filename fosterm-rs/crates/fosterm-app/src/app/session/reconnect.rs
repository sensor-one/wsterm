use crate::app::*;

impl MainApp {
    /// Reconnect a specific pane IN PLACE (increments `ConnectionEpoch`, Task 1.4).
    pub(in crate::app) fn reconnect_pane(&mut self, pane_id: PaneId) {
        let Some((cfg, cols, rows, reopen_sftp)) = self.pane_by_id(pane_id).map(|p| {
            (
                p.launch_config.clone(),
                p.engine.cols() as u16,
                p.engine.rows() as u16,
                p.sftp_only_tab || p.sftp.queue.has_active_work() || p.sftp.queue.failed_count() > 0,
            )
        }) else {
            return;
        };
        if let Some(p) = self.pane_by_id_mut(pane_id) {
            p.sftp.interrupt();
            p.shutdown();
        }
        let (transport, event_rx, status, status_text) =
            self.spawn_transport_for_session(&cfg, None, cols, rows, reopen_sftp);

        let new_epoch = ConnectionEpoch(self.next_epoch);
        self.next_epoch += 1;

        let scrollback = self.settings.scrollback_lines;
        if let Some(pane) = self.pane_by_id_mut(pane_id) {
            let metrics = canvas_state_mut(pane.canvas_hwnd)
                .map(|cs| (cs.cell_w.max(1) as u16, cs.cell_h.max(1) as u16))
                .unwrap_or((8, 16));
            pane.reset_terminal(scrollback, metrics);
            pane.write_token = Arc::new(AtomicBool::new(!pane.read_only));
            pane.epoch = new_epoch;
            pane.alive_token = Arc::new(AtomicBool::new(true));
            pane.transport = transport;
            pane.event_rx = event_rx;
            pane.status = status;
            pane.status_text = status_text;
            let _ = pane
                .engine
                .feed(b"\r\n\x1b[36m[FOSTerm: \xe6\xad\xa3\xe5\x9c\xa8\xe9\x87\x8d\xe6\x96\xb0\xe8\xbf\x9e\xe6\x8e\xa5...]\x1b[0m\r\n");
        }

        self.sync_tab_strip();
        self.sync_action_states();
        self.update_broadcast_target_label();
        if self.is_pane_visible(pane_id) {
            self.sync_pane_snapshot(pane_id);
        }
        if self.active_pane_id() == Some(pane_id) {
            self.refresh_sftp_list_ui();
            self.update_status_bar();
        }
    }

    pub(in crate::app) fn disconnect_pane(&mut self, pane_id: PaneId) {
        if let Some(pane) = self.pane_by_id_mut(pane_id) {
            pane.sftp.interrupt();
            pane.shutdown();
            pane.status = TabStatus::Disconnected;
            pane.status_text = "已手动断开".to_string();
            let _ = pane
                .engine
                .feed(b"\r\n\x1b[33m[\xe5\xb7\xb2\xe6\x89\x8b\xe5\x8a\xa8\xe6\x96\xad\xe5\xbc\x80\xe8\xbf\x9e\xe6\x8e\xa5]\x1b[0m\r\n");
        }
        self.sync_tab_strip();
        self.sync_action_states();
        self.update_broadcast_target_label();
        if self.is_pane_visible(pane_id) {
            self.sync_pane_snapshot(pane_id);
        }
        if self.active_pane_id() == Some(pane_id) {
            self.update_status_bar();
        }
    }
}

impl TerminalPane {
    pub fn reset_terminal(&mut self, scrollback: usize, metrics: (u16, u16)) {
        let (cols, rows) = (self.engine.cols(), self.engine.rows());
        self.engine = TerminalEngine::new(cols, rows, scrollback);
        self.engine.set_cell_metrics(metrics.0, metrics.1);
        self.decoder = StreamDecoder::new(TextEncoding::from_name(&self.launch_config.encoding));
        self.input = PaneInputState::new();
        self.search_matches.clear();
        self.active_match = None;
        self.selection.clear();
        self.last_pty_size = (cols as u16, rows as u16);
    }

}
