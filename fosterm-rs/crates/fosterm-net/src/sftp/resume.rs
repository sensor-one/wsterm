//! Checkpoints are scoped to one queue item, never discovered by looking for
//! somebody else's .part file. Only the item's worker may hold a mutable checkpoint.
use super::*;
use std::time::SystemTime;
use tokio::io::{AsyncRead, AsyncSeek, AsyncSeekExt, SeekFrom};

#[derive(Debug, Default)]
pub struct TransferResume {
    pub(super) local: Option<LocalPart>,
    pub(super) remote: Option<RemotePart>,
    pub(super) published: bool,
}

#[derive(Debug)]
pub(super) struct LocalPart {
    pub path: PathBuf,
    pub source: (Option<u64>, Option<u32>),
    pub written: u64,
    pub modified: Option<SystemTime>,
}

impl LocalPart {
    pub fn matches(&self, attrs: &std::fs::Metadata) -> bool {
        attrs.is_file() && attrs.len() == self.written && attrs.modified().ok() == self.modified
    }
}

impl Drop for LocalPart {
    fn drop(&mut self) {
        if std::fs::symlink_metadata(&self.path).is_ok_and(|m| self.matches(&m)) {
            let _ = std::fs::remove_file(&self.path);
        }
    }
}

#[derive(Debug)]
pub(super) struct RemotePart {
    pub path: String,
    pub source: (u64, Option<SystemTime>),
}

// Check the overlap before either writer is allowed to continue at a nonzero
// offset. This also catches restarts with coarse or missing server timestamps.
pub(super) async fn align<A, B>(
    left: &mut A,
    right: &mut B,
    offset: u64,
    total: Option<u64>,
) -> Result<()>
where
    A: AsyncRead + AsyncSeek + Unpin,
    B: AsyncRead + AsyncSeek + Unpin,
{
    if total.is_some_and(|size| offset > size) {
        return Err(anyhow!("partial file exceeds source size"));
    }
    let start = offset.saturating_sub(TRANSFER_CHUNK_SIZE as u64);
    let mut a = vec![0; (offset - start) as usize];
    let mut b = vec![0; a.len()];
    left.seek(SeekFrom::Start(start)).await?;
    right.seek(SeekFrom::Start(start)).await?;
    left.read_exact(&mut a).await?;
    right.read_exact(&mut b).await?;
    if a != b {
        return Err(anyhow!(
            "partial file no longer matches source; start a new transfer"
        ));
    }
    Ok(())
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::io::Cursor;
    #[tokio::test]
    async fn verifies_boundary_and_continues_at_offset() {
        let mut src = Cursor::new(vec![12; 200_000]);
        let mut dest = Cursor::new(vec![12; 130_000]);
        align(&mut src, &mut dest, 130_000, Some(200_000))
            .await
            .unwrap();
        assert_eq!(tokio::io::copy(&mut src, &mut dest).await.unwrap(), 70_000);
        assert_eq!(src.get_ref(), dest.get_ref());
        dest.get_mut()[129_999] = 0;
        assert!(align(&mut src, &mut dest, 130_000, Some(200_000))
            .await
            .is_err());
        assert!(align(&mut src, &mut dest, 200_001, Some(200_000))
            .await
            .is_err());
    }
}
