/*
 * Simulated temperature / relative humidity sensor ("edge,fake-th").
 *
 * There is no hardware here: each sample_fetch() computes
 *     value = base + amplitude * sin(2*pi * uptime / period) + noise
 * using integer math only, so the same code would run on an MCU without
 * an FPU. Noise comes from a seeded xorshift32 generator, which makes the
 * output reproducible for tests.
 *
 * Concurrency: sample_fetch() and channel_get() are expected to be called
 * from one thread (the sensor thread). The fault mode is an atomic so a
 * shell command in another thread can change it safely.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#define DT_DRV_COMPAT edge_fake_th

#include <errno.h>
#include <zephyr/device.h>
#include <zephyr/drivers/sensor.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/sys/util.h>

#include <edge/drivers/fake_th.h>

LOG_MODULE_REGISTER(fake_th, CONFIG_SENSOR_LOG_LEVEL);

#define RH_MIN_MPCT 0
#define RH_MAX_MPCT 100000

/* Angles in decidegrees: a full sine period is 3600, half of it 1800. */
#define DECIDEG_PER_TURN  3600U
#define DECIDEG_HALF_TURN 1800
/* sin_permille() returns values scaled by 1000. */
#define PERMILLE 1000

/* Shift triple (13, 17, 5) of Marsaglia's 32-bit xorshift generator
 * ("Xorshift RNGs", J. Stat. Software, 2003): full period 2^32 - 1.
 */
#define XORSHIFT_A 13
#define XORSHIFT_B 17
#define XORSHIFT_C 5

/* Per-instance constants, generated from devicetree at build time (ROM). */
struct fake_th_config {
	int32_t base_temp_mc;
	int32_t temp_amp_mc;
	int32_t temp_noise_mc;
	int32_t base_rh_mpct;
	int32_t rh_amp_mpct;
	int32_t rh_noise_mpct;
	uint32_t period_ms;
	uint32_t seed;
};

/* Per-instance mutable state (RAM). */
struct fake_th_data {
	int32_t temp_mc;
	int32_t rh_mpct;
	uint32_t rng;
	atomic_t fault;
};

/*
 * sin() in permille (-1000..1000) for an angle in decidegrees (0..3599),
 * using Bhaskara I's approximation on each half wave:
 *     sin(x) ~= 16 x (pi - x) / (5 pi^2 - 4 x (pi - x)),   0 <= x <= pi
 * Max error is about 0.2 %, which is plenty for simulated room climate.
 */
static int32_t sin_permille(uint32_t decideg)
{
	const int64_t pi = DECIDEG_HALF_TURN; /* 180.0 degrees */
	int32_t sign = 1;
	int64_t x = decideg % DECIDEG_PER_TURN;

	if (x >= pi) {
		x -= pi;
		sign = -1;
	}

	const int64_t p = x * (pi - x);
	const int64_t num = 16 * p * PERMILLE;
	const int64_t den = 5 * pi * pi - 4 * p;

	return sign * (int32_t)(num / den);
}

/* xorshift32 (Marsaglia). State must never be 0. */
static uint32_t xorshift32(uint32_t *state)
{
	uint32_t x = *state;

	x ^= x << XORSHIFT_A;
	x ^= x >> XORSHIFT_B;
	x ^= x << XORSHIFT_C;
	*state = x;
	return x;
}

/* Uniform integer noise in [-peak, +peak]. */
static int32_t noise(uint32_t *state, int32_t peak)
{
	if (peak <= 0) {
		return 0;
	}
	return (int32_t)(xorshift32(state) % (uint32_t)(2 * peak + 1)) - peak;
}

static int fake_th_sample_fetch(const struct device *dev, enum sensor_channel chan)
{
	const struct fake_th_config *cfg = dev->config;
	struct fake_th_data *data = dev->data;

	if (chan != SENSOR_CHAN_ALL && chan != SENSOR_CHAN_AMBIENT_TEMP &&
	    chan != SENSOR_CHAN_HUMIDITY) {
		return -ENOTSUP;
	}

	switch ((enum fake_th_fault)atomic_get(&data->fault)) {
	case FAKE_TH_FAULT_IO_ERROR:
		return -EIO;
	case FAKE_TH_FAULT_STUCK:
		return 0; /* keep the previous values */
	case FAKE_TH_FAULT_OUT_OF_RANGE:
		data->temp_mc = FAKE_TH_OOR_TEMP_MC;
		data->rh_mpct = FAKE_TH_OOR_RH_MPCT;
		return 0;
	default:
		break;
	}

	const uint64_t now_ms = (uint64_t)k_uptime_get();
	const uint32_t phase = (uint32_t)((now_ms % cfg->period_ms) * DECIDEG_PER_TURN / cfg->period_ms);
	const int32_t s = sin_permille(phase);

	data->temp_mc = cfg->base_temp_mc + (int32_t)((int64_t)cfg->temp_amp_mc * s / PERMILLE) +
			noise(&data->rng, cfg->temp_noise_mc);

	/* Humidity moves opposite to temperature, as it does in a real room. */
	int32_t rh = cfg->base_rh_mpct - (int32_t)((int64_t)cfg->rh_amp_mpct * s / PERMILLE) +
		     noise(&data->rng, cfg->rh_noise_mpct);

	data->rh_mpct = CLAMP(rh, RH_MIN_MPCT, RH_MAX_MPCT);

	return 0;
}

