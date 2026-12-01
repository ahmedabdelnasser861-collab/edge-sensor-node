//! Health of the link to one sensor node: sequence gaps, duplicates, node
//! restarts and silence (stale link).
//!
//! `seq` in a frame is the sequence number of the *sample* the values belong
//! to, and the node sends one frame every N valid samples (default 10). So
//! the normal step between frames is `seq_step`, not 1. A larger step means
//! frames were lost on the link or samples were dropped on the node.
//!
//! Time is passed in by the caller (`now: Instant`) instead of being read
//! inside, so the stale detection is deterministic and unit-testable.

use std::time::{Duration, Instant};

use serde::Serialize;

use crate::frame::Measurement;

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub struct MonitorConfig {
    /// Expected `seq` increment between consecutive frames.
    pub seq_step: u16,
    /// Report the link as stale after this long without a valid frame.
    pub stale_after: Duration,
}

impl Default for MonitorConfig {
    fn default() -> Self {
        Self {
            seq_step: 10,
            stale_after: Duration::from_secs(3),
        }
    }
}

/// Serialised as `{"event":"seq_gap","expected":19,"received":29}` etc.
#[derive(Debug, Clone, Copy, PartialEq, Eq, Serialize)]
#[serde(tag = "event", rename_all = "snake_case")]
pub enum LinkEvent {
    /// First valid frame since the gateway started.
    FirstFrame { seq: u16 },
    /// `seq` advanced by something other than `seq_step`.
    SeqGap { expected: u16, received: u16 },
    /// The same frame (seq and time) arrived twice.
    Duplicate { seq: u16 },
    /// The node's uptime went backwards: it rebooted.
    NodeRestart { last_t_ms: u32, t_ms: u32 },
    /// No valid frame for at least `stale_after`.
    Stale { silent_ms: u64 },
    /// A valid frame arrived after the link was stale.
    Recovered { silent_ms: u64 },
}

impl LinkEvent {
    pub fn kind(&self) -> &'static str {
        match self {
            LinkEvent::FirstFrame { .. } => "first_frame",
            LinkEvent::SeqGap { .. } => "seq_gap",
            LinkEvent::Duplicate { .. } => "duplicate",
            LinkEvent::NodeRestart { .. } => "node_restart",
            LinkEvent::Stale { .. } => "stale",
            LinkEvent::Recovered { .. } => "recovered",
        }
    }
}

#[derive(Debug)]
pub struct LinkMonitor {
    cfg: MonitorConfig,
    started: Instant,
    last: Option<(u16, u32)>,
    last_rx: Option<Instant>,
    stale: bool,
}

impl LinkMonitor {
    pub fn new(cfg: MonitorConfig, now: Instant) -> Self {
        Self {
            cfg,
            started: now,
            last: None,
            last_rx: None,
            stale: false,
        }
    }

    pub fn is_stale(&self) -> bool {
        self.stale
    }

    /// Account for a valid frame received at `now`.
    pub fn on_frame(&mut self, m: &Measurement, now: Instant) -> Vec<LinkEvent> {
        let mut events = Vec::new();

        if self.stale {
            events.push(LinkEvent::Recovered {
                silent_ms: self.silent(now).as_millis() as u64,
            });
            self.stale = false;
        }

        match self.last {
            None => events.push(LinkEvent::FirstFrame { seq: m.seq }),
            Some((last_seq, last_t)) => {
                // Wrapping arithmetic: both counters wrap (seq at 2^16, t_ms
                // after ~49.7 days). A "negative" time difference means the
                // node's uptime restarted.
                let dt = m.t_ms.wrapping_sub(last_t);
                if m.seq == last_seq && dt == 0 {
                    events.push(LinkEvent::Duplicate { seq: m.seq });
                } else if dt > u32::MAX / 2 {
                    events.push(LinkEvent::NodeRestart {
                        last_t_ms: last_t,
                        t_ms: m.t_ms,
                    });
                } else {
                    let expected = last_seq.wrapping_add(self.cfg.seq_step);
                    if m.seq != expected {
                        events.push(LinkEvent::SeqGap {
                            expected,
                            received: m.seq,
                        });
                    }
                }
            }
        }

        self.last = Some((m.seq, m.t_ms));
        self.last_rx = Some(now);
        events
    }

    /// Call periodically; reports `Stale` once when the link goes silent.
    pub fn poll(&mut self, now: Instant) -> Option<LinkEvent> {
        let silent = self.silent(now);
        if !self.stale && silent >= self.cfg.stale_after {
            self.stale = true;
            return Some(LinkEvent::Stale {
                silent_ms: silent.as_millis() as u64,
            });
        }
        None
    }

