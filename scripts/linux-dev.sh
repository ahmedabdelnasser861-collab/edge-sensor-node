#!/usr/bin/env bash
# Like dev.sh, but with the edge-linux image and the Buildroot volume (/br).
set -euo pipefail
export EDGE_DEV_IMAGE="${EDGE_DEV_IMAGE:-edge-linux}"
export EDGE_DEV_BR_VOLUME=1
exec "$(dirname "${BASH_SOURCE[0]}")/dev.sh" "$@"
