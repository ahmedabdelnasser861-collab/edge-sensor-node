#!/bin/sh
# Boot the gateway image in QEMU (aarch64). Ctrl-A X quits.
#   run-qemu.sh [IMAGES_DIR] [extra qemu args...]

set -eu

IMAGES="${1:-/br/output/edge/images}"
[ $# -gt 0 ] && shift

# Host port forwarded to the gateway's JSON port (5000) in the guest
GATEWAY_HOST_PORT="${GATEWAY_HOST_PORT:-5000}"

# If NODE_PTY is set, connect the node's pty as virtio port /dev/vport0p1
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
