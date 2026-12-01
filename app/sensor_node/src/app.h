/*
 * Shared types and interfaces of the sensor_node application.
 *
 *   sensor thread --(k_msgq sample_q)--> processing thread --> app_status
 *        |                                     |              (k_mutex)
 *        +------------ task_wdt feed ----------+--> supervisor
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef SENSOR_NODE_APP_H_
#define SENSOR_NODE_APP_H_

#include <stdbool.h>
#include <stdint.h>
#include <zephyr/kernel.h>

#include <edge/frame.h>

/** One raw reading, passed by value through the message queue. */
struct th_sample {
	uint32_t ts_ms;  /**< uptime when sampled */
	uint16_t seq;    /**< increments per successful sample, wraps */
	int32_t temp_mc; /**< milli °C */
	int32_t rh_mpct; /**< milli %RH */
};

/** Counters owned by the sensor thread (lock-free atomics). */
struct sensor_counters {
	uint32_t fetch_errors; /**< sensor_sample_fetch()/channel_get() failures */
	uint32_t range_errors; /**< readings rejected by the plausibility check */
	uint32_t queue_drops;  /**< samples dropped because the queue was full */
	uint32_t overruns;     /**< sensor periods missed (thread ran late) */
};

/** Consistent snapshot of the node state (see app_status_get()). */
struct app_status {
	struct th_sample last_raw;
	int32_t temp_avg_mc;
	int32_t rh_avg_mpct;
	bool filter_full;
	uint32_t processed;     /**< samples consumed by the processing thread */
	uint32_t filter_resets; /**< filter restarts after a gap in the data */
	struct sensor_counters sensor;
	uint32_t wdt_expired;   /**< bit mask of enum app_thread_id */
	uint32_t frames_sent;
	uint8_t last_frame[FRAME_MEAS_LEN];
};

enum app_thread_id {
	APP_THREAD_SENSOR,
	APP_THREAD_PROC,
	APP_THREAD_COUNT,
};

/* Queue between the two threads (defined in main.c). */
extern struct k_msgq sample_q;

/* Threads */
int sensor_thread_start(void);
void proc_thread_start(void);
void sensor_thread_counters(struct sensor_counters *c);

/* Uplink to the gateway (UART selected by the gateway-uart alias) */
int uplink_init(void);
void uplink_send(const uint8_t *buf, size_t len);

/** Thread-safe copy of the current state. */
void app_status_get(struct app_status *out);

/* Supervision (task watchdog) */
int supervisor_init(void);
int supervisor_register(enum app_thread_id id, uint32_t timeout_ms);
void supervisor_feed(enum app_thread_id id);
uint32_t supervisor_expired_mask(void);
const char *supervisor_thread_name(enum app_thread_id id);

/* Fault injection: make a thread hang so its watchdog must fire. */
void supervisor_request_stall(enum app_thread_id id);
void supervisor_check_stall(enum app_thread_id id);

/* printf helpers for fixed-point milli values: LOG_INF("T=" MILLI_FMT, MILLI_ARGS(t)) */
#define MILLI_FMT       "%s%d.%03d"
#define MILLI_ABS(v)    ((v) < 0 ? -(int64_t)(v) : (int64_t)(v))
#define MILLI_ARGS(v)   ((v) < 0 ? "-" : ""), (int)(MILLI_ABS(v) / 1000), (int)(MILLI_ABS(v) % 1000)

#endif /* SENSOR_NODE_APP_H_ */
