/*
 * Unit tests for the integer moving-average filter (lib/moving_avg.c).
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <stdint.h>
#include <zephyr/ztest.h>

#include <edge/moving_avg.h>

#define WINDOW 4

static int32_t buf[WINDOW];
static struct moving_avg f;

/* Runs before every test: a fresh filter with a window of 4. */
static void before(void *fixture)
{
	ARG_UNUSED(fixture);
	zassert_true(moving_avg_init(&f, buf, WINDOW));
}

ZTEST_SUITE(moving_avg, NULL, NULL, before, NULL, NULL);

ZTEST(moving_avg, test_init_rejects_bad_arguments)
{
	struct moving_avg g;

	zassert_false(moving_avg_init(NULL, buf, WINDOW));
	zassert_false(moving_avg_init(&g, NULL, WINDOW));
	zassert_false(moving_avg_init(&g, buf, 0));
}

ZTEST(moving_avg, test_empty_filter_reports_zero)
{
	zassert_equal(moving_avg_value(&f), 0);
	zassert_false(moving_avg_full(&f));
}

ZTEST(moving_avg, test_first_sample_is_returned_unchanged)
{
	zassert_equal(moving_avg_push(&f, 22500), 22500);
}

ZTEST(moving_avg, test_partial_window_averages_received_samples)
{
	/* Warm-up: average over what we have, not over a zero-filled window. */
	moving_avg_push(&f, 10);
	zassert_equal(moving_avg_push(&f, 20), 15);
	zassert_equal(moving_avg_push(&f, 30), 20);
	zassert_false(moving_avg_full(&f));
}

ZTEST(moving_avg, test_full_window_drops_oldest_sample)
{
	moving_avg_push(&f, 10);
	moving_avg_push(&f, 20);
	moving_avg_push(&f, 30);
	zassert_equal(moving_avg_push(&f, 40), 25); /* 10,20,30,40 */
	zassert_true(moving_avg_full(&f));

	zassert_equal(moving_avg_push(&f, 50), 35);  /* 20,30,40,50 */
	zassert_equal(moving_avg_push(&f, 100), 55); /* 30,40,50,100 */
	zassert_equal(moving_avg_value(&f), 55);
}

ZTEST(moving_avg, test_step_response_settles_after_window)
{
	for (int i = 0; i < WINDOW; i++) {
		moving_avg_push(&f, 0);
	}
	/* A step from 0 to 1000 is fully visible after WINDOW samples. */
	zassert_equal(moving_avg_push(&f, 1000), 250);
	zassert_equal(moving_avg_push(&f, 1000), 500);
	zassert_equal(moving_avg_push(&f, 1000), 750);
	zassert_equal(moving_avg_push(&f, 1000), 1000);
}

ZTEST(moving_avg, test_rounding_is_half_away_from_zero)
{
	moving_avg_push(&f, 1);
	zassert_equal(moving_avg_push(&f, 2), 2, "1.5 must round to 2");

	moving_avg_reset(&f);
	moving_avg_push(&f, -1);
	zassert_equal(moving_avg_push(&f, -2), -2, "-1.5 must round to -2");

	moving_avg_reset(&f);
	moving_avg_push(&f, 1);
	moving_avg_push(&f, 1);
	zassert_equal(moving_avg_push(&f, 2), 1, "1.33 must round to 1");
}

ZTEST(moving_avg, test_negative_values)
{
	moving_avg_push(&f, -10000);
	moving_avg_push(&f, -20000);
	zassert_equal(moving_avg_push(&f, 3000), -9000);
}

ZTEST(moving_avg, test_extreme_values_do_not_overflow)
{
	/* The running sum is 64-bit: 4 * INT32_MAX does not fit in 32 bits. */
	for (int i = 0; i < WINDOW; i++) {
		moving_avg_push(&f, INT32_MAX);
	}
	zassert_equal(moving_avg_value(&f), INT32_MAX);

	moving_avg_reset(&f);
	for (int i = 0; i < WINDOW; i++) {
		moving_avg_push(&f, INT32_MIN);
	}
	zassert_equal(moving_avg_value(&f), INT32_MIN);
}

ZTEST(moving_avg, test_reset_forgets_old_samples)
{
	moving_avg_push(&f, 150000);
	moving_avg_push(&f, 150000);
	moving_avg_reset(&f);

	zassert_equal(moving_avg_value(&f), 0);
	zassert_false(moving_avg_full(&f));
	zassert_equal(moving_avg_push(&f, 23000), 23000, "old samples leaked after reset");
}

ZTEST(moving_avg, test_window_of_one_passes_samples_through)
{
	int32_t one[1];
	struct moving_avg g;

	zassert_true(moving_avg_init(&g, one, 1));
	zassert_equal(moving_avg_push(&g, 5), 5);
	zassert_equal(moving_avg_push(&g, -7), -7);
	zassert_true(moving_avg_full(&g));
}

ZTEST(moving_avg, test_long_run_matches_reference)
{
	/* Compare against a straightforward recomputation over many wraps of
	 * the ring buffer, to catch drift in the running sum.
	 */
	int32_t history[WINDOW] = { 0 };
	uint32_t x = 12345;

	for (int n = 1; n <= 1000; n++) {
		x = x * 1103515245U + 12345U; /* simple LCG for test input */
		const int32_t sample = (int32_t)(x >> 8) % 100000 - 50000;

		history[(n - 1) % WINDOW] = sample;
		const int count = (n < WINDOW) ? n : WINDOW;
		int64_t sum = 0;

		for (int i = 0; i < count; i++) {
			sum += history[i];
		}
		const int64_t ref = (sum >= 0) ? (sum + count / 2) / count
					       : (sum - count / 2) / count;

		zassert_equal(moving_avg_push(&f, sample), (int32_t)ref, "mismatch at sample %d",
			      n);
	}
}
