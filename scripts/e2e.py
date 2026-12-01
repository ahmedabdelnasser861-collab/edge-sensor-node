#!/usr/bin/env python3
"""End-to-end test of the whole system, simulation only:

  Zephyr node (native_sim, 32-bit) --pty--> QEMU virtio-serial
      --> edge-gateway on emulated aarch64 Linux --TCP :5000 (hostfwd)--> this script

Run inside the edge-linux container (scripts/linux-dev.sh), after building
the node (build/sensor_node) and the Buildroot image (/br/output/edge):

    scripts/linux-dev.sh python3 -I scripts/e2e.py

Scenario and checks (exit code 0 only if all pass):
  E2E-1  the gateway in the guest says hello on the forwarded TCP port
  E2E-2  measurements arrive; seq steps by 10, t_ms increases, values plausible
  E2E-3  a sensor I/O error injected on the node reaches the client as the
         "sensor_error" flag on the next measurement
  E2E-4  no frame is rejected and no seq_gap is reported on the way
  E2E-5  when the node is stopped, the gateway reports "stale" within
         stale timeout (3 s) + 2 s

All received JSON lines and the node/QEMU logs go to build/e2e/.
Standard library only.
"""

import json
import os
import re
import signal
import socket
import subprocess
import sys
import time
from pathlib import Path

REPO = Path(__file__).resolve().parent.parent
NODE = REPO / "build/sensor_node/zephyr/zephyr.exe"
IMAGES = Path(os.environ.get("IMAGES", "/br/output/edge/images"))
RUN_QEMU = REPO / "linux/br2-external/board/edge-qemu/run-qemu.sh"
OUT = REPO / "build/e2e"
PORT = int(os.environ.get("GATEWAY_HOST_PORT", "5000"))
STALE_S = 3.0

results: list[tuple[str, bool, str]] = []


def check(req: str, ok: bool, detail: str) -> bool:
    results.append((req, ok, detail))
    print(f"[e2e] {'PASS' if ok else 'FAIL'} {req}: {detail}", flush=True)
    return ok


class Client:
    """Line reader for the gateway's JSON-lines TCP stream."""

    def __init__(self, sock: socket.socket, log):
        self.sock, self.buf, self.log = sock, b"", log
        self.sock.settimeout(0.2)

    def next(self, timeout: float):
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            if b"\n" in self.buf:
                line, self.buf = self.buf.split(b"\n", 1)
                self.log.write(line + b"\n")
                self.log.flush()
                return json.loads(line)
            try:
                chunk = self.sock.recv(4096)
            except socket.timeout:
                continue
            if not chunk:
                return None
            self.buf += chunk
        return None

    def wait_for(self, pred, timeout: float, seen: list):
        deadline = time.monotonic() + timeout
        while (left := deadline - time.monotonic()) > 0:
            msg = self.next(left)
            if msg is None:
                break
            seen.append(msg)
            if pred(msg):
                return msg
        return None


def connect(timeout: float) -> socket.socket | None:
    """QEMU accepts on the host port even before the guest listens, then
    closes the connection; retry until the hello line actually arrives."""
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        try:
            s = socket.create_connection(("127.0.0.1", PORT), timeout=1)
            s.settimeout(1)
            if s.recv(1, socket.MSG_PEEK):
                return s
            s.close()
        except OSError:
            pass
        time.sleep(0.5)
    return None


