#!/usr/bin/env bash
# Build and test everything, exactly as CI does. Runs inside the edge-dev
# container, locally or in GitHub Actions:
#
#   scripts/dev.sh scripts/ci.sh                # build + all tests
#   scripts/dev.sh scripts/ci.sh --build-only   # build the node only (Linux job)
#
# Steps: set up the west workspace (if needed), fetch the pinned Zephyr,
# build the application for native_sim, run all Twister scenarios, and
# write a Markdown summary to build/twister/summary.md.
set -euo pipefail

REPO_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
TOPDIR="$(dirname "$REPO_DIR")"
REPO_NAME="$(basename "$REPO_DIR")"
PLATFORM="native_sim"

section() { printf '\n=== %s ===\n' "$*"; }

section "Toolchain"
west --version
cmake --version | head -1
gcc --version | head -1
echo "ZEPHYR_TOOLCHAIN_VARIANT=${ZEPHYR_TOOLCHAIN_VARIANT:-<unset>}"

section "West workspace"
cd "$TOPDIR"
if [ ! -d .west ]; then
    west init -l "$REPO_NAME"
fi
# --narrow + depth 1: fetch only the pinned revision, not the full history.
west update --narrow --fetch-opt=--depth=1
west list

cd "$REPO_DIR"

section "Build app/sensor_node for $PLATFORM"
west build -p -b "$PLATFORM" app/sensor_node -d build/sensor_node

if [ "${1:-}" = "--build-only" ]; then
    echo "--build-only: skipping Twister"
    exit 0
fi

section "Twister: unit tests (tests/) and integration scenarios (app/)"
rc=0
west twister -T tests -T app -p "$PLATFORM" -O build/twister --inline-logs || rc=$?

section "Summary"
ZEPHYR_REVISION="$(cd "$TOPDIR" && west list -f "{revision}" zephyr)" \
    python3 scripts/twister_summary.py build/twister/twister.json | tee build/twister/summary.md
exit "$rc"
