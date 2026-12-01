//! edge-gateway: receive frames from a sensor node on a serial link,
//! validate them, and publish JSON lines on TCP.

use std::path::PathBuf;
use std::process::ExitCode;
use std::thread;
use std::time::{Duration, Instant, SystemTime};

use edge_gateway::pipeline::{Config, Output, Pipeline};
use edge_gateway::publish::Broadcaster;
use edge_gateway::serial::SerialPort;

const VERSION: &str = env!("CARGO_PKG_VERSION");

const USAGE: &str = "\
Usage: edge-gateway --device <PATH> [options]

Receives measurement frames from an Edge Sensor Node, validates them
(length, CRC, bounds, sequence) and publishes JSON lines on TCP.

Options:
  --device <PATH>     serial device, pty or virtio port of the node (required)
  --listen <ADDR>     TCP address for JSON clients [default: 0.0.0.0:5000]
  --seq-step <N>      expected seq increment per frame [default: 10]
  --stale-ms <MS>     report the link stale after this silence [default: 3000]
  --stats-s <S>       emit a stats line every S seconds [default: 10]
  --echo              also print every JSON line to stdout
  -h, --help          show this help
  -V, --version       show the version";

/// How often the main loop wakes up when no data arrives.
const POLL_MS: u16 = 200;
/// Delay between attempts to (re)open the device.
const REOPEN_DELAY: Duration = Duration::from_secs(1);

#[derive(Debug)]
struct Args {
    device: PathBuf,
    listen: String,
    cfg: Config,
    echo: bool,
}

