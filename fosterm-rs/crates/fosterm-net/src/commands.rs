//! FIFO shared by UI and asynchronous producers. Budget bytes, including envelope
//! overhead, so a burst of small mouse/key events cannot exhaust a fixed slot count.
use super::TransportCommand;
use std::sync::{
    atomic::{AtomicBool, Ordering},
    Arc,
};
use tokio::sync::{mpsc, OwnedSemaphorePermit, Semaphore};

const BUDGET: usize = 16 * 1024 * 1024;

struct Queued {
    command: TransportCommand,
    valid: Option<Arc<AtomicBool>>,
    _permit: Option<OwnedSemaphorePermit>,
}

impl Queued {
    fn take(self) -> Option<TransportCommand> {
        if self
            .valid
            .is_some_and(|token| !token.load(Ordering::Acquire))
        {
            return None;
        }
        Some(self.command)
    }
}

pub struct CommandReceiver(mpsc::UnboundedReceiver<Queued>);

impl CommandReceiver {
    pub async fn recv(&mut self) -> Option<TransportCommand> {
        loop {
            if let Some(cmd) = self.0.recv().await?.take() {
                return Some(cmd);
            }
        }
    }

    pub fn blocking_recv(&mut self) -> Option<TransportCommand> {
        loop {
            if let Some(cmd) = self.0.blocking_recv()?.take() {
                return Some(cmd);
            }
        }
    }
}

#[derive(Clone)]
pub struct TransportHandle {
    tx: mpsc::UnboundedSender<Queued>,
    budget: Arc<Semaphore>,
}

impl TransportHandle {
    pub fn channel() -> (Self, CommandReceiver) {
        let (tx, rx) = mpsc::unbounded_channel();
        (
            Self {
                tx,
                budget: Arc::new(Semaphore::new(BUDGET)),
            },
            CommandReceiver(rx),
        )
    }

    fn cost(bytes: usize) -> u32 {
        bytes.saturating_add(128).min(BUDGET) as u32
    }

    fn submit(&self, command: TransportCommand, valid: Option<Arc<AtomicBool>>) -> bool {
        let size = match &command {
            TransportCommand::SendBytes(data) => data.len(),
            _ => 0,
        };
        let Ok(permit) = self.budget.clone().try_acquire_many_owned(Self::cost(size)) else {
            return false;
        };
        self.tx
            .send(Queued {
                command,
                valid,
                _permit: Some(permit),
            })
            .is_ok()
    }

    pub fn send_bytes(&self, data: Vec<u8>) -> bool {
        data.is_empty() || self.submit(TransportCommand::SendBytes(data), None)
    }

    pub fn send_user_bytes(&self, data: Vec<u8>, valid: Arc<AtomicBool>) -> bool {
        valid.load(Ordering::Acquire)
            && (data.is_empty() || self.submit(TransportCommand::SendBytes(data), Some(valid)))
    }

    pub async fn send_guarded(&self, data: Vec<u8>, valid: &Arc<AtomicBool>) -> bool {
        if !valid.load(Ordering::Acquire) {
            return false;
        }
        if data.is_empty() {
            return true;
        }
        let Ok(permit) = self
            .budget
            .clone()
            .acquire_many_owned(Self::cost(data.len()))
            .await
        else {
            return false;
        };
        valid.load(Ordering::Acquire)
            && self
                .tx
                .send(Queued {
                    command: TransportCommand::SendBytes(data),
                    valid: Some(valid.clone()),
                    _permit: Some(permit),
                })
                .is_ok()
    }

    pub fn resize(&self, cols: u16, rows: u16) -> bool {
        self.submit(TransportCommand::Resize { cols, rows }, None)
    }

    pub fn request_sftp(&self) -> bool {
        self.submit(TransportCommand::OpenSftp, None)
    }

    pub fn close(&self) {
        self.budget.close();
        let _ = self.tx.send(Queued {
            command: TransportCommand::Close,
            valid: None,
            _permit: None,
        });
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[tokio::test]
    async fn burst_is_ordered_and_read_only_revokes_queued_writes() {
        let (tx, mut rx) = TransportHandle::channel();
        for i in 0u32..4096 {
            assert!(tx.send_bytes(i.to_le_bytes().to_vec()));
        }
        let writable = Arc::new(AtomicBool::new(true));
        assert!(tx.send_guarded(vec![99], &writable).await);
        writable.store(false, Ordering::Release);
        assert!(!tx.send_guarded(vec![100], &writable).await);
        tx.close();
        for i in 0u32..4096 {
            assert!(
                matches!(rx.recv().await, Some(TransportCommand::SendBytes(b)) if b == i.to_le_bytes())
            );
        }
        assert!(matches!(rx.recv().await, Some(TransportCommand::Close)));
    }
}
