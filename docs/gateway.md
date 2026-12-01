# edge-gateway

Rust service on the Embedded Linux gateway. It reads measurement frames
from the sensor node over a serial link, validates them, and publishes JSON
lines on TCP. **Simulation only:** in this project it runs on QEMU's
emulated aarch64 machine and the link is a virtio-serial port fed by the
Zephyr node's pseudo-terminal. No real hardware was used.

Frame format: [frame-format.md](frame-format.md) ·
Cross-compiling: [cross-compile.md](cross-compile.md)

## Processing

```text
serial bytes ─► StreamDecoder ─► decode ─► LinkMonitor ─► bounds ─► JSON line on TCP
               find A5 5A,        header,     seq gaps,       -40..125 °C,
               resync 1 byte,     CRC,        restarts,       0..100 %RH
               wait if truncated  flags       stale link
```

| Layer | Catches | What is published |
|---|---|---|
| Stream decoder | garbage, false start-of-frame, truncated or lost bytes | nothing (bytes counted as `skipped_bytes`) |
| Frame decode | bad version / type / length, CRC mismatch, reserved flags | nothing per frame; counts per reason in `stats.frame_errors` |
| Link monitor | `seq` not advancing by `--seq-step`, duplicate, uptime going back (node restart), silence | `event` lines |
| Bounds | well-formed frame with impossible values | `rejected` line |
| — | everything else | `measurement` line |

Every CRC-valid frame counts as a sign of life for the link monitor, even
if its values are later rejected: link health and data quality are reported
separately.

## Usage

```text
edge-gateway --device <PATH> [--listen ADDR] [--seq-step N] [--stale-ms MS]
             [--stats-s S] [--echo]
```

| Option | Default | Meaning |
|---|---|---|
| `--device` | (required) | tty, pty or virtio-serial port of the node; reopened every 1 s if missing or closed |
| `--listen` | `0.0.0.0:5000` | TCP address for JSON clients |
| `--seq-step` | `10` | expected `seq` increment per frame (node sends one frame per 10 samples) |
| `--stale-ms` | `3000` | silence after which the link is reported `stale` |
| `--stats-s` | `10` | interval of `stats` lines |
| `--echo` | off | also print JSON lines to stdout |

Terminals are put into raw mode (`cfmakeraw`) so binary bytes such as
`0x0A`/`0x0D` are not translated; a virtio-serial port is not a terminal and
is used as is. Logs (state changes only) go to stderr.

## JSON output

Newline-delimited JSON, one object per line, tagged with `"type"`. Try it
with `nc <host> 5000`. Lines below are real output from the tests:

```json
{"type":"hello","service":"edge-gateway","version":"0.1.0","device":"/dev/vport0p1"}
{"type":"event","event":"first_frame","seq":9}
{"type":"measurement","seq":9,"t_ms":900,"temp_c":22.49,"rh_pct":43.44,"flags":[],"rx_unix_ms":1796159300375}
{"type":"measurement","seq":39,"t_ms":9000,"temp_c":23.21,"rh_pct":40.77,"flags":["sensor_error"],"rx_unix_ms":1796159308475}
{"type":"rejected","reason":"temperature_out_of_range","detail":"temperature 150.00 °C out of range","seq":5}
{"type":"event","event":"stale","silent_ms":3007}
{"type":"event","event":"recovered","silent_ms":6099}
{"type":"event","event":"seq_gap","expected":39,"received":49}
{"type":"event","event":"node_restart","last_t_ms":11000,"t_ms":900}
{"type":"stats","bytes_in":270,"skipped_bytes":0,"frames_ok":15,"frame_errors":{},"bounds_rejected":0,"link_stale":false}
```

- `t_ms` is the node's uptime when it sampled; `rx_unix_ms` is the gateway's
  receive time. They come from different clocks: do not subtract them.
- `seq` counts only *valid* samples on the node, so a sensor outage shows up
  as a jump in `t_ms` (plus `stale`/`recovered`), not as a `seq_gap`.
  A `seq_gap` means frames were lost on the link or samples were dropped on
  the node.
- `flags` are the frame flags by name: `filter_warmup`, `sensor_error`,
  `queue_drop`, `wdt_expired`.

## On the target

| Item | Path |
|---|---|
| Binary | `/usr/bin/edge-gateway` |
| Init script (BusyBox init, SysV style) | `/etc/init.d/S50edge-gateway start\|stop\|restart` |
| Options | `/etc/default/edge-gateway` (`EDGE_GATEWAY_ARGS=...`) |
| Log | `/var/log/edge-gateway.log` |
| PID file | `/var/run/edge-gateway.pid` |

QEMU forwards host port 5000 to the guest's port 5000 (`run-qemu.sh`,
`GATEWAY_HOST_PORT`).

## Tests

| Level | Command | What it covers |
|---|---|---|
| Unit + integration (45 tests) | `scripts/linux-dev.sh bash -c 'cd gateway && cargo test'` | frames, golden vectors, truncation, all 1-bit errors, garbage/resync, property test, monitor timing, exact JSON, real TCP and pty |
| MSRV | `cargo +1.88.0 test` | builds and passes with Buildroot's Rust |
| Live with the node | `scripts/dev.sh scripts/gateway_live.sh` | real Zephyr node on a pty: stale/recovered, reconnect and `node_restart` after a watchdog reboot |
| End to end in QEMU | `scripts/linux-dev.sh python3 -I scripts/e2e.py` | E2E-1..5: hello via hostfwd, measurements, fault flag, no rejects/gaps, stale on node stop |

## Known limitations

- **No supervision:** BusyBox init starts the service once. If it crashes,
  it stays down until restarted. A product would use `respawn` in
  `/etc/inittab`, runit, or systemd with `Restart=on-failure`, plus a
  hardware watchdog for the whole system.
- **virtio-serial is not a UART:** no baud rate, no framing or parity errors,
  no line noise. The stream decoder is tested against such errors in unit
  tests, not over the emulated link.
- **Buffered backlog:** while no program in the guest has the port open,
  QEMU stops reading the node's pty, so frames queue up and arrive in a
  burst when the gateway starts. A real UART without flow control would
  drop them instead.
- **No reconnect after a node restart in QEMU:** QEMU's `serial` chardev
  does not reopen the node's pty. (The gateway itself handles reconnects,
  as shown in the live test.)
- **Log file grows** until reboot (`/var/log` is in RAM in this image);
  stats are every 60 s on the target to keep it small. Needs log rotation
  or syslog for long runs.
- **Plain TCP, no authentication or TLS;** MQTT would be the next step for a
  real deployment.
