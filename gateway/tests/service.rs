//! Tests for the service parts: JSON outputs of the pipeline, the TCP
//! broadcaster (real sockets on localhost) and the serial input (a real
//! pseudo-terminal, like the one the Zephyr node creates on native_sim).

use std::io::{BufRead, BufReader, Write};
use std::net::TcpStream;
use std::time::{Duration, Instant, SystemTime, UNIX_EPOCH};

use edge_gateway::frame::{self, Measurement};
use edge_gateway::pipeline::{Config, Output, Pipeline};
use edge_gateway::publish::Broadcaster;
use edge_gateway::serial::SerialPort;

const GOLDEN_1: [u8; 18] = [
    0xa5, 0x5a, 0x01, 0x01, 0x0b, 0x09, 0x00, 0x84, 0x03, 0x00, 0x00, 0xc9, 0x08, 0xf8, 0x10, 0x00,
    0x37, 0x4f,
];

fn wall(ms: u64) -> SystemTime {
    UNIX_EPOCH + Duration::from_millis(ms)
}

fn json(outputs: &[Output]) -> Vec<String> {
    outputs
        .iter()
        .map(|o| serde_json::to_string(o).unwrap())
        .collect()
}

fn frame_bytes(seq: u16, t_ms: u32, temp_cdeg: i16, rh_cpct: u16) -> [u8; 18] {
    frame::encode(&Measurement {
        seq,
        t_ms,
        temp_cdeg,
        rh_cpct,
        flags: 0,
    })
}

// ---- pipeline → JSON -----------------------------------------------------

#[test]
fn first_frame_produces_event_and_measurement_json() {
    let t0 = Instant::now();
    let mut p = Pipeline::new(Config::default(), t0);
    let lines = json(&p.on_bytes(&GOLDEN_1, t0, wall(1_700_000_000_123)));
    assert_eq!(
        lines,
        vec![
            r#"{"type":"event","event":"first_frame","seq":9}"#,
            r#"{"type":"measurement","seq":9,"t_ms":900,"temp_c":22.49,"rh_pct":43.44,"flags":[],"rx_unix_ms":1700000000123}"#,
        ]
    );
}

#[test]
fn implausible_values_are_rejected_not_published_as_measurement() {
    let t0 = Instant::now();
    let mut p = Pipeline::new(Config::default(), t0);
    let lines = json(&p.on_bytes(&frame_bytes(5, 500, 15000, 12000), t0, wall(0)));
    assert_eq!(lines.len(), 2);
    assert_eq!(
        lines[1],
        r#"{"type":"rejected","reason":"temperature_out_of_range","detail":"temperature 150.00 °C out of range","seq":5}"#
    );
    assert_eq!(p.stats().bounds_rejected, 1);
}

