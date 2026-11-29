//! ICY framing belongs to the HTTP response, outside the audio demuxer. Keep
//! partial metadata across Pending/short reads and never expose it as audio.
use reqwest::header::HeaderMap;
use std::{
    io,
    pin::Pin,
    task::{Context, Poll},
};
use tokio::io::{AsyncRead, ReadBuf};

#[derive(Clone, Copy, Default)]
pub(super) struct IcyInfo {
    pub live: bool,
    pub metaint: Option<u64>,
}
impl IcyInfo {
    pub fn from_headers(headers: &HeaderMap) -> io::Result<Self> {
        let live = headers.keys().any(|name| name.as_str().starts_with("icy-"));
        let mut metaint = None;
        for value in headers.get_all("icy-metaint") {
            let value = value
                .to_str()
                .ok()
                .map(str::trim)
                .filter(|s| !s.is_empty() && s.bytes().all(|b| b.is_ascii_digit()))
                .and_then(|s| s.parse::<u64>().ok())
                .filter(|v| *v > 0)
                .ok_or_else(|| io::Error::new(io::ErrorKind::InvalidData, "Invalid icy-metaint"))?;
            if metaint.is_some_and(|old| old != value) {
                return Err(io::Error::new(
                    io::ErrorKind::InvalidData,
                    "Conflicting icy-metaint headers",
                ));
            }
            metaint = Some(value);
        }
        Ok(Self { live, metaint })
    }
}

