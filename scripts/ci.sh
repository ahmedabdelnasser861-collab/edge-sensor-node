#!/usr/bin/env bash
# Build the app and run all Zephyr tests (same steps as CI).
#   scripts/dev.sh scripts/ci.sh
set -euo pipefail
REPO_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"

cd "$(dirname "$REPO_DIR")"
[ -d .west ] || west init -l "$(basename "$REPO_DIR")"
west update --narrow --fetch-opt=--depth=1

cd "$REPO_DIR"
west build -p -b native_sim app/sensor_node -d build/sensor_node
west twister -T tests -T app -p native_sim -O build/twister --inline-logs
