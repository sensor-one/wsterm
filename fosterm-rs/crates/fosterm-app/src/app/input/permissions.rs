//! Single write boundary for protocol replies, user input and revocable async writes.
use crate::app::*;

impl TerminalPane {
    pub fn send_bytes(&self, bytes: Vec<u8>) {
        if !bytes.is_empty() {
            if let Some(tr) = self.transport.as_ref() {
                if !tr.send_bytes(bytes) {
                    self.report_input_failure();
                }
            }
        }
    }

    pub(crate) fn report_input_failure(&self) {
        if !self.canvas_hwnd.is_null() {
            unsafe {
                use windows_sys::Win32::UI::WindowsAndMessaging::{GetParent, PostMessageW};
                PostMessageW(GetParent(self.canvas_hwnd), crate::app::WM_APP_INPUT_FAILED,
                    self.pane_id.0 as usize, 0);
            }
        }
    }

    /// Send user-originated raw bytes (blocked automatically when pane is read-only).
    pub fn send_user_bytes(&self, bytes: Vec<u8>) -> bool {
        if self.read_only || bytes.is_empty() {
            return false;
        }
        let Some(tr) = &self.transport else { return false };
        if !tr.send_user_bytes(bytes, self.write_token.clone()) {
            self.report_input_failure();
            return false;
        }
        true
    }

    /// Send user-originated UTF-8 text transcoded to this pane's encoding (UTF-8 or GBK),
    /// respecting the read-only lock.
    pub fn send_user_text(&self, text: &str) -> bool {
        if self.read_only || text.is_empty() {
            return false;
        }
        let encoded = encode_text_for_encoding(text, self.decoder.encoding());
        self.send_user_bytes(encoded)
    }

    pub fn encoding(&self) -> TextEncoding {
        self.decoder.encoding()
    }

    pub fn cancel_paced_paste(&mut self) {
        if let Some(flag) = self.paced_paste_cancel.take() {
            flag.store(true, Ordering::Release);
        }
    }

    pub fn set_read_only(&mut self, ro: bool) {
        if self.read_only != ro {
            self.read_only = ro;
            self.write_token.store(false, Ordering::Release);
            self.write_token = Arc::new(AtomicBool::new(!ro && self.alive_token.load(Ordering::Acquire)));
            self.cancel_paced_paste();
        }
    }
}
