/*
 * Processing thread: consumes raw samples from sample_q, filters them with
 * a moving average, publishes the result in a shared status struct and
 * sends every CONFIG_SENSOR_NODE_FRAME_EVERY-th result to the gateway as a
 * binary frame (docs/frame-format.md).
 *
 * The status struct has several fields that must be read as one
 * consistent snapshot (raw sample + averages + counters), so it is
 * protected by a k_mutex. Zephyr mutexes support priority inheritance:
 * if a higher-priority reader blocks on the lock, this thread is boosted
 * until it releases it, which bounds priority inversion.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>

#include <edge/frame.h>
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

/* Counter values at the previous frame, to report "since last frame" flags. */
static struct sensor_counters prev;

static uint8_t frame_flags(bool filter_full)
{
	struct sensor_counters now;
	uint8_t flags = 0U;

	sensor_thread_counters(&now);

	if (!filter_full) {
		flags |= FRAME_FLAG_FILTER_WARMUP;
	}
	if (now.fetch_errors != prev.fetch_errors || now.range_errors != prev.range_errors) {
		flags |= FRAME_FLAG_SENSOR_ERROR;
	}
	if (now.queue_drops != prev.queue_drops) {
		flags |= FRAME_FLAG_QUEUE_DROP;
	}
	if (supervisor_expired_mask() != 0U) {
		flags |= FRAME_FLAG_WDT_EXPIRED;
	}
	prev = now;
	return flags;
}

/* Encode the filtered values of sample s and send them to the gateway. */
static void send_frame(const struct th_sample *s, int32_t t_avg, int32_t rh_avg, bool filter_full)
{
	const struct frame_measurement m = {
		.seq = s->seq,
		.t_ms = s->ts_ms,
		.temp_cdeg = frame_temp_from_milli(t_avg),
		.rh_cpct = frame_rh_from_milli(rh_avg),
		.flags = frame_flags(filter_full),
	};
	uint8_t buf[FRAME_MEAS_LEN];
	int n = frame_encode_measurement(&m, buf, sizeof(buf));

	if (n < 0) {
		LOG_ERR("frame encode failed: %d", n);
		return;
	}
	uplink_send(buf, (size_t)n);

	k_mutex_lock(&status_lock, K_FOREVER);
	memcpy(status.last_frame, buf, sizeof(buf));
	status.frames_sent++;
	k_mutex_unlock(&status_lock);
}

static void proc_thread(void *p1, void *p2, void *p3)
{
	ARG_UNUSED(p1);
	ARG_UNUSED(p2);
	ARG_UNUSED(p3);

	moving_avg_init(&temp_filter, temp_buf, ARRAY_SIZE(temp_buf));
	moving_avg_init(&rh_filter, rh_buf, ARRAY_SIZE(rh_buf));

	supervisor_register(APP_THREAD_PROC, CONFIG_SENSOR_NODE_PROC_WDT_MS);

	bool have_last = false;
	uint32_t last_ts = 0U;

	while (true) {
		struct th_sample s;

		supervisor_check_stall(APP_THREAD_PROC);

		int rc = k_msgq_get(&sample_q, &s, K_MSEC(PROC_WAIT_MS));

		supervisor_feed(APP_THREAD_PROC);
		if (rc != 0) {
			continue; /* timeout: no data, but we are alive */
		}

		/* After a gap (sensor failure, stall) the old samples describe a
		 * different moment: restart the average instead of mixing them in.
		 * Unsigned subtraction is correct across uptime wrap-around.
		 */
		const uint32_t gap_ms = s.ts_ms - last_ts;

		if (have_last && gap_ms > CONFIG_SENSOR_NODE_FILTER_RESET_GAP_MS) {
			moving_avg_reset(&temp_filter);
			moving_avg_reset(&rh_filter);
			k_mutex_lock(&status_lock, K_FOREVER);
			status.filter_resets++;
			k_mutex_unlock(&status_lock);
			LOG_INF("data gap of %u ms: filter restarted", gap_ms);
		}
		have_last = true;
		last_ts = s.ts_ms;

		const int32_t t_avg = moving_avg_push(&temp_filter, s.temp_mc);
		const int32_t rh_avg = moving_avg_push(&rh_filter, s.rh_mpct);
		const bool full = moving_avg_full(&temp_filter);
		uint32_t processed;

		k_mutex_lock(&status_lock, K_FOREVER);
		status.last_raw = s;
		status.temp_avg_mc = t_avg;
		status.rh_avg_mpct = rh_avg;
		status.filter_full = full;
		processed = ++status.processed;
		k_mutex_unlock(&status_lock);

		if ((processed % CONFIG_SENSOR_NODE_FRAME_EVERY) == 0U) {
			send_frame(&s, t_avg, rh_avg, full);
		}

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
	sensor_thread_counters(&out->sensor);
	out->wdt_expired = supervisor_expired_mask();
}
