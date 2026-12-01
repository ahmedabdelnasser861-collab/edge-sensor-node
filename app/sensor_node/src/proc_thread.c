/*
 * Processing thread: consumes raw samples from sample_q, filters them with
 * a moving average and publishes the result in a shared status struct.
 *
 * The status struct has several fields that must be read as one
 * consistent snapshot (raw sample + averages + counters), so it is
 * protected by a k_mutex. Zephyr mutexes support priority inheritance:
 * if a higher-priority reader blocks on the lock, this thread is boosted
 * until it releases it, which bounds priority inversion.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>

#include <edge/moving_avg.h>

#include "app.h"

LOG_MODULE_REGISTER(proc_thread, LOG_LEVEL_INF);

#define PROC_STACK_SIZE 2048
#define PROC_PRIORITY   7
/* Wait at most this long for data, so we can feed the watchdog even if
 * the sensor thread is silent. Must be well below the watchdog timeout.
 */
#define PROC_WAIT_MS    (CONFIG_SENSOR_NODE_PROC_WDT_MS / 4)

K_THREAD_STACK_DEFINE(proc_stack, PROC_STACK_SIZE);
static struct k_thread proc_thread_data;

static int32_t temp_buf[CONFIG_SENSOR_NODE_FILTER_WINDOW];
static int32_t rh_buf[CONFIG_SENSOR_NODE_FILTER_WINDOW];
static struct moving_avg temp_filter;
static struct moving_avg rh_filter;

K_MUTEX_DEFINE(status_lock);
static struct app_status status; /* guarded by status_lock */

static void proc_thread(void *p1, void *p2, void *p3)
{
	ARG_UNUSED(p1);
	ARG_UNUSED(p2);
	ARG_UNUSED(p3);

	moving_avg_init(&temp_filter, temp_buf, ARRAY_SIZE(temp_buf));
	moving_avg_init(&rh_filter, rh_buf, ARRAY_SIZE(rh_buf));

	supervisor_register(APP_THREAD_PROC, CONFIG_SENSOR_NODE_PROC_WDT_MS);

	while (true) {
		struct th_sample s;

		supervisor_check_stall(APP_THREAD_PROC);

		int rc = k_msgq_get(&sample_q, &s, K_MSEC(PROC_WAIT_MS));

		supervisor_feed(APP_THREAD_PROC);
		if (rc != 0) {
			continue; /* timeout: no data, but we are alive */
		}

		const int32_t t_avg = moving_avg_push(&temp_filter, s.temp_mc);
		const int32_t rh_avg = moving_avg_push(&rh_filter, s.rh_mpct);
		uint32_t processed;

		k_mutex_lock(&status_lock, K_FOREVER);
		status.last_raw = s;
		status.temp_avg_mc = t_avg;
		status.rh_avg_mpct = rh_avg;
		status.filter_full = moving_avg_full(&temp_filter);
		processed = ++status.processed;
		k_mutex_unlock(&status_lock);

		if (CONFIG_SENSOR_NODE_LOG_EVERY > 0 &&
		    (processed % CONFIG_SENSOR_NODE_LOG_EVERY) == 0U) {
			LOG_INF("seq=%u raw T=" MILLI_FMT " RH=" MILLI_FMT
				" | avg T=" MILLI_FMT " RH=" MILLI_FMT,
				s.seq, MILLI_ARGS(s.temp_mc), MILLI_ARGS(s.rh_mpct),
				MILLI_ARGS(t_avg), MILLI_ARGS(rh_avg));
		}
	}
}

void proc_thread_start(void)
{
	k_thread_create(&proc_thread_data, proc_stack, K_THREAD_STACK_SIZEOF(proc_stack),
			proc_thread, NULL, NULL, NULL, PROC_PRIORITY, 0, K_NO_WAIT);
	k_thread_name_set(&proc_thread_data, "proc");
}

void app_status_get(struct app_status *out)
{
	k_mutex_lock(&status_lock, K_FOREVER);
	*out = status;
	k_mutex_unlock(&status_lock);

	/* Lock-free counters owned by other contexts. */
	sensor_thread_counters(&out->fetch_errors, &out->queue_drops, &out->overruns);
	out->wdt_expired = supervisor_expired_mask();
}
