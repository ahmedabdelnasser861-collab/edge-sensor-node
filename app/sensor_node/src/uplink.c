/*
 * Uplink to the gateway: writes encoded frames to the UART selected by the
 * "gateway-uart" devicetree alias.
 *
 * On native_sim that UART is a Linux pseudo-terminal (/dev/pts/N) printed
 * at start-up; the gateway opens it like a serial port. Polling TX is
 * enough for 18 bytes per second. On real hardware, use interrupt-driven
 * or async (DMA) TX so the processing thread does not busy-wait.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <zephyr/device.h>
#include <zephyr/drivers/uart.h>
#include <zephyr/logging/log.h>

#include "app.h"

LOG_MODULE_REGISTER(uplink, LOG_LEVEL_INF);

static const struct device *const uplink_uart = DEVICE_DT_GET(DT_ALIAS(gateway_uart));

int uplink_init(void)
{
	if (!device_is_ready(uplink_uart)) {
		LOG_ERR("uplink UART %s not ready", uplink_uart->name);
		return -ENODEV;
	}
	LOG_INF("uplink on %s", uplink_uart->name);
	return 0;
}

void uplink_send(const uint8_t *buf, size_t len)
{
	for (size_t i = 0; i < len; i++) {
		uart_poll_out(uplink_uart, buf[i]);
	}
}