pub(super) struct IcyReader<R> {
    inner: R,
    interval: u64,
    audio_left: u64,
    metadata_left: usize,
}
impl<R> IcyReader<R> {
    pub fn new(inner: R, interval: u64) -> Self {
        Self {
            inner,
            interval,
            audio_left: interval,
            metadata_left: 0,
        }
    }
}
impl<R: AsyncRead + Unpin> AsyncRead for IcyReader<R> {
    fn poll_read(
        self: Pin<&mut Self>,
        cx: &mut Context<'_>,
        output: &mut ReadBuf<'_>,
    ) -> Poll<io::Result<()>> {
        let this = self.get_mut();
        if output.remaining() == 0 {
            return Poll::Ready(Ok(()));
        }
        loop {
            if this.metadata_left > 0 {
                // The one-byte ICY length permits at most 255*16 bytes. Discard
                // bounded pieces without allocating from a server-supplied interval.
                let mut scratch = [0; 512];
                let count = this.metadata_left.min(scratch.len());
                let mut buf = ReadBuf::new(&mut scratch[..count]);
                match Pin::new(&mut this.inner).poll_read(cx, &mut buf) {
                    Poll::Pending => return Poll::Pending,
                    Poll::Ready(Err(error)) => return Poll::Ready(Err(error)),
                    Poll::Ready(Ok(())) => {}
                }
                if buf.filled().is_empty() {
                    return Poll::Ready(Err(io::Error::new(
                        io::ErrorKind::InvalidData,
                        "Truncated ICY metadata block",
                    )));
                }
                this.metadata_left -= buf.filled().len();
            } else if this.audio_left == 0 {
                let mut byte = [0];
                let mut buf = ReadBuf::new(&mut byte);
                match Pin::new(&mut this.inner).poll_read(cx, &mut buf) {
                    Poll::Pending => return Poll::Pending,
                    Poll::Ready(Err(error)) => return Poll::Ready(Err(error)),
                    Poll::Ready(Ok(())) => {}
                }
                if buf.filled().is_empty() {
                    return Poll::Ready(Ok(()));
                }
                this.metadata_left = usize::from(byte[0]) * 16;
                this.audio_left = this.interval;
            } else {
                let count = this.audio_left.min(output.remaining() as u64) as usize;
                let mut limited = output.take(count);
                match Pin::new(&mut this.inner).poll_read(cx, &mut limited) {
                    Poll::Pending => return Poll::Pending,
                    Poll::Ready(Err(error)) => return Poll::Ready(Err(error)),
                    Poll::Ready(Ok(())) => {}
                }
                let read = limited.filled().len();
                this.audio_left -= read as u64;
                // take() borrows initialized storage without advancing the outer buffer.
                unsafe {
                    output.assume_init(read);
                }
                output.advance(read);
                return Poll::Ready(Ok(()));
            }
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use tokio::io::AsyncReadExt;

    struct Fragmented {
        bytes: std::io::Cursor<Vec<u8>>,
        pending: bool,
    }
    impl AsyncRead for Fragmented {
        fn poll_read(
            mut self: Pin<&mut Self>,
            cx: &mut Context<'_>,
            out: &mut ReadBuf<'_>,
        ) -> Poll<io::Result<()>> {
            if !self.pending {
                self.pending = true;
                cx.waker().wake_by_ref();
                return Poll::Pending;
            }
            self.pending = false;
            let mut byte = [0];
            let read = std::io::Read::read(&mut self.bytes, &mut byte)?;
            if read > 0 {
                out.put_slice(&byte[..read]);
            }
            Poll::Ready(Ok(()))
        }
    }
    #[test]
    fn icy_metadata_survives_pending_and_single_byte_reads() {
        let rt = tokio::runtime::Builder::new_current_thread()
            .build()
            .unwrap();
        rt.block_on(async {
            for interval in [1, 3, 16000] {
                let audio: Vec<_> = (0..interval * 3 + 2).map(|n| n as u8).collect();
                let mut wire = Vec::new();
                for (index, chunk) in audio.chunks(interval).enumerate() {
                    wire.extend_from_slice(chunk);
                    if chunk.len() == interval {
                        let blocks = [0, 1, 255][index % 3];
                        wire.push(blocks);
                        wire.extend(std::iter::repeat_n(0xff, usize::from(blocks) * 16));
                    }
                }
                let source = Fragmented {
                    bytes: std::io::Cursor::new(wire),
                    pending: false,
                };
                let mut reader = IcyReader::new(source, interval as u64);
                assert_eq!(reader.read(&mut []).await.unwrap(), 0);
                let mut output = Vec::new();
                reader.read_to_end(&mut output).await.unwrap();
                assert_eq!(output, audio);
            }
        });
    }
    #[test]
    fn icy_truncated_metadata_is_an_error_not_audio_or_eof() {
        let rt = tokio::runtime::Builder::new_current_thread()
            .build()
            .unwrap();
        rt.block_on(async {
            let source = Fragmented {
                bytes: std::io::Cursor::new(vec![b'a', 1, b'x']),
                pending: false,
            };
            let mut reader = IcyReader::new(source, 1);
            let mut output = Vec::new();
            let error = reader.read_to_end(&mut output).await.unwrap_err();
            assert_eq!(error.kind(), io::ErrorKind::InvalidData);
            assert_eq!(output, b"a");
        });
    }
    #[test]
    fn icy_headers_are_explicit_and_interval_is_validated() {
        let mut headers = HeaderMap::new();
        headers.insert("transfer-encoding", "chunked".parse().unwrap());
        headers.insert("content-type", "audio/mpeg".parse().unwrap());
        assert!(!IcyInfo::from_headers(&headers).unwrap().live);
        headers.insert("icy-metadata", "1".parse().unwrap());
        let info = IcyInfo::from_headers(&headers).unwrap();
        assert!(info.live && info.metaint.is_none());
        for interval in ["", "0", "-1", "abc", "18446744073709551616"] {
            headers.insert("icy-metaint", interval.parse().unwrap());
            assert!(IcyInfo::from_headers(&headers).is_err(), "{interval}");
        }
        headers.insert("icy-metaint", " 16000 ".parse().unwrap());
        assert_eq!(
            IcyInfo::from_headers(&headers).unwrap().metaint,
            Some(16000)
        );
        headers.append("icy-metaint", "8000".parse().unwrap());
        assert!(IcyInfo::from_headers(&headers).is_err());
    }
}
