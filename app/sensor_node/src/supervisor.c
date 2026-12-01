/*
 * Thread supervision with Zephyr's task watchdog (subsys/task_wdt).
 *
 * Each supervised thread owns one task_wdt channel with its own timeout and
 * must call supervisor_feed() at least that often. task_wdt multiplexes all
 * channels onto one kernel timer (and, on real hardware, can feed one
 * hardware watchdog as a fallback in case the kernel itself hangs).
 *
 * The expiry callback runs in the system timer ISR: it must not block, so
 * it only uses atomics and the logger, then reboots (production) or just
 * records the expiry (simulation/test mode).
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/logging/log_ctrl.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/sys/reboot.h>
#include <zephyr/task_wdt/task_wdt.h>

#include "app.h"

LOG_MODULE_REGISTER(supervisor, LOG_LEVEL_INF);

static const char *const thread_names[APP_THREAD_COUNT] = {
	[APP_THREAD_SENSOR] = "sensor",
	[APP_THREAD_PROC] = "proc",
};

static int channels[APP_THREAD_COUNT] = { -1, -1 };
static atomic_t expired_mask;
static atomic_t stall_mask;

const char *supervisor_thread_name(enum app_thread_id id)
{
	return (id < APP_THREAD_COUNT) ? thread_names[id] : "?";
}

/* ISR context. */
static void wdt_expired(int channel_id, void *user_data)
{
	const enum app_thread_id id = (enum app_thread_id)(uintptr_t)user_data;

	ARG_UNUSED(channel_id);

	/* An expired channel is reported again on every other feed, so log
	 * only the first expiry per thread.
	 */
	if (!atomic_test_and_set_bit(&expired_mask, id)) {
		LOG_ERR("watchdog: '%s' thread missed its deadline", thread_names[id]);
	}

	if (IS_ENABLED(CONFIG_SENSOR_NODE_WDT_REBOOT)) {
		LOG_ERR("watchdog: rebooting");
		LOG_PANIC(); /* flush logs synchronously before the reset */
		sys_reboot(SYS_REBOOT_COLD);
	}
}

int supervisor_init(void)
{
	/* NULL: no hardware watchdog behind task_wdt in this simulation. */
	int rc = task_wdt_init(NULL);

	if (rc != 0) {
		LOG_ERR("task_wdt_init failed: %d", rc);
	}
	return rc;
}

int supervisor_register(enum app_thread_id id, uint32_t timeout_ms)
{
	int ch = task_wdt_add(timeout_ms, wdt_expired, (void *)(uintptr_t)id);

	if (ch < 0) {
		LOG_ERR("task_wdt_add(%s) failed: %d", thread_names[id], ch);
		return ch;
	}
	channels[id] = ch;
	LOG_INF("supervising '%s' thread, timeout %u ms", thread_names[id], timeout_ms);
	return 0;
}

void supervisor_feed(enum app_thread_id id)
{
	if (channels[id] >= 0) {
		(void)task_wdt_feed(channels[id]);
	}
}

uint32_t supervisor_expired_mask(void)
{
	return (uint32_t)atomic_get(&expired_mask);
}

void supervisor_request_stall(enum app_thread_id id)
{
	atomic_set_bit(&stall_mask, id);
}

void supervisor_check_stall(enum app_thread_id id)
{
	if (atomic_test_bit(&stall_mask, id)) {
		LOG_WRN("fault injection: '%s' thread stalls now", thread_names[id]);
		/* Simulates a hung thread (deadlock, endless loop, blocked bus). */
		k_sleep(K_FOREVER);
	}
}
