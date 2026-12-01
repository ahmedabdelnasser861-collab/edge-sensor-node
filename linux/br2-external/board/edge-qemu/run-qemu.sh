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

# Forward a host TCP port to the gateway's JSON port in the guest
# (QEMU user-mode networking). Override with GATEWAY_HOST_PORT=...
GATEWAY_HOST_PORT="${GATEWAY_HOST_PORT:-5000}"

# Link to the Zephyr node: if NODE_PTY is set (the node's uplink pty,
# e.g. /dev/pts/0), QEMU opens it as a host serial device and passes it
# into the guest as virtio-serial port 1, named "edge.node0". The guest
# sees it as /dev/vport0p1, the gateway's default --device.
NODE_LINK=""
if [ -n "${NODE_PTY:-}" ]; then
    NODE_LINK="-device virtio-serial-device \
        -chardev serial,id=node0,path=$NODE_PTY \
        -device virtserialport,chardev=node0,nr=1,name=edge.node0"
fi

exec qemu-system-aarch64 \
    -M virt -cpu cortex-a53 -smp 1 -m 256 \
    -nographic \
    -kernel "$IMAGES/Image" \
    -append "rootwait root=/dev/vda console=ttyAMA0" \
    -drive file="$IMAGES/rootfs.ext4",if=none,format=raw,id=hd0,snapshot=on \
    -device virtio-blk-device,drive=hd0 \
    -netdev user,id=eth0,hostfwd=tcp::"$GATEWAY_HOST_PORT"-:5000 \
    -device virtio-net-device,netdev=eth0 \
    $NODE_LINK \
    "$@"
