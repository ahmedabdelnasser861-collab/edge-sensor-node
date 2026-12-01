/*
 * Edge Sensor Node - application entry point.
 *
 * Step 2 (temporary): read the simulated sensor through the generic Zephyr
 * sensor API and exercise its fault modes. Step 3 replaces this loop with
 * the sensor and processing threads.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <stdlib.h>
#include <zephyr/device.h>
#include <zephyr/drivers/sensor.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>

#include <edge/drivers/fake_th.h>

LOG_MODULE_REGISTER(sensor_node, LOG_LEVEL_INF);

/* Resolved at build time from the "ambient-sensor" devicetree alias. */
static const struct device *const sensor = DEVICE_DT_GET(DT_ALIAS(ambient_sensor));

static void read_and_log(void)
{
	struct sensor_value t, rh;
	int rc = sensor_sample_fetch(sensor);

	if (rc != 0) {
		LOG_ERR("sample_fetch failed: %d", rc);
		return;
	}
	sensor_channel_get(sensor, SENSOR_CHAN_AMBIENT_TEMP, &t);
	sensor_channel_get(sensor, SENSOR_CHAN_HUMIDITY, &rh);

	const int64_t t_mc = sensor_value_to_milli(&t);
	const int64_t rh_mpct = sensor_value_to_milli(&rh);

	LOG_INF("T=%s%d.%03d C  RH=%d.%03d %%", (t_mc < 0) ? "-" : "",
		(int)(llabs(t_mc) / 1000), (int)(llabs(t_mc) % 1000), (int)(rh_mpct / 1000),
		(int)(rh_mpct % 1000));
}

int main(void)
{
	LOG_INF("Edge Sensor Node booted on %s", CONFIG_BOARD_TARGET);

	if (!device_is_ready(sensor)) {
		LOG_ERR("sensor %s not ready", sensor->name);
		return -ENODEV;
	}

	for (int i = 0; i < 5; i++) {
		read_and_log();
		k_sleep(K_SECONDS(1));
	}

	LOG_INF("--- fault injection demo ---");
	fake_th_set_fault(sensor, FAKE_TH_FAULT_OUT_OF_RANGE);
	read_and_log();
	fake_th_set_fault(sensor, FAKE_TH_FAULT_IO_ERROR);
	read_and_log();
	fake_th_set_fault(sensor, FAKE_TH_FAULT_NONE);
	read_and_log();

	return 0;
}
