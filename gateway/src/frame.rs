//! Measurement frame v1: encode, decode and CRC (see `docs/frame-format.md`).
//!
//! ```text
//! off size field
//!  0   2   SOF      0xA5 0x5A
//!  2   1   version  1
//!  3   1   type     1 = measurement
//!  4   1   len      11 (payload length)
//!  5   2   seq      u16 LE
//!  7   4   t_ms     u32 LE
//! 11   2   temp     i16 LE, 0.01 °C
//! 13   2   rh       u16 LE, 0.01 %RH
//! 15   1   flags    u8
//! 16   2   crc      u16 LE, CRC-16/CCITT-FALSE over bytes 2..=15
//! ```
//!
//! The checks run in the same order as the C decoder (`lib/frame.c`), so both
//! implementations reject the same input for the same reason.

use std::fmt;

pub const SOF: [u8; 2] = [0xA5, 0x5A];
pub const VERSION: u8 = 1;
pub const TYPE_MEASUREMENT: u8 = 1;
pub const HEADER_LEN: usize = 5;
pub const PAYLOAD_LEN: u8 = 11;
pub const FRAME_LEN: usize = 18;

/// Flag bits (byte 15).
pub mod flags {
    pub const FILTER_WARMUP: u8 = 0x01;
    pub const SENSOR_ERROR: u8 = 0x02;
    pub const QUEUE_DROP: u8 = 0x04;
    pub const WDT_EXPIRED: u8 = 0x08;
    /// Bits 4..7 are reserved and must be zero.
    pub const KNOWN: u8 = 0x0F;

    pub(crate) const NAMES: [(u8, &str); 4] = [
        (FILTER_WARMUP, "filter_warmup"),
        (SENSOR_ERROR, "sensor_error"),
        (QUEUE_DROP, "queue_drop"),
        (WDT_EXPIRED, "wdt_expired"),
    ];
}

/// Content of a measurement frame, in wire units.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub struct Measurement {
    pub seq: u16,
    pub t_ms: u32,
    /// Temperature in 0.01 °C.
    pub temp_cdeg: i16,
    /// Relative humidity in 0.01 %RH.
    pub rh_cpct: u16,
    pub flags: u8,
}

impl Measurement {
    pub fn temp_c(&self) -> f64 {
        f64::from(self.temp_cdeg) / 100.0
    }

    pub fn rh_pct(&self) -> f64 {
        f64::from(self.rh_cpct) / 100.0
    }

    /// Names of the flags that are set, e.g. `["sensor_error"]`.
    pub fn flag_names(&self) -> Vec<&'static str> {
        flags::NAMES
            .iter()
            .filter(|(mask, _)| self.flags & mask != 0)
            .map(|(_, name)| *name)
            .collect()
    }
}

/// Why a candidate frame was rejected.
#[derive(Debug, Clone, Copy, PartialEq, Eq, Hash)]
pub enum FrameError {
    /// Fewer bytes than needed to check the next field.
    Short,
    /// The first two bytes are not `A5 5A`.
    Sof,
    Version(u8),
    Type(u8),
    Len(u8),
    Crc {
        received: u16,
        computed: u16,
    },
    ReservedFlags(u8),
}

impl FrameError {
    /// Short, stable name for counters and logs.
    pub fn kind(&self) -> &'static str {
        match self {
            FrameError::Short => "short",
            FrameError::Sof => "sof",
            FrameError::Version(_) => "version",
            FrameError::Type(_) => "type",
            FrameError::Len(_) => "len",
            FrameError::Crc { .. } => "crc",
            FrameError::ReservedFlags(_) => "reserved_flags",
        }
    }
}

impl fmt::Display for FrameError {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        match self {
            FrameError::Short => write!(f, "frame truncated"),
            FrameError::Sof => write!(f, "bad start of frame"),
            FrameError::Version(v) => write!(f, "unsupported version {v}"),
            FrameError::Type(t) => write!(f, "unknown frame type {t}"),
            FrameError::Len(l) => write!(f, "bad payload length {l}"),
            FrameError::Crc { received, computed } => {
                write!(
                    f,
                    "CRC mismatch: received {received:#06x}, computed {computed:#06x}"
                )
            }
            FrameError::ReservedFlags(fl) => write!(f, "reserved flag bits set in {fl:#04x}"),
        }
    }
}

