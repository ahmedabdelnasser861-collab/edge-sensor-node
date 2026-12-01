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

WS_HASH="$(printf '%s' "$TOPDIR" | shasum | cut -c1-8)"

# Create a named volume owned by the host user (new volumes belong to root).
ensure_volume() {
    if ! docker volume inspect "$1" >/dev/null 2>&1; then
        docker volume create "$1" >/dev/null
        docker run --rm -v "$1":/v "$IMAGE" chown "$(id -u):$(id -g)" /v
        echo "dev.sh: created volume $1" >&2
    fi
}

EXTRA_MOUNTS=()
if [ "$(uname -s)" = "Darwin" ]; then
    # One volume per workspace, named after a hash of its path.
    ensure_volume "edge-zephyr-$WS_HASH"
    EXTRA_MOUNTS+=(-v "edge-zephyr-$WS_HASH":/work/zephyr)
fi

# Optional: a Buildroot volume at /br (source, downloads, output). Buildroot
# needs a case-sensitive Linux filesystem, so it never lives in the macOS
# folder. Enabled by scripts/linux-dev.sh.
# In CI, set EDGE_BR_DIR to a host directory instead, so the CI cache can
# save the download cache (/br/dl) between runs.
if [ "${EDGE_DEV_BR_VOLUME:-0}" = "1" ]; then
    if [ -n "${EDGE_BR_DIR:-}" ]; then
        mkdir -p "$EDGE_BR_DIR"
        EXTRA_MOUNTS+=(-v "$(cd "$EDGE_BR_DIR" && pwd)":/br)
    else
        ensure_volume "edge-br-$WS_HASH"
        EXTRA_MOUNTS+=(-v "edge-br-$WS_HASH":/br)
    fi
    # Keep cargo's crate download cache across container runs (--rm would
    # otherwise discard it). The Rust toolchain itself stays in the image.
    EXTRA_MOUNTS+=(-e CARGO_HOME=/br/cargo-home)
fi

exec docker run --rm $TTY_FLAGS \
    -v "$TOPDIR":/work \
    ${EXTRA_MOUNTS[@]+"${EXTRA_MOUNTS[@]}"} \
    -w /work/edge-sensor-node \
    --user "$(id -u):$(id -g)" \
    "$IMAGE" "$@"
