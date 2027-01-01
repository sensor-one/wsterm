//! Per-pane terminal session logger (Task 2.2).
//!
//! Strips ANSI CSI/OSC escape sequences via a streaming state machine so recorded logs
//! are immediately clean and readable in Notepad / VS Code, while preserving UTF-8 text.

use chrono::Local;
use std::fs::{File, OpenOptions};
use std::io::{BufWriter, Write};
use std::path::{Path, PathBuf};

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
enum StripState {
    Ground,
    Esc,
    Csi,
    Osc,
    OscEsc,
}

pub struct SessionLogger {
    path: PathBuf,
    writer: BufWriter<File>,
    state: StripState,
}

impl SessionLogger {
    pub fn start(path: impl AsRef<Path>, title: &str) -> std::io::Result<Self> {
        let path_buf = path.as_ref().to_path_buf();
        if let Some(parent) = path_buf.parent() {
            std::fs::create_dir_all(parent)?;
        }
        let file = OpenOptions::new()
            .create(true)
            .append(true)
            .open(&path_buf)?;
        let mut writer = BufWriter::new(file);
        let ts = Local::now().format("%Y-%m-%d %H:%M:%S");
        writeln!(writer, "\n===== FOSTerm Session Log Start [{ts}] ({title}) =====")?;
        writer.flush()?;
        Ok(Self {
            path: path_buf,
            writer,
            state: StripState::Ground,
        })
    }

    pub fn path(&self) -> &Path {
        &self.path
    }

    /// Record decoded UTF-8 terminal output bytes, stripping ANSI escape sequences cleanly.
    pub fn write_output(&mut self, utf8_bytes: &[u8]) {
        let mut clean = Vec::with_capacity(utf8_bytes.len());
        for &b in utf8_bytes {
            match self.state {
                StripState::Ground => {
                    if b == 0x1b {
                        self.state = StripState::Esc;
                    } else if b != 0x07 && b != 0x00 {
                        clean.push(b);
                    }
                }
                StripState::Esc => match b {
                    b'[' => self.state = StripState::Csi,
                    b']' => self.state = StripState::Osc,
                    b'(' | b')' => self.state = StripState::Ground,
                    _ => self.state = StripState::Ground,
                },
                StripState::Csi => {
                    if (0x40..=0x7E).contains(&b) {
                        self.state = StripState::Ground;
                    }
                }
                StripState::Osc => {
                    if b == 0x07 {
                        self.state = StripState::Ground;
                    } else if b == 0x1b {
                        self.state = StripState::OscEsc;
                    }
                }
                StripState::OscEsc => {
                    self.state = StripState::Ground;
                }
            }
        }
        if !clean.is_empty() {
            let _ = self.writer.write_all(&clean);
            let _ = self.writer.flush();
        }
    }

    pub fn stop(mut self) {
        let ts = Local::now().format("%Y-%m-%d %H:%M:%S");
        let _ = writeln!(self.writer, "\n===== FOSTerm Session Log End [{ts}] =====");
        let _ = self.writer.flush();
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn logger_strips_ansi_csi_and_osc_across_chunks() {
        let tmp = std::env::temp_dir().join(format!("fosterm_log_{}.txt", std::process::id()));
        let _ = std::fs::remove_file(&tmp);
        {
            let mut log = SessionLogger::start(&tmp, "TestHost").unwrap();
            log.write_output(b"\x1b[32mOK:\x1b[0m \x1b]0;WinTitle\x07hello ");
            log.write_output(b"\x1b[1;31mworld\x1b[0m\r\n");
            log.stop();
        }
        let body = std::fs::read_to_string(&tmp).unwrap();
        let _ = std::fs::remove_file(&tmp);
        assert!(body.contains("OK: hello world"));
        assert!(!body.contains("\x1b["));
        assert!(!body.contains("WinTitle"));
    }
}
