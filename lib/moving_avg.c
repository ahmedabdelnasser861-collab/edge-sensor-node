/*
 * Integer moving-average filter, see <edge/moving_avg.h>.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <edge/moving_avg.h>

/* Divide and round to nearest, halves away from zero (n > 0). */
static int32_t div_round(int64_t sum, int64_t n)
{
	return (int32_t)((sum >= 0) ? (sum + n / 2) / n : (sum - n / 2) / n);
}

bool moving_avg_init(struct moving_avg *f, int32_t *buf, size_t window)
{
	if (f == NULL || buf == NULL || window == 0U) {
		return false;
	}
	f->buf = buf;
	f->window = window;
	moving_avg_reset(f);
	return true;
}

void moving_avg_reset(struct moving_avg *f)
{
	f->count = 0U;
	f->head = 0U;
	f->sum = 0;
}

int32_t moving_avg_push(struct moving_avg *f, int32_t sample)
{
	if (f->count == f->window) {
		/* Full: the slot at head holds the oldest sample. */
		f->sum -= f->buf[f->head];
	} else {
		f->count++;
	}

	f->buf[f->head] = sample;
	f->sum += sample;
	f->head = (f->head + 1U) % f->window;

	return div_round(f->sum, (int64_t)f->count);
}

int32_t moving_avg_value(const struct moving_avg *f)
{
	return (f->count == 0U) ? 0 : div_round(f->sum, (int64_t)f->count);
}
