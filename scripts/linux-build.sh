#!/usr/bin/env bash
# Build the Buildroot image into /br/output/edge.
#   scripts/linux-dev.sh scripts/linux-build.sh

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
