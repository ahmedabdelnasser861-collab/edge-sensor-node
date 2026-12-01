# SPDX-License-Identifier: Apache-2.0
# Module-level CMake: pulled into every Zephyr build in this workspace.

zephyr_include_directories(include)

add_subdirectory(drivers)
add_subdirectory(lib)
