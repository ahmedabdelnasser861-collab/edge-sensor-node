#!/usr/bin/env python3
"""Boot a QEMU guest, log in on its console, run commands, power off.

    scripts/qemu_smoke.py [--timeout S] -- <qemu command...>

Waits for the login prompt, logs in as root (Buildroot default: no
password), runs each command given with --run, prints the console output and
powers the guest off. Exit code 0 only if the guest booted, every command
ran and QEMU exited cleanly. Standard library only.
"""

import argparse
import os
import selectors
import subprocess
import sys
import time

PROMPT = b"# "


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--timeout", type=float, default=300, help="boot timeout in seconds")
    ap.add_argument("--run", action="append", default=[], help="command to run in the guest")
    ap.add_argument("qemu", nargs=argparse.REMAINDER, help="-- qemu command line")
    args = ap.parse_args()
    cmd = args.qemu[1:] if args.qemu[:1] == ["--"] else args.qemu
    if not cmd:
        ap.error("missing qemu command after --")

    t0 = time.monotonic()
    proc = subprocess.Popen(cmd, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                            stderr=subprocess.STDOUT)
    sel = selectors.DefaultSelector()
    sel.register(proc.stdout, selectors.EVENT_READ)
    seen = b""

    def wait_for(token: bytes, timeout: float) -> bool:
        nonlocal seen
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            if token in seen:
                return True
            for _key, _ in sel.select(timeout=0.5):
                chunk = os.read(proc.stdout.fileno(), 4096)
                if not chunk:
                    return token in seen
                sys.stdout.buffer.write(chunk)
                sys.stdout.flush()
                seen += chunk
        return token in seen

    def send(line: str) -> None:
        proc.stdin.write(line.encode() + b"\n")
        proc.stdin.flush()

    ok = wait_for(b"login:", args.timeout)
    boot_s = time.monotonic() - t0
    if not ok:
        print(f"\n[smoke] FAIL: no login prompt within {args.timeout:.0f} s", file=sys.stderr)
        proc.kill()
        return 1
    print(f"\n[smoke] login prompt after {boot_s:.1f} s", file=sys.stderr)

    seen = b""
    send("root")
    if not wait_for(PROMPT, 30):
        print("[smoke] FAIL: no shell prompt after login", file=sys.stderr)
        proc.kill()
        return 1

    for c in args.run:
        seen = b""
        send(c)
        if not wait_for(PROMPT, 60):
            print(f"[smoke] FAIL: command did not finish: {c}", file=sys.stderr)
            proc.kill()
            return 1

    send("poweroff")
    try:
        rc = proc.wait(timeout=60)
    except subprocess.TimeoutExpired:
        proc.kill()
        print("[smoke] FAIL: guest did not power off", file=sys.stderr)
        return 1
    print(f"\n[smoke] PASS: booted in {boot_s:.1f} s, ran {len(args.run)} commands, "
          f"QEMU exit code {rc}", file=sys.stderr)
    return 0 if rc == 0 else 1


if __name__ == "__main__":
    sys.exit(main())
