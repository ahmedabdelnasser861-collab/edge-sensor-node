# edge-gateway

Rust program that runs on the Linux gateway (QEMU, aarch64). It reads frames
from the node, checks them and sends the data as JSON lines over TCP.

## Usage

```
edge-gateway --device <PATH> [--listen 0.0.0.0:5000] [--seq-step 10]
             [--stale-ms 3000] [--stats-s 10] [--echo]
```

`--device` can be a serial port, a pty or a virtio-serial port. If it is
missing or closed, the gateway retries every second.

## Output

One JSON object per line. Try it with `nc localhost 5000`. Real output:

```json
{"type":"hello","service":"edge-gateway","version":"0.1.0","device":"/dev/vport0p1"}
{"type":"measurement","seq":9,"t_ms":900,"temp_c":22.49,"rh_pct":43.44,"flags":[],"rx_unix_ms":1796159300375}
{"type":"rejected","reason":"temperature_out_of_range","detail":"temperature 150.00 °C out of range","seq":5}
{"type":"event","event":"stale","silent_ms":3007}
{"type":"event","event":"node_restart","last_t_ms":11000,"t_ms":900}
{"type":"stats","bytes_in":270,"skipped_bytes":0,"frames_ok":15,"frame_errors":{},"bounds_rejected":0,"link_stale":false}
```

Events: `first_frame`, `seq_gap`, `duplicate`, `node_restart`, `stale`,
`recovered`.

## On the target

- binary: `/usr/bin/edge-gateway`
- start/stop: `/etc/init.d/S50edge-gateway start|stop|restart`
- options: `/etc/default/edge-gateway`
- log: `/var/log/edge-gateway.log`

## Tests

```bash
scripts/linux-dev.sh bash -c 'cd gateway && cargo test'      # 44 tests
scripts/dev.sh scripts/gateway_live.sh                        # with the real node
scripts/linux-dev.sh python3 -I scripts/e2e.py                # full system in QEMU
```

## Limitations

- If the gateway crashes, init does not restart it.
- virtio-serial is not a real UART (no baud rate, no line errors).
- Plain TCP, no authentication.
