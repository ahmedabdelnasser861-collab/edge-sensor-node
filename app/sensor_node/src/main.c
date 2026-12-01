/*
 * Edge Sensor Node - application entry point.
 *
 * main() only wires the system together in a defined order:
 *   1. task watchdog, 2. uplink UART, 3. processing thread (consumer),
 *   4. sensor thread (producer). Starting the consumer first means no
 *   early samples pile up.
 * After that main() returns; the threads keep running.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>

#include "app.h"

LOG_MODULE_REGISTER(sensor_node, LOG_LEVEL_INF);

/* Raw samples from the sensor thread to the processing thread.
 * Messages are copied by value; 4-byte alignment for struct th_sample.
 */
K_MSGQ_DEFINE(sample_q, sizeof(struct th_sample), CONFIG_SENSOR_NODE_QUEUE_LEN, 4);

int main(void)
{
	int rc;

	LOG_INF("Edge Sensor Node booted on %s", CONFIG_BOARD_TARGET);

	rc = supervisor_init();
	if (rc != 0) {
		return rc;
	}

	rc = uplink_init();
	if (rc != 0) {
		return rc;
	}

	proc_thread_start();

	rc = sensor_thread_start();
	if (rc != 0) {
		return rc;
	}

	if (CONFIG_SENSOR_NODE_SELFTEST_STALL_MS > 0) {
		k_msleep(CONFIG_SENSOR_NODE_SELFTEST_STALL_MS);
		LOG_WRN("self-test: injecting stall into 'proc' thread");
		supervisor_request_stall(APP_THREAD_PROC);
	}

	return 0;
}