enum Parsed {
    Run(Args),
    Exit(&'static str),
}

fn parse_args(mut it: impl Iterator<Item = String>) -> Result<Parsed, String> {
    let mut device = None;
    let mut listen = "0.0.0.0:5000".to_string();
    let mut cfg = Config::default();
    let mut echo = false;

    while let Some(arg) = it.next() {
        let mut value = |name: &str| it.next().ok_or(format!("{name} needs a value"));
        match arg.as_str() {
            "--device" => device = Some(PathBuf::from(value("--device")?)),
            "--listen" => listen = value("--listen")?,
            "--seq-step" => cfg.monitor.seq_step = number(&value("--seq-step")?)?,
            "--stale-ms" => {
                cfg.monitor.stale_after = Duration::from_millis(number(&value("--stale-ms")?)?)
            }
            "--stats-s" => cfg.stats_interval = Duration::from_secs(number(&value("--stats-s")?)?),
            "--echo" => echo = true,
            "-h" | "--help" => return Ok(Parsed::Exit(USAGE)),
            "-V" | "--version" => return Ok(Parsed::Exit(VERSION)),
            other => return Err(format!("unknown argument '{other}'")),
        }
    }
    let device = device.ok_or("--device is required")?;
    Ok(Parsed::Run(Args {
        device,
        listen,
        cfg,
        echo,
    }))
}

fn number<T: std::str::FromStr>(s: &str) -> Result<T, String> {
    s.parse().map_err(|_| format!("invalid number '{s}'"))
}

macro_rules! log {
    ($($arg:tt)*) => { eprintln!("edge-gateway: {}", format_args!($($arg)*)) };
}

fn main() -> ExitCode {
    let args = match parse_args(std::env::args().skip(1)) {
        Ok(Parsed::Run(a)) => a,
        Ok(Parsed::Exit(text)) => {
            println!("{text}");
            return ExitCode::SUCCESS;
        }
        Err(msg) => {
            eprintln!("error: {msg}\n\n{USAGE}");
            return ExitCode::from(2);
        }
    };

    let hello = format!(
        r#"{{"type":"hello","service":"edge-gateway","version":"{VERSION}","device":{}}}"#,
        serde_json::to_string(&args.device.display().to_string()).unwrap_or_default()
    );
    let tcp = match Broadcaster::bind(&args.listen, hello) {
        Ok(b) => b,
        Err(e) => {
            log!("cannot listen on {}: {e}", args.listen);
            return ExitCode::FAILURE;
        }
    };
    log!(
        "v{VERSION}: device {}, JSON lines on tcp {}",
        args.device.display(),
        tcp.local_addr()
    );

    run(&args, &tcp)
}

fn run(args: &Args, tcp: &Broadcaster) -> ExitCode {
    let mut pipeline = Pipeline::new(args.cfg, Instant::now());
    let mut port: Option<SerialPort> = None;
    let mut next_open = Instant::now();
    let mut open_error_logged = false;
    let mut buf = [0u8; 256];

    loop {
        // (Re)open the device. Log state changes only, not every retry.
        if port.is_none() && Instant::now() >= next_open {
            match SerialPort::open(&args.device) {
                Ok(p) => {
                    log!(
                        "link up: {} ({})",
                        args.device.display(),
                        if p.is_tty() {
                            "tty, raw mode"
                        } else {
                            "not a tty"
                        }
                    );
                    pipeline.on_reconnect();
                    port = Some(p);
                    open_error_logged = false;
                }
                Err(e) => {
                    if !open_error_logged {
                        log!("waiting for {}: {e}", args.device.display());
                        open_error_logged = true;
                    }
                    next_open = Instant::now() + REOPEN_DELAY;
                }
            }
        }

        let n = match port.as_mut() {
            Some(p) => match p.read_timeout(&mut buf, POLL_MS) {
                Ok(n) => n,
                Err(e) => {
                    log!("link down: {e}; reopening");
                    port = None;
                    next_open = Instant::now() + REOPEN_DELAY;
                    0
                }
            },
            None => {
                thread::sleep(Duration::from_millis(u64::from(POLL_MS)));
                0
            }
        };

        let now = Instant::now();
        let mut outputs = Vec::new();
        if n > 0 {
            outputs = pipeline.on_bytes(&buf[..n], now, SystemTime::now());
        }
        outputs.extend(pipeline.on_tick(now));

        for out in &outputs {
            let line = match serde_json::to_string(out) {
                Ok(l) => l,
                Err(e) => {
                    log!("JSON encoding failed: {e}");
                    continue;
                }
            };
            match out {
                Output::Event(_) | Output::Rejected { .. } => log!("{line}"),
                Output::Stats(_) => log!("{line} clients={}", tcp.client_count()),
                Output::Measurement { .. } => {}
            }
            if args.echo {
                println!("{line}");
            }
            tcp.send(&line);
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn parse(args: &[&str]) -> Result<Parsed, String> {
        parse_args(args.iter().map(|s| s.to_string()))
    }

    #[test]
    fn defaults() {
        let Ok(Parsed::Run(a)) = parse(&["--device", "/dev/ttyS1"]) else {
            panic!("expected Run");
        };
        assert_eq!(a.device, PathBuf::from("/dev/ttyS1"));
        assert_eq!(a.listen, "0.0.0.0:5000");
        assert_eq!(a.cfg.monitor.seq_step, 10);
        assert_eq!(a.cfg.monitor.stale_after, Duration::from_millis(3000));
        assert!(!a.echo);
    }

    #[test]
    fn options() {
        let Ok(Parsed::Run(a)) = parse(&[
            "--device",
            "/dev/vport0p1",
            "--listen",
            "127.0.0.1:6000",
            "--seq-step",
            "1",
            "--stale-ms",
            "500",
            "--stats-s",
            "2",
            "--echo",
        ]) else {
            panic!("expected Run");
        };
        assert_eq!(a.listen, "127.0.0.1:6000");
        assert_eq!(a.cfg.monitor.seq_step, 1);
        assert_eq!(a.cfg.monitor.stale_after, Duration::from_millis(500));
        assert_eq!(a.cfg.stats_interval, Duration::from_secs(2));
        assert!(a.echo);
    }

    #[test]
    fn errors() {
        assert!(matches!(parse(&[]), Err(e) if e.contains("--device is required")));
        assert!(matches!(parse(&["--device"]), Err(e) if e.contains("needs a value")));
        assert!(
            matches!(parse(&["--device", "x", "--seq-step", "ten"]), Err(e) if e.contains("invalid number"))
        );
        assert!(matches!(parse(&["--bogus"]), Err(e) if e.contains("unknown argument")));
        assert!(matches!(parse(&["--help"]), Ok(Parsed::Exit(_))));
    }
}
