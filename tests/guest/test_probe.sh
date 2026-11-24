#!/bin/sh
# Task 5: the driver binds to the mxcore-accel device, exposes /dev/accel/accel0 and debugfs mxcore/regs,
# and unloads cleanly. Kernel splats are caught by scripts/run-vm.sh from the serial log.
set -e
fail() { echo "test_probe: FAIL: $*"; exit 1; }

lspci_ok=0
for d in /sys/bus/pci/devices/*; do
    if [ "$(cat "$d/vendor")" = 0x1234 ] && [ "$(cat "$d/device")" = 0x11f7 ]; then lspci_ok=1; dev=$d; fi
done
[ "$lspci_ok" = 1 ] || fail "no 1234:11f7 PCI device"

insmod /lib/modules/mxcore_accel.ko || fail "insmod"
[ -e "$dev/driver" ] || fail "driver not bound to $dev"
[ -c /dev/accel/accel0 ] || fail "/dev/accel/accel0 missing"
regs=/sys/kernel/debug/mxcore/regs
[ -r "$regs" ] || fail "$regs missing"
cat "$regs"
grep -q '^ID *0x4d584331$' "$regs" || fail "ID not 0x4d584331"
grep -Eq '^BACKEND *0x0000000[01]$' "$regs" || fail "BACKEND not 0 (C reference) or 1 (RTL)"
grep -q '^PROGRESS ' "$regs" || fail "no PROGRESS in debugfs regs"
grep -q '^CTRL *0x00000001$' "$regs" || fail "device not enabled"
grep -q '^IRQ_MASK *0x00000003$' "$regs" || fail "IRQ_MASK not DONE|ERROR"
grep -q '^RING_SIZE *0x00000100$' "$regs" || fail "ring not configured"
grep -q 'mxcore_accel' /proc/interrupts || fail "no mxcore_accel MSI-X interrupt"

# Open/close the node a few times, then unload, reload and unload again.
for i in 1 2 3; do exec 3<>/dev/accel/accel0; exec 3>&-; done
rmmod mxcore_accel || fail "rmmod"
[ ! -e /dev/accel/accel0 ] || fail "/dev/accel/accel0 still present after rmmod"
[ ! -e /sys/kernel/debug/mxcore ] || fail "debugfs dir still present after rmmod"
insmod /lib/modules/mxcore_accel.ko || fail "re-insmod"
[ -c /dev/accel/accel0 ] || fail "/dev/accel/accel0 missing after reload"
rmmod mxcore_accel || fail "second rmmod"

if [ -w /sys/kernel/debug/kmemleak ]; then
    echo scan > /sys/kernel/debug/kmemleak
    if grep -q mxcore /sys/kernel/debug/kmemleak; then
        grep -B2 -A12 mxcore /sys/kernel/debug/kmemleak | head -40
        fail "kmemleak reports an mxcore leak"
    fi
fi
echo "test_probe: ok"