impl std::error::Error for FrameError {}

/// CRC-16/CCITT-FALSE: poly 0x1021, init 0xFFFF, not reflected, no final XOR.
pub fn crc16_ccitt_false(data: &[u8]) -> u16 {
    let mut crc: u16 = 0xFFFF;
    for &byte in data {
        crc ^= u16::from(byte) << 8;
        for _ in 0..8 {
            crc = if crc & 0x8000 != 0 {
                (crc << 1) ^ 0x1021
            } else {
                crc << 1
            };
        }
    }
    crc
}

/// Encode a measurement frame (used by tests and simulators).
pub fn encode(m: &Measurement) -> [u8; FRAME_LEN] {
    let mut b = [0u8; FRAME_LEN];
    b[0..2].copy_from_slice(&SOF);
    b[2] = VERSION;
    b[3] = TYPE_MEASUREMENT;
    b[4] = PAYLOAD_LEN;
    b[5..7].copy_from_slice(&m.seq.to_le_bytes());
    b[7..11].copy_from_slice(&m.t_ms.to_le_bytes());
    b[11..13].copy_from_slice(&m.temp_cdeg.to_le_bytes());
    b[13..15].copy_from_slice(&m.rh_cpct.to_le_bytes());
    b[15] = m.flags;
    let crc = crc16_ccitt_false(&b[2..16]);
    b[16..18].copy_from_slice(&crc.to_le_bytes());
    b
}

/// Check the header of a candidate starting at `buf[0]`.
///
/// Needs at least [`HEADER_LEN`] bytes. Lets the stream decoder reject a
/// false start-of-frame early, without waiting for a full frame.
pub fn check_header(buf: &[u8]) -> Result<(), FrameError> {
    if buf.len() < HEADER_LEN {
        return Err(FrameError::Short);
    }
    if buf[0..2] != SOF {
        return Err(FrameError::Sof);
    }
    if buf[2] != VERSION {
        return Err(FrameError::Version(buf[2]));
    }
    if buf[3] != TYPE_MEASUREMENT {
        return Err(FrameError::Type(buf[3]));
    }
    if buf[4] != PAYLOAD_LEN {
        return Err(FrameError::Len(buf[4]));
    }
    Ok(())
}

/// Validate and decode one frame starting at `buf[0]`. Extra bytes after the
/// frame are ignored.
pub fn decode(buf: &[u8]) -> Result<Measurement, FrameError> {
    check_header(buf)?;
    if buf.len() < FRAME_LEN {
        return Err(FrameError::Short);
    }
    let received = u16::from_le_bytes([buf[16], buf[17]]);
    let computed = crc16_ccitt_false(&buf[2..16]);
    if received != computed {
        return Err(FrameError::Crc { received, computed });
    }
    let flags = buf[15];
    if flags & !flags::KNOWN != 0 {
        return Err(FrameError::ReservedFlags(flags));
    }
    Ok(Measurement {
        seq: u16::from_le_bytes([buf[5], buf[6]]),
        t_ms: u32::from_le_bytes([buf[7], buf[8], buf[9], buf[10]]),
        temp_cdeg: i16::from_le_bytes([buf[11], buf[12]]),
        rh_cpct: u16::from_le_bytes([buf[13], buf[14]]),
        flags,
    })
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn crc_check_value() {
        assert_eq!(crc16_ccitt_false(b"123456789"), 0x29B1);
        assert_eq!(crc16_ccitt_false(&[]), 0xFFFF);
    }

    #[test]
    fn flag_names_in_bit_order() {
        let m = Measurement {
            seq: 0,
            t_ms: 0,
            temp_cdeg: 0,
            rh_cpct: 0,
            flags: flags::QUEUE_DROP | flags::FILTER_WARMUP,
        };
        assert_eq!(m.flag_names(), vec!["filter_warmup", "queue_drop"]);
    }

    #[test]
    fn unit_conversion() {
        let m = Measurement {
            seq: 0,
            t_ms: 0,
            temp_cdeg: -4000,
            rh_cpct: 4344,
            flags: 0,
        };
        assert_eq!(m.temp_c(), -40.0);
        assert_eq!(m.rh_pct(), 43.44);
    }
}
