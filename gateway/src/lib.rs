//! Edge Sensor Node gateway library.
//!
//! The pipeline for bytes arriving from a sensor node:
//!
//! ```text
//! serial bytes ─► stream::StreamDecoder ─► frame::decode ─► monitor::LinkMonitor ─► validate::check_bounds
//!                 (find SOF, resync,        (header, CRC,      (seq gaps, restarts,     (physical limits)
//!                  handle truncation)        reserved flags)    stale link)
//! ```
//!
//! Pure, deterministic logic without I/O (unit-tested on the host):
//! `frame`, `stream`, `validate`, `monitor`, and `pipeline`, which combines
//! them into JSON-serialisable outputs.
//!
//! I/O for the service binary: `serial` (node link) and `publish` (TCP JSON
//! lines). The wire format is specified in `docs/frame-format.md`.

pub mod frame;
pub mod monitor;
pub mod pipeline;
pub mod publish;
pub mod serial;
pub mod stream;
pub mod validate;
