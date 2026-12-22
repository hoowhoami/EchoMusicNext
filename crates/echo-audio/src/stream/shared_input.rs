//! A finite stem container is fetched once per preparation. Only background
//! demuxers touch this store. The last reader/source snapshot releases it.
use super::{ReadSeek, StreamOptions, open_decoder_input};
use ffmpeg_audio::core::http_startup::HttpStartupBudget;
use std::io::{self, Read, Seek, SeekFrom, Write};
use std::sync::atomic::{AtomicBool, Ordering};
use std::sync::{Arc, Mutex};
use std::time::Duration;
use tempfile::{SpooledTempFile, spooled_tempfile};

const MEMORY_LIMIT: usize = 4 * 1024 * 1024;
const MAX_BYTES: u64 = 128 * 1024 * 1024;

pub(crate) struct SharedInput {
    data: Mutex<SpooledTempFile>,
    len: u64,
}

impl SharedInput {
    pub(crate) fn download(
        url: &str,
        interrupt: Arc<AtomicBool>,
        options: &StreamOptions,
    ) -> Result<Arc<Self>, String> {
        let mut options = options.clone();
        let budget =
            HttpStartupBudget::new(options.network_timeout.min(Duration::from_secs(8)), None);
        options.startup_budget = Some(budget.clone());
        let mut input = open_decoder_input(url, interrupt.clone(), &options)?;
        let expected = input.input_options.byte_length;
        if input.input_options.live || expected.is_some_and(|len| len > MAX_BYTES) {
            return Err("invalid stem container length or live input".into());
        }
        // Small files stay in RAM. Oversized input rolls to an anonymous file,
        // including the prefix, without allocating a second full-file buffer.
        let mut data = spooled_tempfile(MEMORY_LIMIT);
        let mut len = 0;
        let mut block = [0; 64 * 1024];
        loop {
            if interrupt.load(Ordering::Acquire) {
                return Err("stem download cancelled".into());
            }
            let count = input.source.read(&mut block).map_err(|e| e.to_string())?;
            if count == 0 {
                break;
            }
            len += count as u64;
            if len > MAX_BYTES {
                return Err("stem container exceeds limit".into());
            }
            data.write_all(&block[..count]).map_err(|e| e.to_string())?;
        }
        if len == 0 || expected.is_some_and(|size| size != len) || budget.remaining().is_zero() {
            return Err("incomplete stem download".into());
        }
        budget.complete();
        Ok(Arc::new(Self {
            data: Mutex::new(data),
            len,
        }))
    }

    pub(crate) fn reader(self: &Arc<Self>, interrupt: Arc<AtomicBool>) -> Box<dyn ReadSeek> {
        Box::new(Reader {
            input: self.clone(),
            interrupt,
            pos: 0,
        })
    }
}

struct Reader {
    input: Arc<SharedInput>,
    interrupt: Arc<AtomicBool>,
    pos: u64,
}

impl Reader {
    fn check(&self) -> io::Result<()> {
        if self.interrupt.load(Ordering::Acquire) {
            return Err(io::Error::new(
                io::ErrorKind::Interrupted,
                "stem reader cancelled",
            ));
        }
        Ok(())
    }
}

impl Read for Reader {
    fn read(&mut self, buf: &mut [u8]) -> io::Result<usize> {
        self.check()?;
        if self.pos >= self.input.len {
            return Ok(0);
        }
        let mut data = self
            .input
            .data
            .lock()
            .map_err(|_| io::Error::other("stem storage poisoned"))?;
        data.seek(SeekFrom::Start(self.pos))?;
        let count = data.read(buf)?;
        self.pos += count as u64;
        Ok(count)
    }
}

impl Seek for Reader {
    fn seek(&mut self, from: SeekFrom) -> io::Result<u64> {
        self.check()?;
        self.pos = match from {
            SeekFrom::Start(offset) => Some(offset),
            SeekFrom::Current(delta) => self.pos.checked_add_signed(delta),
            SeekFrom::End(delta) => self.input.len.checked_add_signed(delta),
        }
        .ok_or_else(|| io::Error::new(io::ErrorKind::InvalidInput, "invalid stem seek"))?;
        Ok(self.pos)
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn spilled_container_preserves_cursors_and_releases_the_final_snapshot() {
        let mut data = spooled_tempfile(MEMORY_LIMIT);
        data.write_all(&vec![1; MEMORY_LIMIT]).unwrap();
        assert!(!data.is_rolled());
        data.write_all(&[2, 3]).unwrap();
        assert!(data.is_rolled());
        let input = Arc::new(SharedInput {
            data: Mutex::new(data),
            len: MEMORY_LIMIT as u64 + 2,
        });
        let lifetime = Arc::downgrade(&input);
        let mut first = input.reader(Arc::default());
        let mut second = input.reader(Arc::default());
        drop(input);
        first.seek(SeekFrom::End(-2)).unwrap();
        let mut pair = [0; 2];
        second.read_exact(&mut pair).unwrap();
        assert_eq!(pair, [1, 1]);
        drop(second);
        first.read_exact(&mut pair).unwrap();
        assert_eq!(pair, [2, 3]);
        assert!(first.seek(SeekFrom::Start(0)).is_ok());
        assert!(first.seek(SeekFrom::Current(-1)).is_err());
        drop(first);
        assert!(lifetime.upgrade().is_none());
    }
}
