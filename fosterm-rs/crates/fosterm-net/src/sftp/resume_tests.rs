//! Exercise the actual SFTP v3 packet path through two independent duplex connections.
use super::*;
use russh_sftp::protocol::{Attrs, Data, FileAttributes, Handle, SftpHandle, SftpString, Status};

#[derive(Default)]
struct Disk {
    bytes: Vec<u8>,
    first_read: Option<u64>,
    first_write: Option<u64>,
    committed: bool,
}

struct Server {
    disk: Arc<std::sync::Mutex<Disk>>,
    interrupt: bool,
}

const CUTOFF: u64 = 256 * 1024;
type Reply<T> = std::result::Result<T, StatusCode>;
fn ok(id: u32) -> Reply<Status> {
    Ok(Status {
        id,
        status_code: StatusCode::Ok,
        error_message: String::new(),
        language_tag: String::new(),
    })
}
impl russh_sftp::server::Handler for Server {
    type Error = StatusCode;
    fn unimplemented(&self) -> StatusCode {
        StatusCode::OpUnsupported
    }

    async fn open(
        &mut self,
        id: u32,
        path: SftpString,
        flags: OpenFlags,
        _: FileAttributes,
    ) -> Reply<Handle> {
        if flags.contains(OpenFlags::EXCLUDE) && !self.disk.lock().unwrap().bytes.is_empty() {
            return Err(StatusCode::Failure);
        }
        Ok(Handle {
            id,
            handle: path.into(),
        })
    }

    async fn close(&mut self, id: u32, _: SftpHandle) -> Reply<Status> {
        ok(id)
    }

    async fn stat(&mut self, id: u32, path: SftpString) -> Reply<Attrs> {
        let disk = self.disk.lock().unwrap();
        if path == "upload" && !disk.committed {
            return Err(StatusCode::NoSuchFile);
        }
        let mut attrs = FileAttributes::empty();
        attrs.permissions = Some(0o100644);
        attrs.size = Some(disk.bytes.len() as u64);
        attrs.mtime = Some(123);
        attrs.atime = Some(123);
        Ok(Attrs { id, attrs })
    }
    async fn lstat(&mut self, id: u32, path: SftpString) -> Reply<Attrs> {
        self.stat(id, path).await
    }

    async fn read(&mut self, id: u32, _: SftpHandle, offset: u64, len: u32) -> Reply<Data> {
        if self.interrupt && offset >= CUTOFF {
            return Err(StatusCode::ConnectionLost);
        }
        let mut disk = self.disk.lock().unwrap();
        disk.first_read.get_or_insert(offset);
        let pos = offset as usize;
        if pos >= disk.bytes.len() {
            return Err(StatusCode::Eof);
        }
        Ok(Data {
            id,
            data: disk.bytes[pos..disk.bytes.len().min(pos + len as usize)].to_vec(),
        })
    }

    async fn write(&mut self, id: u32, _: SftpHandle, offset: u64, data: Vec<u8>) -> Reply<Status> {
        if self.interrupt && offset >= CUTOFF {
            return Err(StatusCode::ConnectionLost);
        }
        let mut disk = self.disk.lock().unwrap();
        disk.first_write.get_or_insert(offset);
        if offset != disk.bytes.len() as u64 {
            return Err(StatusCode::Failure);
        }
        disk.bytes.extend(data);
        ok(id)
    }

    async fn rename(&mut self, id: u32, _: SftpString, _: SftpString) -> Reply<Status> {
        self.disk.lock().unwrap().committed = true;
        ok(id)
    }
}

async fn connect(disk: Arc<std::sync::Mutex<Disk>>, interrupt: bool) -> SftpClientHandle {
    let (client, server) = tokio::io::duplex(512 * 1024);
    russh_sftp::server::run(server, Server { disk, interrupt }).await;
    let session = SftpSession::new(client).await.unwrap();
    session.set_timeout(3);
    SftpClientHandle::new(session)
}

#[tokio::test]
async fn resume_through_new_sftp_connection_in_both_directions() {
    let dir = std::env::temp_dir().join(Uuid::new_v4().to_string());
    std::fs::create_dir(&dir).unwrap();
    let local = dir.join("download");
    let expected: Vec<_> = (0..710_333).map(|n| (n % 251) as u8).collect();
    let disk = Arc::new(std::sync::Mutex::new(Disk {
        bytes: expected.clone(),
        ..Default::default()
    }));
    let mut checkpoint = TransferResume::default();
    for interrupt in [true, false] {
        let client = connect(disk.clone(), interrupt).await;
        let (tx, mut rx) = mpsc::unbounded_channel();
        let result = client
            .download_file(
                "test".into(),
                &mut checkpoint,
                "source",
                &local,
                false,
                TransferControl::new(),
                tx,
                Arc::new(|| {}),
            )
            .await;
        if interrupt {
            assert!(result.is_err());
            assert!(!local.exists());
            assert!(checkpoint.local.as_ref().unwrap().written > TRANSFER_CHUNK_SIZE as u64);
            // A changed source must not be joined onto an older partial download.
            let client = connect(disk.clone(), false).await;
            let (tx, _) = mpsc::unbounded_channel();
            disk.lock().unwrap().bytes.push(0);
            assert!(client
                .download_file(
                    "test".into(),
                    &mut checkpoint,
                    "source",
                    &local,
                    false,
                    TransferControl::new(),
                    tx,
                    Arc::new(|| {})
                )
                .await
                .is_err());
            assert!(!local.exists());
            disk.lock().unwrap().bytes.pop();
            disk.lock().unwrap().first_read = None;
        } else {
            result.unwrap();
            assert!(rx.recv().await.unwrap().transferred > 0);
            assert!(disk.lock().unwrap().first_read.unwrap() > 0);
            assert_eq!(std::fs::read(&local).unwrap(), expected);
        }
    }
    let mut checkpoint = TransferResume::default();
    let disk = Arc::new(std::sync::Mutex::new(Disk::default()));
    for interrupt in [true, false] {
        let client = connect(disk.clone(), interrupt).await;
        let (tx, _) = mpsc::unbounded_channel();
        let result = client
            .upload_file(
                "test".into(),
                &mut checkpoint,
                &local,
                "upload",
                false,
                TransferControl::new(),
                tx,
                Arc::new(|| {}),
            )
            .await;
        let mut state = disk.lock().unwrap();
        if interrupt {
            assert!(result.is_err());
            assert!(!state.committed);
            assert!(!state.bytes.is_empty());
            state.first_write = None;
        } else {
            result.unwrap();
            assert!(state.first_write.unwrap() > 0);
            assert!(state.committed);
            assert_eq!(state.bytes, expected);
        }
    }
    std::fs::remove_dir_all(dir).unwrap();
}
