//! Integration tests for the frame decoder, stream resynchronisation and
//! bounds check, including malformed and truncated input.
//!
//! The golden vectors are frames captured from the Zephyr node on native_sim
//! (docs/frame-format.md). The same bytes are tested in the C unit tests
//! (tests/lib/frame/src/main.c), so the C encoder, the Python reader and this
//! Rust decoder all agree on the wire format.

use edge_gateway::frame::{self, FRAME_LEN, FrameError, Measurement};
use edge_gateway::stream::StreamDecoder;
use edge_gateway::validate::{Bounds, BoundsError, check_bounds};

/// seq=9, t_ms=900, 22.49 °C, 43.44 %RH, flags=0
const GOLDEN_1: [u8; 18] = [
    0xa5, 0x5a, 0x01, 0x01, 0x0b, 0x09, 0x00, 0x84, 0x03, 0x00, 0x00, 0xc9, 0x08, 0xf8, 0x10, 0x00,
    0x37, 0x4f,
];
/// seq=49, t_ms=8400, 23.70 °C, 39.30 %RH, flags=SENSOR_ERROR
const GOLDEN_2: [u8; 18] = [
    0xa5, 0x5a, 0x01, 0x01, 0x0b, 0x31, 0x00, 0xd0, 0x20, 0x00, 0x00, 0x42, 0x09, 0x5a, 0x0f, 0x02,
    0x43, 0x69,
];

fn meas(seq: u16, t_ms: u32, temp_cdeg: i16, rh_cpct: u16, flags: u8) -> Measurement {
    Measurement {
        seq,
        t_ms,
        temp_cdeg,
        rh_cpct,
        flags,
    }
}

/// Deterministic xorshift32 so failures are reproducible.
struct Rng(u32);
impl Rng {
    fn next(&mut self) -> u32 {
        self.0 ^= self.0 << 13;
        self.0 ^= self.0 >> 17;
        self.0 ^= self.0 << 5;
        self.0
    }
    fn below(&mut self, n: u32) -> u32 {
        self.next() % n
    }
    fn bytes(&mut self, n: usize) -> Vec<u8> {
        (0..n).map(|_| self.next() as u8).collect()
    }
}

// ---- single-frame decoding ------------------------------------------------

#[test]
fn golden_vectors_decode() {
    assert_eq!(frame::decode(&GOLDEN_1), Ok(meas(9, 900, 2249, 4344, 0)));
    let m = frame::decode(&GOLDEN_2).unwrap();
    assert_eq!(m, meas(49, 8400, 2370, 3930, frame::flags::SENSOR_ERROR));
    assert_eq!(m.flag_names(), vec!["sensor_error"]);
    assert_eq!(m.temp_c(), 23.70);
}

#[test]
fn encoder_reproduces_golden_vectors() {
    assert_eq!(frame::encode(&meas(9, 900, 2249, 4344, 0)), GOLDEN_1);
    assert_eq!(frame::encode(&meas(49, 8400, 2370, 3930, 0x02)), GOLDEN_2);
}

#[test]
fn round_trip_extreme_values() {
    for m in [
        meas(0, 0, 0, 0, 0),
        meas(u16::MAX, u32::MAX, i16::MAX, u16::MAX, frame::flags::KNOWN),
        meas(1, 1, i16::MIN, 1, frame::flags::WDT_EXPIRED),
        meas(42, 123_456, -4000, 10000, frame::flags::FILTER_WARMUP),
    ] {
        assert_eq!(frame::decode(&frame::encode(&m)), Ok(m));
    }
}

#[test]
fn trailing_bytes_are_ignored() {
    let mut buf = GOLDEN_1.to_vec();
    buf.extend_from_slice(&[0xa5, 0x5a, 0x01]);
    assert!(frame::decode(&buf).is_ok());
}

#[test]
fn every_truncation_is_short() {
    for len in 0..FRAME_LEN {
        assert_eq!(
            frame::decode(&GOLDEN_1[..len]),
            Err(FrameError::Short),
            "len {len}"
        );
    }
}

fn modified(index: usize, value: u8) -> Result<Measurement, FrameError> {
    let mut b = GOLDEN_1;
    b[index] = value;
    frame::decode(&b)
}

