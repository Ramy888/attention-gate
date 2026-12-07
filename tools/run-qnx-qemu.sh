#!/bin/bash
# Boots QNX's SDP 8.0 QEMU quick-start image (x86_64) on this Mac.
# QNX's own runimage needs Linux network bridges, so this uses QEMU user networking instead.
# The image is x86_64, so on Apple silicon the CPU is emulated (TCG): expect a slow boot.
#   tools/run-qnx-qemu.sh            serial console in this terminal (quit: Ctrl-A then X)
#   tools/run-qnx-qemu.sh --headless runs in the background, console log in output/qemu.out
# Then: ssh -p 2222 qnxuser@localhost   (QNX's VNC server, once Screen runs: open vnc://localhost:5900)
set -euo pipefail
IMG="$HOME/qnx800/images/qemu/qemu/output"
DISK="$IMG/disk-qemu.qcow2"
[ -f "$DISK" ] || DISK="$IMG/disk-qemu.vmdk"

# 2G RAM, not QNX's 4G default: this 16 GB Mac also runs other projects.
args=(-accel tcg,thread=multi -smp 4 -cpu max -m 2G
  -drive "file=$DISK,if=ide,id=drv0"
  -kernel "$IMG/ifs.bin"
  -netdev user,id=net0,hostfwd=tcp:127.0.0.1:2222-:22,hostfwd=tcp:127.0.0.1:5900-:5900
  -device virtio-net-pci,netdev=net0,mac=52:54:00:cf:bf:ed
  -object rng-random,filename=/dev/urandom,id=rng0 -device virtio-rng-pci,rng=rng0
  -pidfile "$IMG/qemu.pid")

if [ "${1:-}" = --headless ]; then
  rm -f "$IMG/qemu.out"
  qemu-system-x86_64 "${args[@]}" -display none -serial "file:$IMG/qemu.out" -daemonize
  echo "QNX booting in the background (pid $(cat "$IMG/qemu.pid")). Log: $IMG/qemu.out"
else
  qemu-system-x86_64 "${args[@]}" -nographic -serial mon:stdio
fi
