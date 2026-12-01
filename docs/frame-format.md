# Frame format (node → gateway)

The node sends one 18-byte frame per second on UART1 (on `native_sim` this
UART is a Linux pty, e.g. `/dev/pts/3`). All fields are little-endian.

| Offset | Size | Field | Notes |
|---:|---:|---|---|
| 0 | 2 | SOF | `0xA5 0x5A` |
| 2 | 1 | version | `1` |
| 3 | 1 | type | `1` = measurement |
| 4 | 1 | len | payload length, `11` |
| 5 | 2 | seq | sample number (wraps at 65535) |
| 7 | 4 | t_ms | node uptime in ms |
| 11 | 2 | temp | int16, 0.01 °C (filtered) |
| 13 | 2 | rh | uint16, 0.01 %RH (filtered) |
| 15 | 1 | flags | see below |
| 16 | 2 | crc | CRC-16/CCITT-FALSE over bytes 2..15 |

Flags: `0x01` filter warming up, `0x02` sensor error since last frame,
`0x04` samples dropped, `0x08` watchdog expired. Bits 4–7 must be 0.

CRC-16/CCITT-FALSE: polynomial `0x1021`, init `0xFFFF`, no reflection, no
final XOR. Check value: `crc("123456789") = 0x29B1`.

## Example (captured from the node)

```
a5 5a | 01 | 01 | 0b | 09 00 | 84 03 00 00 | c9 08 | f8 10 | 00 | 37 4f
 SOF   ver  type len  seq=9    t_ms=900      22.49°C 43.44%RH flags crc
```

## How the gateway reads it

1. Search for `A5 5A`. If any check fails, drop one byte and search again.
2. Check version, type and length; wait until all 18 bytes are there.
3. Check the CRC and the reserved flag bits.
4. Check the values are in range (−40…125 °C, 0…100 %RH).
5. No frame for 3 s = link is stale.

The node already drops out-of-range readings, but the gateway checks again.

## Why a fixed binary frame

Fixed size, no library needed on the node, and easy to check (length + CRC).
CBOR or JSON would be easier to extend but bigger and need a library.