static int fake_th_channel_get(const struct device *dev, enum sensor_channel chan,
			       struct sensor_value *val)
{
	const struct fake_th_data *data = dev->data;

	switch (chan) {
	case SENSOR_CHAN_AMBIENT_TEMP: /* degrees Celsius */
		return sensor_value_from_milli(val, data->temp_mc);
	case SENSOR_CHAN_HUMIDITY: /* percent relative humidity */
		return sensor_value_from_milli(val, data->rh_mpct);
	default:
		return -ENOTSUP;
	}
}

static int fake_th_attr_set(const struct device *dev, enum sensor_channel chan,
			    enum sensor_attribute attr, const struct sensor_value *val)
{
	struct fake_th_data *data = dev->data;

	ARG_UNUSED(chan);

	if (attr != FAKE_TH_ATTR_FAULT) {
		return -ENOTSUP;
	}
	if (val->val1 < 0 || val->val1 >= FAKE_TH_FAULT_COUNT) {
		return -EINVAL;
	}

	atomic_set(&data->fault, val->val1);
	LOG_WRN("%s: fault mode set to %d", dev->name, val->val1);
	return 0;
}

static DEVICE_API(sensor, fake_th_api) = {
	.sample_fetch = fake_th_sample_fetch,
	.channel_get = fake_th_channel_get,
	.attr_set = fake_th_attr_set,
};

static int fake_th_init(const struct device *dev)
{
	const struct fake_th_config *cfg = dev->config;
	struct fake_th_data *data = dev->data;

	data->rng = (cfg->seed != 0U) ? cfg->seed : 1U;
	data->temp_mc = cfg->base_temp_mc;
	data->rh_mpct = cfg->base_rh_mpct;
	atomic_set(&data->fault, FAKE_TH_FAULT_NONE);

	LOG_INF("%s ready (base %d m°C / %d m%%RH, period %u ms)", dev->name,
		cfg->base_temp_mc, cfg->base_rh_mpct, cfg->period_ms);
	return 0;
}

/*
 * One config/data pair and one device object per enabled devicetree node
 * with compatible "edge,fake-th". Property names map to C tokens:
 * "base-temp-mc" -> base_temp_mc.
 */
#define FAKE_TH_DEFINE(inst)                                                                   \
	BUILD_ASSERT(DT_INST_PROP(inst, period_ms) > 0, "fake-th: period-ms must be > 0");    \
                                                                                               \
	static struct fake_th_data fake_th_data_##inst;                                       \
                                                                                               \
	static const struct fake_th_config fake_th_config_##inst = {                          \
		.base_temp_mc = DT_INST_PROP(inst, base_temp_mc),                             \
		.temp_amp_mc = DT_INST_PROP(inst, temp_amplitude_mc),                         \
		.temp_noise_mc = DT_INST_PROP(inst, temp_noise_mc),                           \
		.base_rh_mpct = DT_INST_PROP(inst, base_humidity_mpct),                       \
		.rh_amp_mpct = DT_INST_PROP(inst, humidity_amplitude_mpct),                   \
		.rh_noise_mpct = DT_INST_PROP(inst, humidity_noise_mpct),                     \
		.period_ms = DT_INST_PROP(inst, period_ms),                                   \
		.seed = DT_INST_PROP(inst, seed),                                             \
	};                                                                                     \
                                                                                               \
	SENSOR_DEVICE_DT_INST_DEFINE(inst, fake_th_init, NULL, &fake_th_data_##inst,           \
				     &fake_th_config_##inst, POST_KERNEL,                      \
				     CONFIG_SENSOR_INIT_PRIORITY, &fake_th_api);

DT_INST_FOREACH_STATUS_OKAY(FAKE_TH_DEFINE)