#[test]
fn corrupted_frames_are_counted_by_reason_in_stats() {
    let t0 = Instant::now();
    let mut p = Pipeline::new(Config::default(), t0);
    let mut bad = GOLDEN_1;
    bad[12] ^= 0x01;
    assert!(
        p.on_bytes(&bad, t0, wall(0)).is_empty(),
        "nothing published for a bad frame"
    );

    let out = p.on_tick(t0 + Duration::from_secs(10));
    let stats = json(&out)
        .into_iter()
        .find(|l| l.contains(r#""type":"stats""#))
        .unwrap();
    assert!(stats.contains(r#""frame_errors":{"crc":1}"#), "{stats}");
    assert!(stats.contains(r#""frames_ok":0"#), "{stats}");
}

#[test]
fn silence_produces_stale_then_recovered_events() {
    let t0 = Instant::now();
    let mut p = Pipeline::new(Config::default(), t0);
    p.on_bytes(&GOLDEN_1, t0, wall(0));

    let stale = json(&p.on_tick(t0 + Duration::from_millis(3000)));
    assert_eq!(
        stale,
        vec![r#"{"type":"event","event":"stale","silent_ms":3000}"#]
    );

    let back = json(&p.on_bytes(
        &frame_bytes(19, 1900, 2300, 4000),
        t0 + Duration::from_secs(5),
        wall(0),
    ));
    assert_eq!(
        back[0],
        r#"{"type":"event","event":"recovered","silent_ms":5000}"#
    );
    assert!(back[1].starts_with(r#"{"type":"measurement","seq":19"#));
}

#[test]
fn node_restart_and_seq_gap_events() {
    let t0 = Instant::now();
    let mut p = Pipeline::new(Config::default(), t0);
    p.on_bytes(&frame_bytes(29, 2900, 2200, 4000), t0, wall(0));

    let gap = json(&p.on_bytes(&frame_bytes(49, 4900, 2200, 4000), t0, wall(0)));
    assert_eq!(
        gap[0],
        r#"{"type":"event","event":"seq_gap","expected":39,"received":49}"#
    );

    let restart = json(&p.on_bytes(&frame_bytes(9, 900, 2200, 4000), t0, wall(0)));
    assert_eq!(
        restart[0],
        r#"{"type":"event","event":"node_restart","last_t_ms":4900,"t_ms":900}"#
    );
}

#[test]
fn reconnect_discards_half_received_frame() {
    let t0 = Instant::now();
    let mut p = Pipeline::new(Config::default(), t0);
    p.on_bytes(&GOLDEN_1[..10], t0, wall(0));
    p.on_reconnect();
    // Without clear(), these 18 bytes would be appended to the old 10.
    let lines = json(&p.on_bytes(&GOLDEN_1, t0, wall(0)));
    assert!(lines.iter().any(|l| l.contains(r#""type":"measurement""#)));
    assert_eq!(p.stats().skipped_bytes, 10);
}

// ---- TCP broadcaster -------------------------------------------------------

fn read_line(r: &mut BufReader<TcpStream>) -> String {
    let mut s = String::new();
    r.read_line(&mut s).unwrap();
    s.trim_end().to_string()
}

fn wait_for_clients(b: &Broadcaster, n: usize) {
    let deadline = Instant::now() + Duration::from_secs(5);
    while b.client_count() < n {
        assert!(Instant::now() < deadline, "client was not accepted");
        std::thread::sleep(Duration::from_millis(10));
    }
}

#[test]
fn broadcaster_sends_hello_and_lines_to_all_clients() {
    let b = Broadcaster::bind("127.0.0.1:0", r#"{"type":"hello"}"#.into()).unwrap();
    let mut c1 = BufReader::new(TcpStream::connect(b.local_addr()).unwrap());
    let mut c2 = BufReader::new(TcpStream::connect(b.local_addr()).unwrap());
    assert_eq!(read_line(&mut c1), r#"{"type":"hello"}"#);
    assert_eq!(read_line(&mut c2), r#"{"type":"hello"}"#);
    wait_for_clients(&b, 2);

    b.send(r#"{"n":1}"#);
    b.send(r#"{"n":2}"#);
    for c in [&mut c1, &mut c2] {
        assert_eq!(read_line(c), r#"{"n":1}"#);
        assert_eq!(read_line(c), r#"{"n":2}"#);
    }
}

#[test]
fn broadcaster_drops_disconnected_clients() {
    let b = Broadcaster::bind("127.0.0.1:0", "{}".into()).unwrap();
    let c = TcpStream::connect(b.local_addr()).unwrap();
    wait_for_clients(&b, 1);
    drop(c);
    // The first write after the peer closed may still succeed (kernel
    // buffer); a later one fails and the client is removed.
    let deadline = Instant::now() + Duration::from_secs(5);
    while b.client_count() > 0 {
        assert!(Instant::now() < deadline, "closed client never removed");
        b.send("x");
        std::thread::sleep(Duration::from_millis(20));
    }
}

// ---- serial input on a real pseudo-terminal ----------------------------------

fn open_pty() -> (nix::pty::PtyMaster, String) {
    use nix::fcntl::OFlag;
    use nix::pty::{grantpt, posix_openpt, ptsname_r, unlockpt};
    let master = posix_openpt(OFlag::O_RDWR | OFlag::O_NOCTTY).unwrap();
    grantpt(&master).unwrap();
    unlockpt(&master).unwrap();
    let slave = ptsname_r(&master).unwrap();
    (master, slave)
}

#[test]
fn serial_reads_binary_frame_unchanged_from_a_pty() {
    let (mut master, slave) = open_pty();
    let mut port = SerialPort::open(slave.as_ref()).unwrap();
    assert!(port.is_tty());

    // 0x0a (LF) and 0x0d (CR) bytes would be altered without raw mode.
    let frame = frame_bytes(0x0d0a, 0x0a0d_0a0d, 0x0a0d, 0x0d0a);
    master.write_all(&frame).unwrap();

    let mut got = Vec::new();
    let mut buf = [0u8; 64];
    let deadline = Instant::now() + Duration::from_secs(5);
    while got.len() < frame.len() && Instant::now() < deadline {
        let n = port.read_timeout(&mut buf, 100).unwrap();
        got.extend_from_slice(&buf[..n]);
    }
    assert_eq!(got, frame, "bytes changed on the way through the pty");
}

#[test]
fn serial_timeout_returns_zero_without_data() {
    let (_master, slave) = open_pty();
    let mut port = SerialPort::open(slave.as_ref()).unwrap();
    let t = Instant::now();
    assert_eq!(port.read_timeout(&mut [0u8; 8], 100).unwrap(), 0);
    assert!(t.elapsed() >= Duration::from_millis(90));
}

#[test]
fn serial_reports_error_when_the_other_side_closes() {
    let (master, slave) = open_pty();
    let mut port = SerialPort::open(slave.as_ref()).unwrap();
    drop(master); // like the Zephyr node exiting
    let deadline = Instant::now() + Duration::from_secs(5);
    loop {
        match port.read_timeout(&mut [0u8; 8], 100) {
            Err(_) => break,
            Ok(_) => assert!(Instant::now() < deadline, "hang-up not reported"),
        }
    }
}
