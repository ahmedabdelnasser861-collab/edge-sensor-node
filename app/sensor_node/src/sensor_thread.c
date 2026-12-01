/*
 * Sensor thread: samples the ambient sensor at a fixed period and pushes
 * raw readings into sample_q.
 *
 * Design rules:
 *  - Fixed rate without drift: we sleep until an absolute deadline
 *    (K_TIMEOUT_ABS_MS), not "period after we finished", so execution time
 *    and jitter do not accumulate.
 *  - The producer never blocks on the consumer: if the queue is full we drop
 *    the OLDEST sample (fresh data matters more than old data) and count it.
 *  - Counters are atomics, so this high-priority thread never waits on a
 *    lock held by a lower-priority thread.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <zephyr/device.h>
#include <zephyr/drivers/sensor.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/sys/atomic.h>

#include "app.h"

LOG_MODULE_REGISTER(sensor_thread, LOG_LEVEL_INF);

#define SENSOR_STACK_SIZE 2048
#define SENSOR_PRIORITY   5 /* higher than processing (lower number) */

static const struct device *const sensor = DEVICE_DT_GET(DT_ALIAS(ambient_sensor));

K_THREAD_STACK_DEFINE(sensor_stack, SENSOR_STACK_SIZE);
static struct k_thread sensor_thread_data;

static atomic_t fetch_errors;
static atomic_t range_errors;
static atomic_t queue_drops;
static atomic_t overruns;

/*
 * Plausibility limits: the measuring range of a typical digital T/RH
 * sensor (e.g. SHT4x: -40..125 °C, 0..100 %RH). Anything outside cannot be
 * a valid measurement and must not reach the filter, where one bad value
 * would distort the average for a whole window.
 */
#define TEMP_MIN_MC (-40000)
#define TEMP_MAX_MC 125000
#define RH_MIN_MPCT 0
#define RH_MAX_MPCT 100000

static bool plausible(const struct th_sample *s)
{
	return s->temp_mc >= TEMP_MIN_MC && s->temp_mc <= TEMP_MAX_MC &&
	       s->rh_mpct >= RH_MIN_MPCT && s->rh_mpct <= RH_MAX_MPCT;
}

static int read_sensor(struct th_sample *s)
{
	struct sensor_value t;
	struct sensor_value rh;
	int rc = sensor_sample_fetch(sensor);

	if (rc != 0) {
		return rc;
	}
	rc = sensor_channel_get(sensor, SENSOR_CHAN_AMBIENT_TEMP, &t);
	if (rc == 0) {
		rc = sensor_channel_get(sensor, SENSOR_CHAN_HUMIDITY, &rh);
	}
	if (rc != 0) {
		return rc;
	}

	s->temp_mc = (int32_t)sensor_value_to_milli(&t);
	s->rh_mpct = (int32_t)sensor_value_to_milli(&rh);
	s->ts_ms = k_uptime_get_32();
	return 0;
}

static void enqueue_drop_oldest(const struct th_sample *s)
{
	struct th_sample discarded;

	while (k_msgq_put(&sample_q, s, K_NO_WAIT) != 0) {
		/* Queue full: remove the oldest entry and try again. */
		(void)k_msgq_get(&sample_q, &discarded, K_NO_WAIT);
		atomic_inc(&queue_drops);
	}
}

static void sensor_thread(void *p1, void *p2, void *p3)
{
	ARG_UNUSED(p1);
	ARG_UNUSED(p2);
	ARG_UNUSED(p3);

	const int64_t period = CONFIG_SENSOR_NODE_SAMPLE_PERIOD_MS;
	int64_t deadline = k_uptime_get();
	uint16_t seq = 0;
	uint32_t bad_in_a_row = 0;

	supervisor_register(APP_THREAD_SENSOR, CONFIG_SENSOR_NODE_SENSOR_WDT_MS);

	while (true) {
		struct th_sample s;
		int rc;

		supervisor_check_stall(APP_THREAD_SENSOR);

		rc = read_sensor(&s);
		if (rc == 0 && !plausible(&s)) {
			atomic_inc(&range_errors);
			rc = -ERANGE;
		} else if (rc != 0) {
			atomic_inc(&fetch_errors);
		}

		if (rc == 0) {
			if (bad_in_a_row > 0U) {
				LOG_INF("sensor recovered after %u bad samples", bad_in_a_row);
				bad_in_a_row = 0U;
			}
			s.seq = seq++;
			enqueue_drop_oldest(&s);
		} else if (bad_in_a_row++ == 0U) {
			/* Log the transition only, not every failed sample. */
			LOG_WRN("sensor %s (%d)", (rc == -ERANGE) ? "value out of range" : "read failed",
				rc);
		}

		/* Alive: feed even if the sensor failed. The watchdog checks that
		 * the thread runs, sensor health is reported separately.
		 */
		supervisor_feed(APP_THREAD_SENSOR);

		deadline += period;
		const int64_t now = k_uptime_get();

		if (deadline <= now) {
			/* We are late: skip the missed slots instead of bursting. */
			atomic_inc(&overruns);
			deadline = now + period;
		}
		k_sleep(K_TIMEOUT_ABS_MS(deadline));
	}
}

int sensor_thread_start(void)
{
	if (!device_is_ready(sensor)) {
		LOG_ERR("sensor %s not ready", sensor->name);
		return -ENODEV;
	}

	k_thread_create(&sensor_thread_data, sensor_stack, K_THREAD_STACK_SIZEOF(sensor_stack),
			sensor_thread, NULL, NULL, NULL, SENSOR_PRIORITY, 0, K_NO_WAIT);
	k_thread_name_set(&sensor_thread_data, "sensor");
	return 0;
}

void sensor_thread_counters(struct sensor_counters *c)
{
	c->fetch_errors = (uint32_t)atomic_get(&fetch_errors);
	c->range_errors = (uint32_t)atomic_get(&range_errors);
	c->queue_drops = (uint32_t)atomic_get(&queue_drops);
	c->overruns = (uint32_t)atomic_get(&overruns);
}
