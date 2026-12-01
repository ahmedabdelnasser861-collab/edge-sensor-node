/*
 * Shell commands for inspecting and testing the node:
 *
 *   node status                      latest values, filter state, counters
 *   node frame                       hex dump of the last frame sent
 *   node fault <none|stuck|oor|ioerr>  inject a sensor fault
 *   node stall <sensor|proc>         hang a thread (watchdog must fire)
 *
 * Shell commands run in the shell thread, so they only use thread-safe
 * interfaces: app_status_get() (mutex), atomics, and the sensor API.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <stdlib.h>
#include <string.h>
#include <zephyr/device.h>
#include <zephyr/shell/shell.h>

#include <edge/drivers/fake_th.h>

#include "app.h"

static const struct device *const sensor = DEVICE_DT_GET(DT_ALIAS(ambient_sensor));

static int cmd_status(const struct shell *sh, size_t argc, char **argv)
{
	struct app_status st;

	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	app_status_get(&st);

	shell_print(sh, "uptime      : %u ms", k_uptime_get_32());
	shell_print(sh, "last sample : seq=%u t=%u ms  T=" MILLI_FMT " C  RH=" MILLI_FMT " %%",
		    st.last_raw.seq, st.last_raw.ts_ms, MILLI_ARGS(st.last_raw.temp_mc),
		    MILLI_ARGS(st.last_raw.rh_mpct));
	shell_print(sh, "filtered    : T=" MILLI_FMT " C  RH=" MILLI_FMT " %%  (window %s)",
		    MILLI_ARGS(st.temp_avg_mc), MILLI_ARGS(st.rh_avg_mpct),
		    st.filter_full ? "full" : "warming up");
	shell_print(sh, "processed   : %u samples, %u frames sent, %u filter restarts",
		    st.processed, st.frames_sent, st.filter_resets);
	shell_print(sh, "errors      : fetch=%u range=%u queue_drops=%u overruns=%u",
		    st.sensor.fetch_errors, st.sensor.range_errors, st.sensor.queue_drops,
		    st.sensor.overruns);
	shell_print(sh, "watchdog    : sensor=%s proc=%s",
		    (st.wdt_expired & BIT(APP_THREAD_SENSOR)) ? "EXPIRED" : "ok",
		    (st.wdt_expired & BIT(APP_THREAD_PROC)) ? "EXPIRED" : "ok");
	return 0;
}

static int cmd_frame(const struct shell *sh, size_t argc, char **argv)
{
	struct app_status st;

	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	app_status_get(&st);
	if (st.frames_sent == 0U) {
		shell_print(sh, "no frame sent yet");
		return 0;
	}
	shell_hexdump(sh, st.last_frame, sizeof(st.last_frame));
	return 0;
}

static const char *const fault_names[FAKE_TH_FAULT_COUNT] = {
	[FAKE_TH_FAULT_NONE] = "none",
	[FAKE_TH_FAULT_STUCK] = "stuck",
	[FAKE_TH_FAULT_OUT_OF_RANGE] = "oor",
	[FAKE_TH_FAULT_IO_ERROR] = "ioerr",
};

static int cmd_fault(const struct shell *sh, size_t argc, char **argv)
{
	ARG_UNUSED(argc);

	for (int f = 0; f < FAKE_TH_FAULT_COUNT; f++) {
		if (strcmp(argv[1], fault_names[f]) == 0) {
			int rc = fake_th_set_fault(sensor, (enum fake_th_fault)f);

			if (rc != 0) {
				shell_error(sh, "set fault failed: %d", rc);
				return rc;
			}
			shell_print(sh, "sensor fault: %s", fault_names[f]);
			return 0;
		}
	}
	shell_error(sh, "unknown fault '%s' (none|stuck|oor|ioerr)", argv[1]);
	return -EINVAL;
}

static int cmd_stall(const struct shell *sh, size_t argc, char **argv)
{
	ARG_UNUSED(argc);

	for (int id = 0; id < APP_THREAD_COUNT; id++) {
		if (strcmp(argv[1], supervisor_thread_name(id)) == 0) {
			supervisor_request_stall(id);
			shell_warn(sh, "'%s' thread will stall; watchdog should fire", argv[1]);
			return 0;
		}
	}
	shell_error(sh, "unknown thread '%s' (sensor|proc)", argv[1]);
	return -EINVAL;
}

/* The SHELL_CMD* macros expand to a conditional whose branches clang-tidy
 * sees as identical (inside Zephyr's macro, not in our code).
 */
/* NOLINTBEGIN(bugprone-branch-clone) */
SHELL_STATIC_SUBCMD_SET_CREATE(node_cmds,
	SHELL_CMD(status, NULL, "Show latest values and counters", cmd_status),
	SHELL_CMD(frame, NULL, "Hex dump of the last frame sent", cmd_frame),
	SHELL_CMD_ARG(fault, NULL, "Inject sensor fault: fault <none|stuck|oor|ioerr>",
		      cmd_fault, 2, 0),
	SHELL_CMD_ARG(stall, NULL, "Hang a thread: stall <sensor|proc>", cmd_stall, 2, 0),
	SHELL_SUBCMD_SET_END);

SHELL_CMD_REGISTER(node, &node_cmds, "Edge sensor node commands", NULL);
/* NOLINTEND(bugprone-branch-clone) */
