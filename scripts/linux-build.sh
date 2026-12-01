#!/usr/bin/env bash
# Build the Buildroot image for QEMU aarch64 (edge-linux image, /br mounted):
#
#   scripts/linux-dev.sh scripts/linux-build.sh
#
# Fetches the pinned Buildroot release into /br/buildroot if missing, applies
# our defconfig from the external tree and builds into /br/output/edge.
# Downloads are cached in /br/dl. Incremental: only changed packages rebuild.
set -euo pipefail
REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BR_VERSION="2026.02.3"
export BR2_DL_DIR=/br/dl
OUT=/br/output/edge

if [ ! -d /br/buildroot ]; then
    git clone -q --depth 1 --branch "$BR_VERSION" \
        https://gitlab.com/buildroot.org/buildroot.git /br/buildroot
fi
echo "Buildroot: $(git -C /br/buildroot describe --tags)"

make -C /br/buildroot BR2_EXTERNAL="$REPO/linux/br2-external" O="$OUT" \
    edge_qemu_aarch64_defconfig
time make -C "$OUT"
ls -l "$OUT/images"
