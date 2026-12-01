//! Edge Sensor Node gateway library.
//!
//! The pipeline for bytes arriving from a sensor node:
//!
//! ```text
//! serial bytes ─► stream::StreamDecoder ─► frame::decode ─► validate::check_bounds ─► monitor::LinkMonitor
//!                 (find SOF, resync,        (header, CRC,      (physical limits)          (seq gaps, restarts,
//!                  handle truncation)        reserved flags)                               stale link)
//! ```
//!
//! Everything here is pure, deterministic logic without I/O, so it is unit
//! tested on the host; the service binary (step 3) adds serial and TCP I/O.
//! The wire format is specified in `docs/frame-format.md`.

pub mod frame;
pub mod monitor;
pub mod stream;
pub mod validate;
