# Edge Sensor Node

[![CI](https://github.com/ahmedabdelnasser861-collab/edge-sensor-node/actions/workflows/ci.yml/badge.svg)](https://github.com/ahmedabdelnasser861-collab/edge-sensor-node/actions/workflows/ci.yml)

A small IoT system I built to learn **Zephyr RTOS** and **Embedded Linux**:
a sensor node reads temperature and humidity, filters the values and sends
them over a serial link to a Linux gateway, which checks the data and
publishes it as JSON.

**Everything runs in simulation on my laptop.** The node runs on Zephyr's
`native_sim` board and the gateway runs on an emulated ARM board in QEMU.
I did not test this on real hardware.

## Architecture

```mermaid
flowchart LR
    subgraph node["Sensor node (Zephyr, native_sim)"]
        S[fake T/RH sensor<br/>devicetree driver] --> ST[sensor thread<br/>10 Hz]
        ST -- k_msgq --> PT[processing thread<br/>moving average]
        PT --> F[18-byte frame<br/>with CRC-16]
        WD[task watchdog] -. supervises .- ST
        WD -. supervises .- PT
    end
    subgraph gw["Gateway (Buildroot Linux, QEMU aarch64)"]
        G[edge-gateway in Rust<br/>check frame, CRC, range]
    end
    F -- "UART1 → pty → virtio-serial" --> G
    G -- "JSON lines, TCP :5000" --> C[client]
```

**Node** (C, Zephyr 4.4.2):
- A fake sensor driver with its own devicetree binding. It makes a sine wave
  plus noise and can simulate faults (stuck, out of range, I/O error).
- A sensor thread samples at 10 Hz and puts the samples in a message queue.
  A processing thread applies a moving average (8 samples) and sends a frame
  once per second. Shared status is protected with a mutex.
- Both threads are supervised by Zephyr's task watchdog. If one hangs, the
  node reboots.
- A shell on UART0: `node status`, `node frame`, `node fault <mode>`,
  `node stall <thread>`.

**Gateway** (Rust, on Buildroot Linux):
- Reads the frames, finds the start of each frame, checks length, CRC and
  value ranges, and notices lost frames, node restarts and a silent link.
- Sends JSON lines to any TCP client. It is a Buildroot package and starts
  at boot.

The frame format is in [docs/frame-format.md](docs/frame-format.md).

## Build and run

Everything runs in Docker (I use Docker Desktop on macOS). Clone into an
empty folder, because west puts Zephyr next to the repo:

```bash
mkdir ws && cd ws
git clone https://github.com/ahmedabdelnasser861-collab/edge-sensor-node.git
cd edge-sensor-node

# Zephyr node
docker build -t edge-dev docker
scripts/dev.sh bash -c 'cd /work && west init -l edge-sensor-node && west update'
scripts/dev.sh west build -b native_sim app/sensor_node
scripts/dev.sh build/zephyr/zephyr.exe          # shell: try "node status"

# Linux gateway image (first build takes ~25 min)
docker build -t edge-linux -f docker/linux.Dockerfile docker
scripts/linux-dev.sh scripts/linux-build.sh
scripts/linux-dev.sh linux/br2-external/board/edge-qemu/run-qemu.sh
```

More details: [docs/gateway.md](docs/gateway.md),
[docs/cross-compile.md](docs/cross-compile.md).

## Tests

```bash
scripts/dev.sh scripts/ci.sh                          # Zephyr unit + app tests (Twister)
scripts/linux-dev.sh scripts/ci-gateway.sh            # Rust: fmt, clippy, cargo test
scripts/linux-dev.sh python3 -I scripts/e2e.py        # whole system in QEMU
```

GitHub Actions runs the first two on every push.

| ID | Requirement | Test | Result |
|---|---|---|---|
| R1 | Sample the sensor at 10 Hz | `app.sensor_node.default` | Pass |
| R2 | Average the last 8 samples | `edge.lib.moving_avg` | Pass |
| R3 | Reject out-of-range readings before the filter | `app.sensor_node.fault_out_of_range` | Pass |
| R4 | Keep running after sensor I/O errors | `app.sensor_node.fault_io_error` | Pass |
| R5 | Detect a hung thread within its watchdog timeout | `app.sensor_node.watchdog_detect` | Pass |
| R6 | Reboot when a thread hangs | `app.sensor_node.watchdog_reboot` | Pass |
| R7 | Frame with CRC; every 1-bit error is detected | `edge.lib.frame`, `cargo test` | Pass |
| R8 | Gateway rejects broken, short and out-of-range frames | `cargo test` | Pass |
| R9 | Gateway reports a silent link within 3 s | `cargo test`, `e2e.py` (E2E-5) | Pass |
| R10 | A sensor fault on the node reaches the client | `e2e.py` (E2E-3) | Pass |

Latest results (all run in simulation): Twister 7/7 scenarios and 36/36 test
cases, `cargo test` 44/44, end-to-end 5/5.

## What is simulated

- The sensor is fake (sine wave + noise).
- The node runs as a Linux program (`native_sim`), not on a microcontroller.
- The serial link is a pseudo-terminal plus QEMU virtio-serial, not a real
  UART (no baud rate, no line errors).
- The gateway runs on an emulated ARM CPU in QEMU.

So I have no real timing, power or hardware results.

## What I would change on real hardware

- Use a real sensor (for example an SHT4x on I2C). Only the devicetree overlay
  and the driver would change, not the application.
- Send frames with interrupt or DMA UART instead of polling.
- Add a hardware watchdog behind the task watchdog.
- Use a real UART on the gateway (e.g. `/dev/ttymxc1`) and restart the
  gateway automatically if it crashes.
- Send a status frame even when the sensor fails, so the gateway can tell a
  dead sensor from a dead node.

## What I learned

- Devicetree and Kconfig in Zephyr: how an overlay and a binding become a
  driver instance at build time.
- `k_msgq`, mutexes and the task watchdog, and why the sensor thread should
  never block.
- A test can pass by luck: the undefined behaviour sanitizer found a signed
  overflow in my unit conversion that the normal test did not show.
- Buildroot: writing a package and an init script, and that Buildroot uses
  its own older Rust (1.88), so my code had to work with that version.
- Docker on macOS: the shared folder caused strange build errors, so I moved
  the Zephyr sources into a Docker volume.

## License

Apache-2.0, see [LICENSE](LICENSE).
