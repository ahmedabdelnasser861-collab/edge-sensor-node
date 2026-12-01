#!/usr/bin/env python3
"""Read and decode sensor-node frames from a serial port / pseudo-terminal.

This is an independent implementation of docs/frame-format.md (it does not
reuse the C code), used to check the node's output before the Rust gateway
exists.

    scripts/frame_dump.py /dev/pts/3            # run forever
    scripts/frame_dump.py /dev/pts/3 --count 5  # stop after 5 valid frames
"""

import argparse
import errno
import os
import struct
import sys
import termios
import tty

SOF = b"\xa5\x5a"
FRAME_LEN = 18
FLAG_NAMES = {0x01: "WARMUP", 0x02: "SENSOR_ERR", 0x04: "QUEUE_DROP", 0x08: "WDT"}


def crc16_ccitt_false(data: bytes) -> int:
    crc = 0xFFFF
    for byte in data:
        crc ^= byte << 8
        for _ in range(8):
            crc = ((crc << 1) ^ 0x1021) if crc & 0x8000 else (crc << 1)
            crc &= 0xFFFF
    return crc


def try_decode(buf: bytes):
    """Return (frame_dict, None) or (None, reason) for buf[0:18]."""
    if buf[0:2] != SOF:
        return None, "sof"
    version, ftype, length = buf[2], buf[3], buf[4]
    if version != 1:
        return None, "version"
    if ftype != 1:
        return None, "type"
    if length != 11:
        return None, "len"
    (crc_rx,) = struct.unpack_from("<H", buf, 16)
    if crc_rx != crc16_ccitt_false(buf[2:16]):
        return None, "crc"
    seq, t_ms, temp, rh, flags = struct.unpack_from("<HIhHB", buf, 5)
    if flags & 0xF0:
        return None, "flags"
    return {
        "seq": seq,
        "t_ms": t_ms,
        "temp_c": temp / 100.0,
        "rh_pct": rh / 100.0,
        "flags": flags,
    }, None


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("port", help="serial device or pseudo-terminal path")
    ap.add_argument("--count", type=int, default=0, help="stop after N valid frames")
    args = ap.parse_args()

    fd = os.open(args.port, os.O_RDONLY | os.O_NOCTTY)
    tty.setraw(fd)  # binary-safe: no line discipline, no echo
    termios.tcflush(fd, termios.TCIFLUSH)

    buf = b""
    valid = 0
    rejected = 0
    while args.count == 0 or valid < args.count:
        try:
            chunk = os.read(fd, 64)
        except OSError as err:
            # On Linux, reading a pty whose master side was closed (node
            # exited) fails with EIO: treat it as end of stream.
            if err.errno == errno.EIO:
                break
            raise
        if not chunk:
            break
        buf += chunk
        while len(buf) >= FRAME_LEN:
            idx = buf.find(SOF)
            if idx < 0:
                buf = buf[-1:]  # keep a possible first SOF byte
                break
            buf = buf[idx:]
            if len(buf) < FRAME_LEN:
                break  # truncated so far, wait for more bytes
            frame, reason = try_decode(buf[:FRAME_LEN])
            if frame is None:
                rejected += 1
                print(f"reject ({reason}): {buf[:FRAME_LEN].hex(' ')}", file=sys.stderr)
                buf = buf[1:]  # resync: drop one byte and search again
                continue
            flags = "|".join(n for m, n in FLAG_NAMES.items() if frame["flags"] & m) or "-"
            print(
                f"seq={frame['seq']:5d} t={frame['t_ms']:7d} ms  "
                f"T={frame['temp_c']:7.2f} C  RH={frame['rh_pct']:6.2f} %  "
                f"flags={flags:<10} raw={buf[:FRAME_LEN].hex(' ')}",
                flush=True,
            )
            buf = buf[FRAME_LEN:]
            valid += 1
            if args.count and valid >= args.count:
                break
    print(f"valid={valid} rejected={rejected}", file=sys.stderr)
    return 0


if __name__ == "__main__":
    sys.exit(main())
