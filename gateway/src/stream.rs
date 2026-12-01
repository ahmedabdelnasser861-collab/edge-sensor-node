//! Turn an arbitrary byte stream (as delivered by a serial port: any chunk
//! size, possible garbage, lost or corrupted bytes) into frames.
//!
//! Resynchronisation rule (docs/frame-format.md, "Receiver rules"):
//! search for `A5 5A`; accept a candidate only if the header, CRC and flags
//! are valid; on any failure drop exactly ONE byte and search again. Dropping
//! a whole frame length instead would lose a real frame that starts inside a
//! false candidate.
//!
//! Invariant (checked by the tests):
//! `bytes_in == skipped_bytes + 18 * frames + pending()`.

use crate::frame::{self, FRAME_LEN, FrameError, HEADER_LEN, Measurement, SOF};

/// Counters since the decoder was created.
#[derive(Debug, Clone, Copy, Default, PartialEq, Eq)]
pub struct StreamStats {
    /// All bytes pushed into the decoder.
    pub bytes_in: u64,
    /// Bytes discarded while searching for a valid frame.
    pub skipped_bytes: u64,
    /// Valid frames returned.
    pub frames: u64,
    /// Candidates starting with `A5 5A` that failed a check.
    pub rejected: u64,
}

#[derive(Debug, Default)]
pub struct StreamDecoder {
    buf: Vec<u8>,
    stats: StreamStats,
}

impl StreamDecoder {
    pub fn new() -> Self {
        Self::default()
    }

    /// Append received bytes. Call [`next_item`](Self::next_item) until it
    /// returns `None` to drain the decoded frames.
    pub fn push(&mut self, data: &[u8]) {
        self.stats.bytes_in += data.len() as u64;
        self.buf.extend_from_slice(data);
    }

    /// Next decoded frame or rejected candidate, or `None` if more bytes are
    /// needed.
    pub fn next_item(&mut self) -> Option<Result<Measurement, FrameError>> {
        // 1. Align the buffer on a start-of-frame.
        match find_sof(&self.buf) {
            Some(0) => {}
            Some(i) => self.skip(i),
            None => {
                // Keep a trailing 0xA5: it may be the first half of the next SOF.
                let keep = usize::from(self.buf.last() == Some(&SOF[0]));
                self.skip(self.buf.len() - keep);
                return None;
            }
        }

        // 2. Reject a false SOF as soon as the header is visible.
        if self.buf.len() < HEADER_LEN {
            return None;
        }
        if let Err(e) = frame::check_header(&self.buf) {
            return Some(self.reject(e));
        }

        // 3. Wait for the rest of a truncated frame.
        if self.buf.len() < FRAME_LEN {
            return None;
        }

        // 4. Full candidate: CRC and flags.
        match frame::decode(&self.buf[..FRAME_LEN]) {
            Ok(m) => {
                self.buf.drain(..FRAME_LEN);
                self.stats.frames += 1;
                Some(Ok(m))
            }
            Err(e) => Some(self.reject(e)),
        }
    }

    /// Push bytes and return everything that can be decoded from them.
    pub fn feed(&mut self, data: &[u8]) -> Vec<Result<Measurement, FrameError>> {
        self.push(data);
        std::iter::from_fn(|| self.next_item()).collect()
    }

    /// Discard a partially received frame, e.g. after the link was
    /// reopened: its rest will never arrive. Counted as skipped bytes.
    pub fn clear(&mut self) {
        self.skip(self.buf.len());
    }

    /// Bytes buffered while waiting for the rest of a frame.
    pub fn pending(&self) -> usize {
        self.buf.len()
    }

    pub fn stats(&self) -> StreamStats {
        self.stats
    }

    fn skip(&mut self, n: usize) {
        self.buf.drain(..n);
        self.stats.skipped_bytes += n as u64;
    }

    fn reject(&mut self, e: FrameError) -> Result<Measurement, FrameError> {
        self.skip(1); // resync: drop one byte only
        self.stats.rejected += 1;
        Err(e)
    }
}

fn find_sof(buf: &[u8]) -> Option<usize> {
    buf.windows(2).position(|w| w == SOF)
}
