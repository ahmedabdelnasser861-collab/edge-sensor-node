#!/usr/bin/env bash
# Run a command inside the edge-dev container with the west workspace mounted.
#
#   scripts/dev.sh                      # interactive shell
#   scripts/dev.sh west build ...       # one-off command
#
# The workspace top directory (parent of this repo) is mounted at /work,
# and we run as the host user so files created in the container are yours.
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

exec docker run --rm $TTY_FLAGS \
    -v "$TOPDIR":/work \
    -w /work/edge-sensor-node \
    --user "$(id -u):$(id -g)" \
    "$IMAGE" "$@"
