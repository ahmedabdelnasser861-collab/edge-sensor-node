//! The gateway's processing core: bytes in, JSON-serialisable outputs out.
//!
//! ```text
//! bytes ─► StreamDecoder ─► frame errors: counted (reported in "stats")
//!                       └─► valid frame ─► LinkMonitor (seq, restart, stale) ─► "event"
//!                                      └─► bounds check ─► ok:     "measurement"
//!                                                      └─► failed: "rejected"
//! ```
//!
//! No I/O and no clock reads: the caller passes `now` (monotonic, for the
//! link monitor and stats timing) and `wall` (Unix time for timestamps), so
//! the whole service logic is unit-testable.

use std::collections::BTreeMap;
use std::time::{Duration, Instant, SystemTime, UNIX_EPOCH};

use serde::Serialize;

use crate::frame::Measurement;
use crate::monitor::{LinkEvent, LinkMonitor, MonitorConfig};
use crate::stream::StreamDecoder;
use crate::validate::{Bounds, check_bounds};

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub struct Config {
    pub bounds: Bounds,
    pub monitor: MonitorConfig,
    /// Emit a "stats" output this often.
    pub stats_interval: Duration,
}

impl Default for Config {
    fn default() -> Self {
        Self {
            bounds: Bounds::default(),
            monitor: MonitorConfig::default(),
            stats_interval: Duration::from_secs(10),
        }
    }
}

/// One line of the gateway's JSON output, tagged with `"type"`.
#[derive(Debug, Clone, PartialEq, Serialize)]
#[serde(tag = "type", rename_all = "snake_case")]
pub enum Output {
    /// A valid, plausible measurement.
    Measurement {
        seq: u16,
        t_ms: u32,
        temp_c: f64,
        rh_pct: f64,
        flags: Vec<&'static str>,
        /// Gateway receive time, Unix epoch milliseconds.
        rx_unix_ms: u64,
    },
    /// A well-formed frame whose values failed the bounds check.
    Rejected {
        reason: &'static str,
        detail: String,
        seq: u16,
    },
    /// Link health event (seq gap, restart, stale, ...).
    Event(LinkEvent),
    /// Periodic counters.
    Stats(Stats),
}

#[derive(Debug, Clone, Default, PartialEq, Eq, Serialize)]
pub struct Stats {
    pub bytes_in: u64,
    pub skipped_bytes: u64,
    pub frames_ok: u64,
    /// Candidates rejected by the frame checks, by reason (crc, len, ...).
    pub frame_errors: BTreeMap<&'static str, u64>,
    pub bounds_rejected: u64,
    pub link_stale: bool,
}

#[derive(Debug)]
pub struct Pipeline {
    cfg: Config,
    decoder: StreamDecoder,
    monitor: LinkMonitor,
    frame_errors: BTreeMap<&'static str, u64>,
    bounds_rejected: u64,
    last_stats: Instant,
}

impl Pipeline {
    pub fn new(cfg: Config, now: Instant) -> Self {
        Self {
            cfg,
            decoder: StreamDecoder::new(),
            monitor: LinkMonitor::new(cfg.monitor, now),
            frame_errors: BTreeMap::new(),
            bounds_rejected: 0,
            last_stats: now,
        }
    }

    /// Process received bytes.
    pub fn on_bytes(&mut self, data: &[u8], now: Instant, wall: SystemTime) -> Vec<Output> {
        let mut out = Vec::new();
        for item in self.decoder.feed(data) {
            match item {
                Ok(m) => self.on_frame(&m, now, wall, &mut out),
                Err(e) => *self.frame_errors.entry(e.kind()).or_default() += 1,
            }
        }
        out
    }

    /// Call periodically (also when no bytes arrive): stale detection and
    /// periodic stats.
    pub fn on_tick(&mut self, now: Instant) -> Vec<Output> {
        let mut out = Vec::new();
        if let Some(ev) = self.monitor.poll(now) {
            out.push(Output::Event(ev));
        }
        if now.saturating_duration_since(self.last_stats) >= self.cfg.stats_interval {
            self.last_stats = now;
            out.push(Output::Stats(self.stats()));
        }
        out
    }

    /// The link was closed and reopened: a half-received frame is lost.
    pub fn on_reconnect(&mut self) {
        self.decoder.clear();
    }

    pub fn stats(&self) -> Stats {
        let s = self.decoder.stats();
        Stats {
            bytes_in: s.bytes_in,
            skipped_bytes: s.skipped_bytes,
            frames_ok: s.frames,
            frame_errors: self.frame_errors.clone(),
            bounds_rejected: self.bounds_rejected,
            link_stale: self.monitor.is_stale(),
        }
    }

    fn on_frame(&mut self, m: &Measurement, now: Instant, wall: SystemTime, out: &mut Vec<Output>) {
        // A frame with a valid CRC proves the link and the node are alive,
        // even if its values are implausible, so the monitor sees every frame.
        out.extend(self.monitor.on_frame(m, now).into_iter().map(Output::Event));

        match check_bounds(m, &self.cfg.bounds) {
            Ok(()) => out.push(Output::Measurement {
                seq: m.seq,
                t_ms: m.t_ms,
                temp_c: m.temp_c(),
                rh_pct: m.rh_pct(),
                flags: m.flag_names(),
                rx_unix_ms: unix_ms(wall),
            }),
            Err(e) => {
                self.bounds_rejected += 1;
                out.push(Output::Rejected {
                    reason: e.kind(),
                    detail: e.to_string(),
                    seq: m.seq,
                });
            }
        }
    }
}

fn unix_ms(t: SystemTime) -> u64 {
    t.duration_since(UNIX_EPOCH)
        .map(|d| d.as_millis() as u64)
        .unwrap_or(0)
}