#[test]
fn bad_header_fields_are_rejected_with_reason() {
    assert_eq!(modified(0, 0x00), Err(FrameError::Sof));
    assert_eq!(modified(1, 0xa5), Err(FrameError::Sof));
    assert_eq!(modified(2, 0x02), Err(FrameError::Version(2)));
    assert_eq!(modified(3, 0x07), Err(FrameError::Type(7)));
    assert_eq!(modified(4, 0x0c), Err(FrameError::Len(12)));
    assert_eq!(modified(4, 0xff), Err(FrameError::Len(255)));
}

#[test]
fn corrupted_payload_or_crc_is_rejected() {
    assert!(matches!(
        modified(11, GOLDEN_1[11] + 1),
        Err(FrameError::Crc { .. })
    ));
    assert!(matches!(
        modified(16, GOLDEN_1[16] ^ 1),
        Err(FrameError::Crc { .. })
    ));
}

#[test]
fn every_single_bit_error_is_detected() {
    for (byte, &value) in GOLDEN_1.iter().enumerate() {
        for bit in 0..8 {
            assert!(
                modified(byte, value ^ (1 << bit)).is_err(),
                "flip byte {byte} bit {bit} not detected"
            );
        }
    }
}

#[test]
fn reserved_flags_are_rejected_even_with_valid_crc() {
    let b = frame::encode(&meas(1, 1, 0, 0, 0x10));
    assert_eq!(frame::decode(&b), Err(FrameError::ReservedFlags(0x10)));
}

// ---- bounds ---------------------------------------------------------------

#[test]
fn bounds_accept_the_sensor_range_inclusive() {
    let b = Bounds::default();
    for (t, rh) in [(-4000, 0), (12500, 10000), (2249, 4344)] {
        assert_eq!(check_bounds(&meas(0, 0, t, rh, 0), &b), Ok(()), "{t} {rh}");
    }
}

#[test]
fn bounds_reject_well_formed_but_impossible_values() {
    let b = Bounds::default();
    // The node's "oor" fault values (150 °C, 120 %RH) in a frame with a valid CRC.
    let wire = frame::encode(&meas(5, 500, 15000, 12000, 0));
    let m = frame::decode(&wire).expect("frame itself is well-formed");
    assert_eq!(
        check_bounds(&m, &b),
        Err(BoundsError::Temperature { cdeg: 15000 })
    );

    assert_eq!(
        check_bounds(&meas(0, 0, -4001, 0, 0), &b),
        Err(BoundsError::Temperature { cdeg: -4001 })
    );
    assert_eq!(
        check_bounds(&meas(0, 0, 2000, 10001, 0), &b),
        Err(BoundsError::Humidity { cpct: 10001 })
    );
}

// ---- stream decoding ------------------------------------------------------

fn frames_only(items: Vec<Result<Measurement, FrameError>>) -> Vec<Measurement> {
    items.into_iter().filter_map(Result::ok).collect()
}

fn frame_sequence(n: u16) -> (Vec<Measurement>, Vec<u8>) {
    let ms: Vec<_> = (0..n)
        .map(|i| {
            meas(
                9 + 10 * i,
                900 + 1000 * u32::from(i),
                2200 + i as i16,
                4500,
                0,
            )
        })
        .collect();
    let bytes = ms.iter().flat_map(frame::encode).collect();
    (ms, bytes)
}

#[test]
fn stream_byte_by_byte() {
    let (expected, bytes) = frame_sequence(5);
    let mut d = StreamDecoder::new();
    let mut got = Vec::new();
    for b in bytes {
        got.extend(frames_only(d.feed(&[b])));
    }
    assert_eq!(got, expected);
    assert_eq!(d.pending(), 0);
    assert_eq!(d.stats().skipped_bytes, 0);
}

#[test]
fn stream_random_chunk_sizes() {
    let (expected, bytes) = frame_sequence(50);
    let mut rng = Rng(0xC0FFEE);
    let mut d = StreamDecoder::new();
    let mut got = Vec::new();
    let mut rest = &bytes[..];
    while !rest.is_empty() {
        let n = (1 + rng.below(64) as usize).min(rest.len());
        got.extend(frames_only(d.feed(&rest[..n])));
        rest = &rest[n..];
    }
    assert_eq!(got, expected);
}

#[test]
fn stream_truncated_frame_waits_for_more_bytes() {
    let mut d = StreamDecoder::new();
    assert!(d.feed(&GOLDEN_1[..10]).is_empty());
    assert_eq!(d.pending(), 10, "partial frame kept, not discarded");
    assert_eq!(
        frames_only(d.feed(&GOLDEN_1[10..])),
        vec![frame::decode(&GOLDEN_1).unwrap()]
    );
}

