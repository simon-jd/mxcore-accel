#!/bin/sh
# Sourced by the guest tests: make sure the driver is loaded.
grep -q '^mxcore_accel ' /proc/modules || insmod /lib/modules/mxcore_accel.ko || { echo "insmod failed"; exit 1; }
[ -c /dev/accel/accel0 ] || { echo "/dev/accel/accel0 missing"; exit 1; }

# check_kmemleak NAME: fail if kmemleak reports an unreferenced object allocated by the driver.
check_kmemleak() {
    [ -w /sys/kernel/debug/kmemleak ] || { echo "$1: FAIL: /sys/kernel/debug/kmemleak not writable, leak check not run"; exit 1; }
    sleep 6     # kmemleak ignores objects younger than 5 s
    echo scan > /sys/kernel/debug/kmemleak
    echo scan > /sys/kernel/debug/kmemleak
    if grep -q -E 'mxcore|drm_gem_dma|drm_sched' /sys/kernel/debug/kmemleak; then
        grep -B3 -A14 -E 'mxcore|drm_gem_dma|drm_sched' /sys/kernel/debug/kmemleak | head -60
        echo "$1: FAIL: kmemleak reports a leak in the driver"
        exit 1
    fi
    echo "$1: kmemleak clean"
}
