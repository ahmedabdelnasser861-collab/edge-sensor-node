/*
 * Sensor node -> gateway frame encoder/decoder, see <edge/frame.h> and
 * docs/frame-format.md.
 *
 * Fields are written byte by byte in little-endian order instead of
 * memcpy'ing a packed struct: this is independent of the CPU's endianness,
 * alignment rules and compiler padding.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <edge/frame.h>

/* Offsets inside the frame */
#define OFF_SOF0    0U
#define OFF_SOF1    1U
#define OFF_VERSION 2U
#define OFF_TYPE    3U
#define OFF_LEN     4U
#define OFF_SEQ     5U
#define OFF_TMS     7U
#define OFF_TEMP    11U
#define OFF_RH      13U
#define OFF_FLAGS   15U
#define OFF_CRC     16U

/* CRC-16/CCITT-FALSE parameters */
#define CRC16_INIT 0xFFFFU
#define CRC16_POLY 0x1021U
#define CRC16_MSB  0x8000U

/* Wire units are 1/100, internal units 1/1000: divide by 10. */
#define MILLI_PER_CENTI 10

uint16_t frame_crc16(const uint8_t *data, size_t len)
{
	uint16_t crc = CRC16_INIT;

	for (size_t i = 0; i < len; i++) {
		crc ^= (uint16_t)((uint16_t)data[i] << 8);
		for (int bit = 0; bit < 8; bit++) {
			crc = (crc & CRC16_MSB) ? (uint16_t)((crc << 1) ^ CRC16_POLY)
						: (uint16_t)(crc << 1);
		}
	}
	return crc;
}

static void put_u16(uint8_t *p, uint16_t v)
{
	p[0] = (uint8_t)(v & 0xFFU);
	p[1] = (uint8_t)(v >> 8);
}

static void put_u32(uint8_t *p, uint32_t v)
{
	p[0] = (uint8_t)(v & 0xFFU);
	p[1] = (uint8_t)((v >> 8) & 0xFFU);
	p[2] = (uint8_t)((v >> 16) & 0xFFU);
	p[3] = (uint8_t)(v >> 24);
}

static uint16_t get_u16(const uint8_t *p)
{
	return (uint16_t)(p[0] | ((uint16_t)p[1] << 8));
}

static uint32_t get_u32(const uint8_t *p)
{
	return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
	       ((uint32_t)p[3] << 24);
}

int frame_encode_measurement(const struct frame_measurement *m, uint8_t *buf, size_t buf_len)
{
	if (m == NULL || buf == NULL) {
		return FRAME_ERR_ARG;
	}
	if (buf_len < FRAME_MEAS_LEN) {
		return FRAME_ERR_NOSPACE;
	}

	buf[OFF_SOF0] = FRAME_SOF0;
	buf[OFF_SOF1] = FRAME_SOF1;
	buf[OFF_VERSION] = FRAME_VERSION;
	buf[OFF_TYPE] = FRAME_TYPE_MEASUREMENT;
	buf[OFF_LEN] = FRAME_MEAS_PAYLOAD_LEN;
	put_u16(&buf[OFF_SEQ], m->seq);
	put_u32(&buf[OFF_TMS], m->t_ms);
	put_u16(&buf[OFF_TEMP], (uint16_t)m->temp_cdeg); /* two's complement */
	put_u16(&buf[OFF_RH], m->rh_cpct);
	buf[OFF_FLAGS] = m->flags;
	put_u16(&buf[OFF_CRC], frame_crc16(&buf[OFF_VERSION], OFF_CRC - OFF_VERSION));

	return (int)FRAME_MEAS_LEN;
}

int frame_decode_measurement(const uint8_t *buf, size_t len, struct frame_measurement *m)
{
	if (buf == NULL || m == NULL) {
		return FRAME_ERR_ARG;
	}
	if (len < FRAME_HEADER_LEN) {
		return FRAME_ERR_SHORT;
	}
	if (buf[OFF_SOF0] != FRAME_SOF0 || buf[OFF_SOF1] != FRAME_SOF1) {
		return FRAME_ERR_SOF;
	}
	if (buf[OFF_VERSION] != FRAME_VERSION) {
		return FRAME_ERR_VERSION;
	}
	if (buf[OFF_TYPE] != FRAME_TYPE_MEASUREMENT) {
		return FRAME_ERR_TYPE;
	}
	if (buf[OFF_LEN] != FRAME_MEAS_PAYLOAD_LEN) {
		return FRAME_ERR_LEN;
	}
	if (len < FRAME_MEAS_LEN) {
		return FRAME_ERR_SHORT;
	}
	if (get_u16(&buf[OFF_CRC]) != frame_crc16(&buf[OFF_VERSION], OFF_CRC - OFF_VERSION)) {
		return FRAME_ERR_CRC;
	}
	if ((buf[OFF_FLAGS] & (uint8_t)~FRAME_FLAGS_KNOWN) != 0U) {
		return FRAME_ERR_FLAGS;
	}

	m->seq = get_u16(&buf[OFF_SEQ]);
	m->t_ms = get_u32(&buf[OFF_TMS]);
	m->temp_cdeg = (int16_t)get_u16(&buf[OFF_TEMP]);
	m->rh_cpct = get_u16(&buf[OFF_RH]);
	m->flags = buf[OFF_FLAGS];
	return FRAME_OK;
}

/* milli -> centi, rounded to nearest, halves away from zero.
 * Done in 64 bits: in 32 bits, INT32_MAX + 5 would be signed overflow,
 * which is undefined behaviour in C (found with -fsanitize=undefined).
 */
static int64_t milli_to_centi(int32_t milli)
{
	const int64_t m = milli;

	const int64_t half = MILLI_PER_CENTI / 2;

	return (m >= 0) ? (m + half) / MILLI_PER_CENTI : (m - half) / MILLI_PER_CENTI;
}

int16_t frame_temp_from_milli(int32_t milli_deg)
{
	int64_t c = milli_to_centi(milli_deg);

	if (c > INT16_MAX) {
		return INT16_MAX;
	}
	if (c < INT16_MIN) {
		return INT16_MIN;
	}
	return (int16_t)c;
}

uint16_t frame_rh_from_milli(int32_t milli_pct)
{
	int64_t c = milli_to_centi(milli_pct);

	if (c < 0) {
		return 0U;
	}
	if (c > UINT16_MAX) {
		return UINT16_MAX;
	}
	return (uint16_t)c;
}
