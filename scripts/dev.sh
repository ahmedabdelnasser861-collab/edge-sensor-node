#!/usr/bin/env bash
# Run a command in the edge-dev container (or a shell if no command given).
#   scripts/dev.sh west build -b native_sim app/sensor_node
#
# On macOS the Zephyr sources are kept in a Docker volume, because the
# shared macOS folder was too slow and unreliable for them.
set -euo pipefail

REPO_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
TOPDIR="$(dirname "$REPO_DIR")"
IMAGE="${EDGE_DEV_IMAGE:-edge-dev}"
[ -x "$HOME/.docker/bin/docker" ] && PATH="$HOME/.docker/bin:$PATH"

TTY_FLAGS="-i"
[ -t 0 ] && TTY_FLAGS="-it"
[ $# -eq 0 ] && set -- bash

WS_HASH="$(printf '%s' "$TOPDIR" | shasum | cut -c1-8)"

ensure_volume() {
    if ! docker volume inspect "$1" >/dev/null 2>&1; then
        docker volume create "$1" >/dev/null
        docker run --rm -v "$1":/v "$IMAGE" chown "$(id -u):$(id -g)" /v
    fi
}

MOUNTS=()
if [ "$(uname -s)" = "Darwin" ]; then
    ensure_volume "edge-zephyr-$WS_HASH"
    MOUNTS+=(-v "edge-zephyr-$WS_HASH":/work/zephyr)
fi
# Buildroot volume at /br (only for the Linux image, see linux-dev.sh)
if [ "${EDGE_DEV_BR_VOLUME:-0}" = "1" ]; then
    ensure_volume "edge-br-$WS_HASH"
    MOUNTS+=(-v "edge-br-$WS_HASH":/br -e CARGO_HOME=/br/cargo-home)
fi

exec docker run --rm $TTY_FLAGS \
    -v "$TOPDIR":/work \
    ${MOUNTS[@]+"${MOUNTS[@]}"} \
    -w /work/edge-sensor-node \
    --user "$(id -u):$(id -g)" \
    "$IMAGE" "$@"
