/*
 * Edge Sensor Node - application entry point.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>

LOG_MODULE_REGISTER(sensor_node, LOG_LEVEL_INF);

int main(void)
{
	LOG_INF("Edge Sensor Node booted on %s", CONFIG_BOARD_TARGET);
	return 0;
}
