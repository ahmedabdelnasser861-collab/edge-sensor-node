# SPDX-License-Identifier: Apache-2.0
# Portable libraries, compiled into the Zephyr image only when enabled.
zephyr_sources_ifdef(CONFIG_EDGE_MOVING_AVG moving_avg.c)
zephyr_sources_ifdef(CONFIG_EDGE_FRAME frame.c)
