#!/usr/bin/env bash
# Live test: Zephyr node (native_sim) -> pty -> edge-gateway -> TCP JSON lines.
#
# Runs node and gateway in ONE container (a pty is only visible inside its
# own container). Uses the edge-dev image, which can run the 32-bit
# native_sim binary; the gateway is the x86_64 host build.
#
#   scripts/dev.sh scripts/gateway_live.sh
#
# Prerequisites (built beforehand):
#   build/sensor_node/zephyr/zephyr.exe     (west build -b native_sim app/sensor_node)
#   gateway/target/release/edge-gateway     (scripts/linux-dev.sh: cargo build --release)
#
# The node is driven through its shell: sensor I/O error from 3 s to 8 s
# (gateway must report stale + recovered), then a thread stall at 11 s
# (watchdog reboot; gateway must reconnect and report node_restart).
# Logs and the received JSON lines go to build/live/.
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")/.."

NODE=build/sensor_node/zephyr/zephyr.exe
GW=gateway/target/release/edge-gateway
OUT=build/live
DURATION_S=${DURATION_S:-22}
PORT=5000

for f in "$NODE" "$GW"; do
    [ -x "$f" ] || { echo "missing $f (build it first)" >&2; exit 1; }
done
rm -rf "$OUT" && mkdir -p "$OUT"

# 1. Node, with a scripted shell session on its stdin (UART0).
(
    sleep 3;  echo "node fault ioerr"
    sleep 5;  echo "node fault none"
    sleep 3;  echo "node stall sensor"
    sleep "$DURATION_S"
) | "$NODE" > "$OUT/node.log" 2>&1 &
NODE_PID=$!

# 2. Wait for the node to print its uplink pty path.
PTY=""
for _ in $(seq 50); do
    PTY=$(grep -o "uart_1 connected to pseudotty: [^ ]*" "$OUT/node.log" | head -1 | awk '{print $5}' || true)
    [ -n "$PTY" ] && break
    sleep 0.1
done
[ -n "$PTY" ] || { echo "node did not report its pty" >&2; kill $NODE_PID; exit 1; }
echo "node uplink: $PTY"

# 3. Gateway on that pty.
"$GW" --device "$PTY" --listen "127.0.0.1:$PORT" --stats-s 5 \
    > "$OUT/gateway.stdout" 2> "$OUT/gateway.log" &
GW_PID=$!

# 4. A TCP client records every JSON line for DURATION_S seconds.
python3 -I - "$PORT" "$DURATION_S" "$OUT/client.jsonl" <<'PY'
import socket, sys, time
port, duration, path = int(sys.argv[1]), float(sys.argv[2]), sys.argv[3]
deadline = time.monotonic() + duration
for _ in range(50):
    try:
        s = socket.create_connection(("127.0.0.1", port), timeout=1)
        break
    except OSError:
        time.sleep(0.1)
else:
    sys.exit("gateway not reachable")
s.settimeout(0.5)
buf = b""
with open(path, "wb") as f:
    while time.monotonic() < deadline:
        try:
            chunk = s.recv(4096)
        except socket.timeout:
            continue
        if not chunk:
            break
        f.write(chunk)
PY

kill "$GW_PID" "$NODE_PID" 2>/dev/null || true
wait 2>/dev/null || true
echo "done: $(wc -l < "$OUT/client.jsonl") JSON lines in $OUT/client.jsonl"
