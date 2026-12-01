#!/usr/bin/env bash
# Run a command inside the edge-dev container with the west workspace mounted.
#
#   scripts/dev.sh                      # interactive shell
#   scripts/dev.sh west build ...       # one-off command
#
# The workspace top directory (parent of this repo) is mounted at /work,
# and we run as the host user so files created in the container are yours.
#
# macOS only: the Zephyr source tree (/work/zephyr) lives in a Docker named
# volume instead of the shared macOS folder. Docker Desktop's VirtioFS file
# sharing showed an inconsistent view right after `west update` wrote ~10k
# files from inside the container (git reported hundreds of checked-out
# files as deleted, and CMake could not find drivers/pcie/host/Kconfig).
# A named volume lives on the Linux VM's own disk: consistent and faster.
# Your repo stays a normal shared folder, so you edit it on macOS as usual.
# On Linux (CI) everything is a plain bind mount.
set -euo pipefail

REPO_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
TOPDIR="$(dirname "$REPO_DIR")"
IMAGE="${EDGE_DEV_IMAGE:-edge-dev}"

# Docker Desktop installed per-user puts the CLI in ~/.docker/bin.
[ -x "$HOME/.docker/bin/docker" ] && PATH="$HOME/.docker/bin:$PATH"

TTY_FLAGS="-i"
[ -t 0 ] && TTY_FLAGS="-it"

if [ $# -eq 0 ]; then
    set -- bash
fi

EXTRA_MOUNTS=()
if [ "$(uname -s)" = "Darwin" ]; then
    # One volume per workspace, named after a hash of its path.
    VOLUME="edge-zephyr-$(printf '%s' "$TOPDIR" | shasum | cut -c1-8)"
    if ! docker volume inspect "$VOLUME" >/dev/null 2>&1; then
        docker volume create "$VOLUME" >/dev/null
        # New volumes are owned by root; hand this one to the host user.
        docker run --rm -v "$VOLUME":/v "$IMAGE" chown "$(id -u):$(id -g)" /v
        echo "dev.sh: created volume $VOLUME for /work/zephyr (run 'west update' to fill it)" >&2
    fi
    EXTRA_MOUNTS=(-v "$VOLUME":/work/zephyr)
fi

exec docker run --rm $TTY_FLAGS \
    -v "$TOPDIR":/work \
    ${EXTRA_MOUNTS[@]+"${EXTRA_MOUNTS[@]}"} \
    -w /work/edge-sensor-node \
    --user "$(id -u):$(id -g)" \
    "$IMAGE" "$@"
