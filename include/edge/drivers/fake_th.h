/*
 * Public interface of the simulated temperature/humidity sensor
 * ("edge,fake-th"). Normal use goes through the generic Zephyr sensor API
 * (sensor_sample_fetch / sensor_channel_get). This header only adds the
 * driver-specific fault injection used for testing.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef EDGE_DRIVERS_FAKE_TH_H_
#define EDGE_DRIVERS_FAKE_TH_H_

#include <zephyr/drivers/sensor.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Faults the simulated sensor can be told to produce. */
enum fake_th_fault {
	/** Normal operation. */
	FAKE_TH_FAULT_NONE = 0,
	/** Fetch succeeds but values are frozen (stale data). */
	FAKE_TH_FAULT_STUCK,
	/** Fetch succeeds with physically impossible values (150 °C, 120 %RH). */
	FAKE_TH_FAULT_OUT_OF_RANGE,
	/** Fetch fails with -EIO, like a bus error on real hardware. */
	FAKE_TH_FAULT_IO_ERROR,
	FAKE_TH_FAULT_COUNT,
};

/** Driver-specific attribute (first value of the private range). */
#define FAKE_TH_ATTR_FAULT ((enum sensor_attribute)SENSOR_ATTR_PRIV_START)

/** Values reported in FAKE_TH_FAULT_OUT_OF_RANGE mode. */
#define FAKE_TH_OOR_TEMP_MC  150000
#define FAKE_TH_OOR_RH_MPCT  120000

/**
 * @brief Select the fault mode of a fake_th device.
 *
 * @return 0 on success, -EINVAL for an unknown fault.
 */
static inline int fake_th_set_fault(const struct device *dev, enum fake_th_fault fault)
{
	const struct sensor_value v = { .val1 = (int32_t)fault, .val2 = 0 };

	return sensor_attr_set(dev, SENSOR_CHAN_ALL, FAKE_TH_ATTR_FAULT, &v);
}

#ifdef __cplusplus
}
#endif

#endif /* EDGE_DRIVERS_FAKE_TH_H_ */
