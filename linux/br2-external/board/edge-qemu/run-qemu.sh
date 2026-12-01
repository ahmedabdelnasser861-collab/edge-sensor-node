#!/bin/sh
# Boot the edge gateway image in QEMU (64-bit ARM "virt" machine).
#
#   run-qemu.sh [IMAGES_DIR] [extra qemu args...]
#
# The console (ttyAMA0) is on stdin/stdout; press Ctrl-A X to quit QEMU.
# The root filesystem is opened with snapshot=on, so changes made while
# running are discarded and the built image stays pristine.
# No KVM here (Docker Desktop on an Intel Mac), so QEMU emulates the CPU
# in software (TCG): correct, but slower than real hardware.
set -eu

IMAGES="${1:-/br/output/edge/images}"
[ $# -gt 0 ] && shift

exec qemu-system-aarch64 \
    -M virt -cpu cortex-a53 -smp 1 -m 256 \
    -nographic \
    -kernel "$IMAGES/Image" \
    -append "rootwait root=/dev/vda console=ttyAMA0" \
    -drive file="$IMAGES/rootfs.ext4",if=none,format=raw,id=hd0,snapshot=on \
    -device virtio-blk-device,drive=hd0 \
    -netdev user,id=eth0 \
    -device virtio-net-device,netdev=eth0 \
    "$@"
