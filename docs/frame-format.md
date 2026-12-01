# Sensor node → gateway frame format (version 1)

The sensor node sends one **measurement frame** per
`CONFIG_SENSOR_NODE_FRAME_EVERY` processed samples (default: 10 samples at
100 ms = 1 frame/s) on the UART selected by the `gateway-uart` devicetree
alias. On `native_sim` this UART is a Linux pseudo-terminal; the node prints
its path at start-up:

```
uart_1 connected to pseudotty: /dev/pts/3
```

Reference implementation: [`include/edge/frame.h`](../include/edge/frame.h),
[`lib/frame.c`](../lib/frame.c). Independent decoder for checking:
[`scripts/frame_dump.py`](../scripts/frame_dump.py).

## Layout

All multi-byte fields are **little-endian**. Total length: **18 bytes**.

| Offset | Size | Field     | Type | Description |
|-------:|-----:|-----------|------|-------------|
| 0      | 2    | `sof`     | –    | Start of frame: `0xA5 0x5A` |
| 2      | 1    | `version` | u8   | Format version, `1` |
| 3      | 1    | `type`    | u8   | `1` = measurement |
| 4      | 1    | `len`     | u8   | Payload length, `11` for a measurement |
| 5      | 2    | `seq`     | u16  | Sequence number of the sample the values belong to; +1 per sample, wraps at 65535 |
| 7      | 4    | `t_ms`    | u32  | Node uptime when the sample was taken, ms |
| 11     | 2    | `temp`    | i16  | Filtered temperature, 0.01 °C (two's complement) |
| 13     | 2    | `rh`      | u16  | Filtered relative humidity, 0.01 %RH |
| 15     | 1    | `flags`   | u8   | See below |
| 16     | 2    | `crc`     | u16  | CRC-16/CCITT-FALSE over bytes 2..15 (`version` … `flags`) |

### Flags

| Bit | Mask   | Name             | Meaning |
|----:|--------|------------------|---------|
| 0   | `0x01` | `FILTER_WARMUP`  | Moving-average window not yet full; values are averaged over fewer samples |
| 1   | `0x02` | `SENSOR_ERROR`   | At least one sensor read failed since the previous frame |
| 2   | `0x04` | `QUEUE_DROP`     | At least one sample was dropped (queue full) since the previous frame |
| 3   | `0x08` | `WDT_EXPIRED`    | A supervised thread missed its watchdog deadline (only visible with `CONFIG_SENSOR_NODE_WDT_REBOOT=n`) |
| 4–7 | `0xF0` | reserved         | Must be 0; a receiver rejects frames with reserved bits set |

### CRC

CRC-16/CCITT-FALSE: polynomial `0x1021`, initial value `0xFFFF`, input and
output not reflected, no final XOR. Check value: `crc("123456789") = 0x29B1`.
The SOF bytes are excluded so the CRC protects only the content.

## Example

Two frames captured from the running node on `native_sim` (decoded by
`scripts/frame_dump.py`):

```
a5 5a | 01 | 01 | 0b | 09 00 | 84 03 00 00 | c9 08 | f8 10 | 00 | 37 4f
 SOF   ver  type len   seq=9   t_ms=900      2249    4344    flags crc=0x4F37
                                             =22.49°C =43.44%RH  =0
```

```
a5 5a | 01 | 01 | 0b | 31 00 | d0 20 00 00 | 42 09 | 5a 0f | 02 | 43 69
 SOF   ver  type len  seq=49   t_ms=8400     2370    3930    flags crc=0x6943
                                             =23.70°C =39.30%RH  =SENSOR_ERROR
```

The second frame is the first one after an injected sensor fault: the node
rejected implausible and failed readings, restarted its filter after the
data gap and set `SENSOR_ERROR`.

## Receiver rules

A receiver reading a byte stream must:

1. **Resynchronise** by searching for `0xA5 0x5A`. A `0xA5 0x5A` pair can
   also occur inside a payload, so a candidate is only accepted after all
   checks below pass; otherwise drop one byte and search again.
2. Check `version == 1`, `type == 1`, `len == 11`.
3. Wait for the full 18 bytes (handle truncated input without blocking forever).
4. Verify the CRC.
5. Reject reserved flag bits.
6. Apply **bounds checks** on the decoded values: temperature −40…+125 °C,
   humidity 0…100 %RH. The node already filters implausible readings (see
   below), but the gateway must not trust that: a node with older or faulty
   firmware can still send a well-formed frame with impossible values
   (defence in depth).
7. Use `seq` to detect lost frames (gaps) and node restarts (`seq` and `t_ms`
   jump back).
8. Treat **silence** as a fault: frames are only sent for valid samples, so
   while the sensor fails (or the node hangs/reboots) nothing arrives. With the
   default 1 frame/s, report the node as stale after e.g. 3 s without a frame.

## What the node guarantees before sending

- Readings outside the sensor's measuring range (−40…125 °C, 0…100 %RH)
  are rejected on the node and never reach the filter; they are counted and
  reported via `SENSOR_ERROR`.
- After a gap of more than `CONFIG_SENSOR_NODE_FILTER_RESET_GAP_MS`
  (default 500 ms) the moving average restarts, so a frame never mixes data
  from before and after an outage; the following frames carry
  `FILTER_WARMUP` until the window is full again.
- `seq` counts only valid samples, so the gateway sees no `seq` gap for
  rejected readings; outages show up as a jump in `t_ms` instead.

## Why a fixed binary frame and not CBOR / JSON

- **Fixed size** (18 bytes): no dynamic memory, trivial buffer sizing on the
  MCU, constant transmit time on the link.
- **No library** needed on the node; the encoder is ~100 lines of portable C.
- **Easy to validate**: length, version, CRC and bounds are all simple checks,
  which matters for a gateway that must reject corrupted serial data.
- **Trade-off**: not self-describing; any change needs a new `version`.
  CBOR (e.g. Zephyr's `zcbor`) would be the better choice if the set of fields
  changed often or many message types were needed.