    fn silent(&self, now: Instant) -> Duration {
        now.saturating_duration_since(self.last_rx.unwrap_or(self.started))
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn m(seq: u16, t_ms: u32) -> Measurement {
        Measurement {
            seq,
            t_ms,
            temp_cdeg: 2200,
            rh_cpct: 4500,
            flags: 0,
        }
    }

    fn ms(n: u64) -> Duration {
        Duration::from_millis(n)
    }

    #[test]
    fn regular_frames_produce_no_events_after_the_first() {
        let t0 = Instant::now();
        let mut mon = LinkMonitor::new(MonitorConfig::default(), t0);
        assert_eq!(
            mon.on_frame(&m(9, 900), t0),
            vec![LinkEvent::FirstFrame { seq: 9 }]
        );
        assert!(mon.on_frame(&m(19, 1900), t0 + ms(1000)).is_empty());
        assert!(mon.on_frame(&m(29, 2900), t0 + ms(2000)).is_empty());
    }

    #[test]
    fn lost_frame_is_a_seq_gap() {
        let t0 = Instant::now();
        let mut mon = LinkMonitor::new(MonitorConfig::default(), t0);
        mon.on_frame(&m(9, 900), t0);
        assert_eq!(
            mon.on_frame(&m(29, 2900), t0 + ms(2000)),
            vec![LinkEvent::SeqGap {
                expected: 19,
                received: 29
            }]
        );
        // The monitor continues from the new value.
        assert!(mon.on_frame(&m(39, 3900), t0 + ms(3000)).is_empty());
    }

    #[test]
    fn seq_wraps_around_without_a_gap() {
        let t0 = Instant::now();
        let mut mon = LinkMonitor::new(MonitorConfig::default(), t0);
        mon.on_frame(&m(65529, 1_000_000), t0);
        // 65529 + 10 = 65539 = 3 (mod 65536)
        assert!(mon.on_frame(&m(3, 1_001_000), t0 + ms(1000)).is_empty());
    }

    #[test]
    fn duplicate_frame_is_reported() {
        let t0 = Instant::now();
        let mut mon = LinkMonitor::new(MonitorConfig::default(), t0);
        mon.on_frame(&m(9, 900), t0);
        assert_eq!(
            mon.on_frame(&m(9, 900), t0),
            vec![LinkEvent::Duplicate { seq: 9 }]
        );
    }

    #[test]
    fn uptime_going_backwards_is_a_node_restart() {
        let t0 = Instant::now();
        let mut mon = LinkMonitor::new(MonitorConfig::default(), t0);
        mon.on_frame(&m(29, 2900), t0);
        assert_eq!(
            mon.on_frame(&m(9, 900), t0 + ms(5000)),
            vec![LinkEvent::NodeRestart {
                last_t_ms: 2900,
                t_ms: 900
            }]
        );
    }

    #[test]
    fn uptime_wrap_after_49_days_is_not_a_restart() {
        let t0 = Instant::now();
        let mut mon = LinkMonitor::new(MonitorConfig::default(), t0);
        mon.on_frame(&m(9, u32::MAX - 500), t0);
        // +1000 ms wraps the u32 millisecond counter
        assert!(mon.on_frame(&m(19, 499), t0 + ms(1000)).is_empty());
    }

    #[test]
    fn silence_reports_stale_once_then_recovered() {
        let t0 = Instant::now();
        let mut mon = LinkMonitor::new(MonitorConfig::default(), t0);
        mon.on_frame(&m(9, 900), t0);

        assert_eq!(mon.poll(t0 + ms(2999)), None);
        assert_eq!(
            mon.poll(t0 + ms(3000)),
            Some(LinkEvent::Stale { silent_ms: 3000 })
        );
        assert_eq!(mon.poll(t0 + ms(9000)), None, "reported only once");
        assert!(mon.is_stale());

        let ev = mon.on_frame(&m(19, 1900), t0 + ms(10_000));
        assert_eq!(ev, vec![LinkEvent::Recovered { silent_ms: 10_000 }]);
        assert!(!mon.is_stale());
    }

    #[test]
    fn no_frame_at_all_after_start_is_stale() {
        let t0 = Instant::now();
        let mut mon = LinkMonitor::new(MonitorConfig::default(), t0);
        assert_eq!(
            mon.poll(t0 + ms(3000)),
            Some(LinkEvent::Stale { silent_ms: 3000 })
        );
    }
}
