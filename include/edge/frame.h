/*
 * Sensor node -> gateway frame (18 bytes, see docs/frame-format.md).
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef EDGE_FRAME_H_
#define EDGE_FRAME_H_

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define FRAME_SOF0            0xA5U
#define FRAME_SOF1            0x5AU
#define FRAME_VERSION         1U
#define FRAME_TYPE_MEASUREMENT 1U

#define FRAME_HEADER_LEN      5U  /* SOF(2) + version + type + len */
#define FRAME_MEAS_PAYLOAD_LEN 11U
#define FRAME_CRC_LEN         2U
#define FRAME_MEAS_LEN        (FRAME_HEADER_LEN + FRAME_MEAS_PAYLOAD_LEN + FRAME_CRC_LEN)

/* flags */
#define FRAME_FLAG_FILTER_WARMUP 0x01U /* moving-average window not yet full */
#define FRAME_FLAG_SENSOR_ERROR  0x02U /* sensor read failed since last frame */
#define FRAME_FLAG_QUEUE_DROP    0x04U /* samples dropped since last frame */
#define FRAME_FLAG_WDT_EXPIRED   0x08U /* a thread missed its watchdog deadline */
#define FRAME_FLAGS_KNOWN        0x0FU /* other bits are reserved, must be 0 */

/* Decoded content of a measurement frame (wire units). */
struct frame_measurement {
	uint16_t seq;
	uint32_t t_ms;
	int16_t temp_cdeg;  /* 0.01 °C */
	uint16_t rh_cpct;   /* 0.01 %RH */
	uint8_t flags;
};

/* Result codes (negative = error). */
enum frame_result {
	FRAME_OK = 0,
	FRAME_ERR_ARG = -1,     /* NULL pointer */
	FRAME_ERR_NOSPACE = -2, /* output buffer too small */
	FRAME_ERR_SHORT = -3,   /* fewer bytes than a full frame */
	FRAME_ERR_SOF = -4,     /* wrong start-of-frame bytes */
	FRAME_ERR_VERSION = -5, /* unsupported version */
	FRAME_ERR_TYPE = -6,    /* unknown frame type */
	FRAME_ERR_LEN = -7,     /* len field does not match the type */
	FRAME_ERR_CRC = -8,     /* checksum mismatch */
	FRAME_ERR_FLAGS = -9,   /* reserved flag bits set */
};

/* CRC-16/CCITT-FALSE: poly 0x1021, init 0xFFFF, no reflection, no final XOR. */
uint16_t frame_crc16(const uint8_t *data, size_t len);

/* Encode a measurement frame. */
int frame_encode_measurement(const struct frame_measurement *m, uint8_t *buf, size_t buf_len);

/* Validate and decode one measurement frame starting at buf[0]. */
int frame_decode_measurement(const uint8_t *buf, size_t len, struct frame_measurement *m);

/* milli -> centi units, rounded and saturated to int16. */
int16_t frame_temp_from_milli(int32_t milli_deg);

/* Same for humidity, saturated to 0..UINT16_MAX. */
uint16_t frame_rh_from_milli(int32_t milli_pct);

#ifdef __cplusplus
}
#endif

#endif /* EDGE_FRAME_H_ */
