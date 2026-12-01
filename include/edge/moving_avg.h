/*
 * Integer moving-average filter (caller-provided buffer, no malloc).
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef EDGE_MOVING_AVG_H_
#define EDGE_MOVING_AVG_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

struct moving_avg {
	int32_t *buf;  /* caller-provided ring buffer of `window` samples */
	size_t window; /* number of samples averaged when full */
	size_t count;  /* samples currently held, 0..window */
	size_t head;   /* index the next sample is written to */
	int64_t sum;   /* running sum of the held samples */
};

/* Initialise a filter over a caller-provided buffer. */
bool moving_avg_init(struct moving_avg *f, int32_t *buf, size_t window);

/* Drop all samples, keep buffer and window. */
void moving_avg_reset(struct moving_avg *f);

/* Add a sample and return the new average. */
int32_t moving_avg_push(struct moving_avg *f, int32_t sample);

/* Current average, or 0 if no samples were pushed. */
int32_t moving_avg_value(const struct moving_avg *f);

/* True once `window` samples have been pushed. */
static inline bool moving_avg_full(const struct moving_avg *f)
{
	return f->count == f->window;
}

#ifdef __cplusplus
}
#endif

#endif /* EDGE_MOVING_AVG_H_ */
