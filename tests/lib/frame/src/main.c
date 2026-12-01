/*
 * Unit tests for the sensor node -> gateway frame (lib/frame.c).
 *
 * The golden vector below is a frame captured from the running node on
 * native_sim and decoded independently by scripts/frame_dump.py. The Rust
 * gateway tests use the same bytes, so all implementations agree.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <stdint.h>
#include <string.h>
#include <zephyr/ztest.h>

#include <edge/frame.h>

/* seq=9, t_ms=900, 22.49 °C, 43.44 %RH, flags=0 */
static const uint8_t golden[FRAME_MEAS_LEN] = {
	0xa5, 0x5a, 0x01, 0x01, 0x0b, 0x09, 0x00, 0x84, 0x03,
	0x00, 0x00, 0xc9, 0x08, 0xf8, 0x10, 0x00, 0x37, 0x4f,
};

static const struct frame_measurement golden_m = {
	.seq = 9, .t_ms = 900, .temp_cdeg = 2249, .rh_cpct = 4344, .flags = 0,
};

ZTEST_SUITE(frame, NULL, NULL, NULL, NULL, NULL);

/* ---- CRC ---------------------------------------------------------------- */

ZTEST(frame, test_crc16_ccitt_false_check_value)
{
	/* Standard check value of CRC-16/CCITT-FALSE. */
	zassert_equal(frame_crc16((const uint8_t *)"123456789", 9), 0x29B1);
}

ZTEST(frame, test_crc16_of_nothing_is_init_value)
{
	zassert_equal(frame_crc16(NULL, 0), 0xFFFF);
}

/* ---- encoder ------------------------------------------------------------ */

ZTEST(frame, test_encode_matches_golden_vector)
{
	uint8_t buf[FRAME_MEAS_LEN];

	zassert_equal(frame_encode_measurement(&golden_m, buf, sizeof(buf)), FRAME_MEAS_LEN);
	zassert_mem_equal(buf, golden, FRAME_MEAS_LEN);
}

ZTEST(frame, test_frame_length_is_18)
{
	zassert_equal(FRAME_MEAS_LEN, 18);
}

ZTEST(frame, test_encode_rejects_bad_arguments)
{
	uint8_t buf[FRAME_MEAS_LEN];

	zassert_equal(frame_encode_measurement(NULL, buf, sizeof(buf)), FRAME_ERR_ARG);
	zassert_equal(frame_encode_measurement(&golden_m, NULL, sizeof(buf)), FRAME_ERR_ARG);
	zassert_equal(frame_encode_measurement(&golden_m, buf, FRAME_MEAS_LEN - 1),
		      FRAME_ERR_NOSPACE);
}

ZTEST(frame, test_encode_does_not_write_past_buffer)
{
	uint8_t buf[FRAME_MEAS_LEN + 4];

	memset(buf, 0xEE, sizeof(buf));
	frame_encode_measurement(&golden_m, buf, sizeof(buf));
	for (size_t i = FRAME_MEAS_LEN; i < sizeof(buf); i++) {
		zassert_equal(buf[i], 0xEE, "byte %u overwritten", (unsigned int)i);
	}
}

ZTEST(frame, test_multibyte_fields_are_little_endian)
{
	const struct frame_measurement m = {
		.seq = 0x1234, .t_ms = 0xA1B2C3D4, .temp_cdeg = -2, .rh_cpct = 0xBEEF,
	};
	uint8_t buf[FRAME_MEAS_LEN];

	frame_encode_measurement(&m, buf, sizeof(buf));
	zassert_equal(buf[5], 0x34);
	zassert_equal(buf[6], 0x12);
	zassert_equal(buf[7], 0xD4);
	zassert_equal(buf[10], 0xA1);
	zassert_equal(buf[11], 0xFE, "-2 must be two's complement 0xFFFE");
	zassert_equal(buf[12], 0xFF);
	zassert_equal(buf[13], 0xEF);
	zassert_equal(buf[14], 0xBE);
}

/* ---- decoder: valid input ----------------------------------------------- */

ZTEST(frame, test_decode_golden_vector)
{
	struct frame_measurement m;

	zassert_equal(frame_decode_measurement(golden, sizeof(golden), &m), FRAME_OK);
	zassert_equal(m.seq, 9);
	zassert_equal(m.t_ms, 900);
	zassert_equal(m.temp_cdeg, 2249);
	zassert_equal(m.rh_cpct, 4344);
	zassert_equal(m.flags, 0);
}

ZTEST(frame, test_round_trip_extreme_values)
{
	const struct frame_measurement cases[] = {
		{ .seq = 0, .t_ms = 0, .temp_cdeg = 0, .rh_cpct = 0, .flags = 0 },
		{ .seq = UINT16_MAX, .t_ms = UINT32_MAX, .temp_cdeg = INT16_MAX,
		  .rh_cpct = UINT16_MAX, .flags = FRAME_FLAGS_KNOWN },
		{ .seq = 1, .t_ms = 1, .temp_cdeg = INT16_MIN, .rh_cpct = 1,
		  .flags = FRAME_FLAG_SENSOR_ERROR },
		{ .seq = 42, .t_ms = 123456, .temp_cdeg = -4000, .rh_cpct = 10000,
		  .flags = FRAME_FLAG_FILTER_WARMUP },
	};

	for (size_t i = 0; i < ARRAY_SIZE(cases); i++) {
		uint8_t buf[FRAME_MEAS_LEN];
		struct frame_measurement out;

		zassert_equal(frame_encode_measurement(&cases[i], buf, sizeof(buf)),
			      FRAME_MEAS_LEN);
		zassert_equal(frame_decode_measurement(buf, sizeof(buf), &out), FRAME_OK,
			      "case %u", (unsigned int)i);
		zassert_equal(out.seq, cases[i].seq);
		zassert_equal(out.t_ms, cases[i].t_ms);
		zassert_equal(out.temp_cdeg, cases[i].temp_cdeg, "case %u", (unsigned int)i);
		zassert_equal(out.rh_cpct, cases[i].rh_cpct);
		zassert_equal(out.flags, cases[i].flags);
	}
}