def main() -> int:
    for f in (NODE, IMAGES / "Image", IMAGES / "rootfs.ext4"):
        if not f.exists():
            print(f"[e2e] missing {f}: build it first", file=sys.stderr)
            return 2
    OUT.mkdir(parents=True, exist_ok=True)
    node_log = open(OUT / "node.log", "wb")
    qemu_log = open(OUT / "qemu.log", "wb")
    received = open(OUT / "received.jsonl", "wb")

    # 1. Node with its shell on stdin (we inject faults through it).
    node = subprocess.Popen([str(NODE)], stdin=subprocess.PIPE, stdout=node_log,
                            stderr=subprocess.STDOUT)
    pty = None
    for _ in range(100):
        m = re.search(rb"uart_1 connected to pseudotty: (\S+)", (OUT / "node.log").read_bytes())
        if m:
            pty = m.group(1).decode()
            break
        time.sleep(0.1)
    if not pty:
        node.kill()
        return check("setup", False, "node did not report its uplink pty") and 1
    print(f"[e2e] node running, uplink {pty}", flush=True)

    # 2. QEMU guest with the node pty as virtio-serial port.
    env = dict(os.environ, NODE_PTY=pty, GATEWAY_HOST_PORT=str(PORT))
    qemu = subprocess.Popen([str(RUN_QEMU), str(IMAGES)], stdin=subprocess.DEVNULL,
                            stdout=qemu_log, stderr=subprocess.STDOUT, env=env)
    t_qemu = time.monotonic()

    try:
        sock = connect(180)
        if not sock:
            check("E2E-1 hello", False, "gateway not reachable within 180 s")
            return 1
        client = Client(sock, received)
        seen: list = []

        hello = client.next(10)
        check("E2E-1 hello", bool(hello) and hello.get("type") == "hello"
              and hello.get("device") == "/dev/vport0p1",
              f"{json.dumps(hello)} after {time.monotonic() - t_qemu:.1f} s")

        # E2E-2: collect measurements.
        meas = []
        while len(meas) < 8:
            msg = client.wait_for(lambda x: x.get("type") == "measurement", 15, seen)
            if not msg:
                break
            meas.append(msg)
        steps_ok = all(b["seq"] == (a["seq"] + 10) % 65536 and b["t_ms"] > a["t_ms"]
                       for a, b in zip(meas, meas[1:]))
        plausible = all(-40 <= m["temp_c"] <= 125 and 0 <= m["rh_pct"] <= 100 for m in meas)
        check("E2E-2 measurements", len(meas) >= 8 and steps_ok and plausible,
              f"{len(meas)} received, seq {[m['seq'] for m in meas]}, "
              f"T {meas[0]['temp_c'] if meas else '-'}..{meas[-1]['temp_c'] if meas else '-'} C")

        # E2E-3: inject a 2 s sensor I/O error on the node.
        node.stdin.write(b"node fault ioerr\n"); node.stdin.flush()
        time.sleep(2)
        node.stdin.write(b"node fault none\n"); node.stdin.flush()
        flagged = client.wait_for(lambda x: x.get("type") == "measurement"
                                  and "sensor_error" in x.get("flags", []), 10, seen)
        check("E2E-3 fault propagates", flagged is not None,
              json.dumps(flagged) if flagged else "no measurement with sensor_error within 10 s")

        # E2E-5: stop the node; the gateway must report the link stale.
        node.send_signal(signal.SIGTERM)
        node.wait(timeout=5)
        t_stop = time.monotonic()
        stale = client.wait_for(lambda x: x.get("type") == "event" and x.get("event") == "stale",
                                STALE_S + 5, seen)
        dt = time.monotonic() - t_stop
        check("E2E-5 stale on node stop", stale is not None and dt <= STALE_S + 2,
              f"{json.dumps(stale)} {dt:.1f} s after the node stopped" if stale
              else "no stale event")

        # E2E-4: nothing rejected or lost on the way.
        bad = [x for x in seen if x.get("type") == "rejected"
               or (x.get("type") == "event" and x.get("event") == "seq_gap")]
        check("E2E-4 no rejects or gaps", not bad,
              f"{sum(1 for x in seen if x.get('type') == 'measurement')} measurements, "
              f"{len(bad)} rejected/gap lines")
    finally:
        for p in (node, qemu):
            if p.poll() is None:
                p.kill()
        for f in (node_log, qemu_log, received):
            f.close()

    failed = [r for r in results if not r[1]]
    print(f"[e2e] {'PASS' if not failed else 'FAIL'}: {len(results) - len(failed)}/"
          f"{len(results)} checks passed; logs in {OUT.relative_to(REPO)}/", flush=True)
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
