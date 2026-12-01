//! Plausibility check of decoded values.
//!
//! A frame can be well-formed (correct CRC) and still carry impossible
//! values, e.g. from a node with faulty firmware. The node already filters
//! such readings, but the gateway does not rely on that (defence in depth).

use std::fmt;

use crate::frame::Measurement;

/// Accepted ranges, inclusive, in wire units (0.01 °C, 0.01 %RH).
/// Defaults: the measuring range of a typical digital T/RH sensor
/// (-40..125 °C, 0..100 %RH), the same limits the node uses.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub struct Bounds {
    pub temp_min_cdeg: i16,
    pub temp_max_cdeg: i16,
    pub rh_max_cpct: u16,
}

impl Default for Bounds {
    fn default() -> Self {
        Self {
            temp_min_cdeg: -4000,
            temp_max_cdeg: 12500,
            rh_max_cpct: 10000,
        }
    }
}

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum BoundsError {
    Temperature { cdeg: i16 },
    Humidity { cpct: u16 },
}

impl BoundsError {
    pub fn kind(&self) -> &'static str {
        match self {
            BoundsError::Temperature { .. } => "temperature_out_of_range",
            BoundsError::Humidity { .. } => "humidity_out_of_range",
        }
    }
}

impl fmt::Display for BoundsError {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        match self {
            BoundsError::Temperature { cdeg } => {
                write!(
                    f,
                    "temperature {:.2} °C out of range",
                    f64::from(*cdeg) / 100.0
                )
            }
            BoundsError::Humidity { cpct } => {
                write!(
                    f,
                    "humidity {:.2} %RH out of range",
                    f64::from(*cpct) / 100.0
                )
            }
        }
    }
}

impl std::error::Error for BoundsError {}

pub fn check_bounds(m: &Measurement, b: &Bounds) -> Result<(), BoundsError> {
    if !(b.temp_min_cdeg..=b.temp_max_cdeg).contains(&m.temp_cdeg) {
        return Err(BoundsError::Temperature { cdeg: m.temp_cdeg });
    }
    if m.rh_cpct > b.rh_max_cpct {
        return Err(BoundsError::Humidity { cpct: m.rh_cpct });
    }
    Ok(())
}