ZTEST(frame, test_decode_ignores_trailing_bytes)
{
	uint8_t buf[FRAME_MEAS_LEN + 3];
	struct frame_measurement m;

	memcpy(buf, golden, FRAME_MEAS_LEN);
	buf[18] = 0xA5; /* start of the next frame */
	buf[19] = 0x5A;
	buf[20] = 0x01;
	zassert_equal(frame_decode_measurement(buf, sizeof(buf), &m), FRAME_OK);
}

/* ---- decoder: malformed and truncated input ------------------------------ */

ZTEST(frame, test_decode_rejects_null)
{
	struct frame_measurement m;

	zassert_equal(frame_decode_measurement(NULL, FRAME_MEAS_LEN, &m), FRAME_ERR_ARG);
	zassert_equal(frame_decode_measurement(golden, FRAME_MEAS_LEN, NULL), FRAME_ERR_ARG);
}

ZTEST(frame, test_decode_rejects_every_truncation)
{
	struct frame_measurement m;

	/* Every prefix shorter than a full frame must be reported as short,
	 * never decoded and never read beyond len.
	 */
	for (size_t len = 0; len < FRAME_MEAS_LEN; len++) {
		zassert_equal(frame_decode_measurement(golden, len, &m), FRAME_ERR_SHORT,
			      "len %u", (unsigned int)len);
	}
}

static int decode_modified(size_t index, uint8_t value)
{
	uint8_t buf[FRAME_MEAS_LEN];
	struct frame_measurement m;

	memcpy(buf, golden, sizeof(buf));
	buf[index] = value;
	return frame_decode_measurement(buf, sizeof(buf), &m);
}

ZTEST(frame, test_decode_rejects_bad_header_fields)
{
	zassert_equal(decode_modified(0, 0x00), FRAME_ERR_SOF);
	zassert_equal(decode_modified(1, 0xA5), FRAME_ERR_SOF);
	zassert_equal(decode_modified(2, 0x02), FRAME_ERR_VERSION);
	zassert_equal(decode_modified(3, 0x07), FRAME_ERR_TYPE);
	zassert_equal(decode_modified(4, 0x0C), FRAME_ERR_LEN);
	zassert_equal(decode_modified(4, 0xFF), FRAME_ERR_LEN, "huge len must not over-read");
}

ZTEST(frame, test_decode_rejects_bad_crc)
{
	zassert_equal(decode_modified(16, golden[16] ^ 0x01), FRAME_ERR_CRC);
	zassert_equal(decode_modified(17, golden[17] ^ 0x80), FRAME_ERR_CRC);
	zassert_equal(decode_modified(11, golden[11] + 1), FRAME_ERR_CRC, "payload change");
}

ZTEST(frame, test_every_single_bit_error_is_detected)
{
	/* Flip each of the 144 bits once. A CRC-16 detects all single-bit
	 * errors; header checks catch the flips in the SOF bytes.
	 */
	for (size_t byte = 0; byte < FRAME_MEAS_LEN; byte++) {
		for (int bit = 0; bit < 8; bit++) {
			zassert_not_equal(decode_modified(byte, golden[byte] ^ (uint8_t)BIT(bit)),
					  FRAME_OK, "flip byte %u bit %d not detected",
					  (unsigned int)byte, bit);
		}
	}
}

ZTEST(frame, test_decode_rejects_reserved_flags_even_with_valid_crc)
{
	const struct frame_measurement m = { .seq = 1, .flags = 0x10 };
	uint8_t buf[FRAME_MEAS_LEN];
	struct frame_measurement out;

	frame_encode_measurement(&m, buf, sizeof(buf));
	zassert_equal(frame_decode_measurement(buf, sizeof(buf), &out), FRAME_ERR_FLAGS);
}

/* ---- unit conversion ---------------------------------------------------- */

ZTEST(frame, test_temp_conversion_rounds_to_nearest)
{
	zassert_equal(frame_temp_from_milli(22494), 2249);
	zassert_equal(frame_temp_from_milli(22495), 2250);
	zassert_equal(frame_temp_from_milli(-22494), -2249);
	zassert_equal(frame_temp_from_milli(-22495), -2250);
	zassert_equal(frame_temp_from_milli(4), 0);
	zassert_equal(frame_temp_from_milli(-4), 0);
	zassert_equal(frame_temp_from_milli(-5), -1);
}

ZTEST(frame, test_temp_conversion_saturates)
{
	zassert_equal(frame_temp_from_milli(400000), INT16_MAX);
	zassert_equal(frame_temp_from_milli(-400000), INT16_MIN);
	zassert_equal(frame_temp_from_milli(INT32_MAX), INT16_MAX);
	zassert_equal(frame_temp_from_milli(INT32_MIN), INT16_MIN);
}

ZTEST(frame, test_rh_conversion_rounds_and_saturates)
{
	zassert_equal(frame_rh_from_milli(43441), 4344);
	zassert_equal(frame_rh_from_milli(43445), 4345);
	zassert_equal(frame_rh_from_milli(-1), 0);
	zassert_equal(frame_rh_from_milli(1000000), UINT16_MAX);
}
