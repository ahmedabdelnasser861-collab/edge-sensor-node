#!/usr/bin/env bash
# Like scripts/dev.sh, but for the Embedded Linux gateway: uses the
# edge-linux image (docker/linux.Dockerfile) and mounts the Buildroot
# volume at /br:
#   /br/buildroot   Buildroot source (pinned release)
#   /br/dl          download cache (BR2_DL_DIR)
#   /br/output/*    build output directories (O=...)
#
#   scripts/linux-dev.sh                  # interactive shell
#   scripts/linux-dev.sh cargo test ...   # one-off command
set -euo pipefail
export EDGE_DEV_IMAGE="${EDGE_DEV_IMAGE:-edge-linux}"
export EDGE_DEV_BR_VOLUME=1
exec "$(dirname "${BASH_SOURCE[0]}")/dev.sh" "$@"