#[test]
fn stream_skips_garbage_before_and_between_frames() {
    let mut bytes = vec![0x00, 0xff, 0xa5, 0x13, 0x5a, 0xa5]; // contains A5 but no A5 5A
    bytes.extend_from_slice(&GOLDEN_1);
    bytes.extend_from_slice(b"noise\r\n");
    bytes.extend_from_slice(&GOLDEN_2);
    let mut d = StreamDecoder::new();
    let got = frames_only(d.feed(&bytes));
    assert_eq!(got.len(), 2);
    assert_eq!(got[1].seq, 49);
    assert_eq!(d.stats().skipped_bytes, 6 + 7);
}

#[test]
fn stream_false_sof_overlapping_a_real_frame() {
    // A false "A5 5A" + valid-looking header, then a real frame 3 bytes later:
    // the false candidate swallows the real SOF. Dropping one byte at a time
    // must still find the real frame.
    let mut bytes = vec![0xa5, 0x5a, 0x01];
    bytes.extend_from_slice(&GOLDEN_1);
    let mut d = StreamDecoder::new();
    let items = d.feed(&bytes);
    assert!(items.iter().any(|r| r.is_err()), "false candidate rejected");
    assert_eq!(frames_only(items), vec![frame::decode(&GOLDEN_1).unwrap()]);
}

#[test]
fn stream_recovers_after_lost_bytes() {
    // The middle of frame 1 is lost on the link; frame 2 follows directly.
    let mut bytes = GOLDEN_1[..7].to_vec();
    bytes.extend_from_slice(&GOLDEN_2);
    let mut d = StreamDecoder::new();
    let items = d.feed(&bytes);
    assert_eq!(frames_only(items), vec![frame::decode(&GOLDEN_2).unwrap()]);
}

#[test]
fn stream_reports_rejection_reasons() {
    let mut bad = GOLDEN_1;
    bad[12] ^= 0x40; // corrupt temperature
    let mut d = StreamDecoder::new();
    let items = d.feed(&bad);
    assert!(
        items
            .iter()
            .any(|r| matches!(r, Err(FrameError::Crc { .. })))
    );
    assert_eq!(d.stats().frames, 0);
}

#[test]
fn stream_keeps_trailing_half_sof() {
    let mut d = StreamDecoder::new();
    d.feed(&[0x00, 0x01, 0xa5]);
    assert_eq!(d.pending(), 1, "0xA5 may be the start of the next frame");
    assert_eq!(
        frames_only(d.feed(&GOLDEN_1[1..])),
        vec![frame::decode(&GOLDEN_1).unwrap()]
    );
}

#[test]
fn stream_random_input_never_panics_and_accounts_for_every_byte() {
    // Property test: random garbage mixed with valid frames, random chunks.
    // All embedded frames are found, and every input byte is either part of a
    // returned frame, skipped, or still pending.
    let mut rng = Rng(12345);
    for round in 0..2000 {
        let mut bytes = Vec::new();
        let mut embedded = Vec::new();
        for _ in 0..rng.below(6) {
            let n = rng.below(40) as usize;
            bytes.extend(rng.bytes(n));
            let m = meas(
                rng.next() as u16,
                rng.next(),
                rng.next() as i16,
                rng.next() as u16,
                (rng.next() as u8) & 0x0f,
            );
            embedded.push(m);
            bytes.extend_from_slice(&frame::encode(&m));
        }
        let n = rng.below(40) as usize;
        bytes.extend(rng.bytes(n));

        let mut d = StreamDecoder::new();
        let mut got = Vec::new();
        let mut rest = &bytes[..];
        while !rest.is_empty() {
            let n = (1 + rng.below(32) as usize).min(rest.len());
            got.extend(frames_only(d.feed(&rest[..n])));
            rest = &rest[n..];
        }

        let s = d.stats();
        assert_eq!(s.bytes_in, bytes.len() as u64);
        assert_eq!(
            s.bytes_in,
            s.skipped_bytes + 18 * s.frames + d.pending() as u64,
            "round {round}: byte accounting"
        );
        for m in &embedded {
            assert!(
                got.contains(m),
                "round {round}: embedded frame {m:?} not found"
            );
        }
    }
}
