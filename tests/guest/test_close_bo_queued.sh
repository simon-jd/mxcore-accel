#!/bin/sh
# Close every handle of a queued job, let it finish, then make sure nothing of ours leaked (kmemleak).
. /tests/lib.sh
/tests/mxgemm_test close_queued || exit 1
if [ -w /sys/kernel/debug/kmemleak ]; then
    sleep 6     # kmemleak ignores objects younger than 5 s
    echo scan > /sys/kernel/debug/kmemleak
    echo scan > /sys/kernel/debug/kmemleak
    if grep -q -E 'mxcore|drm_gem_dma' /sys/kernel/debug/kmemleak; then
        grep -B3 -A14 -E 'mxcore|drm_gem_dma' /sys/kernel/debug/kmemleak | head -60
        echo "close_queued: FAIL: kmemleak reports a leak in the driver"
        exit 1
    fi
    echo "close_queued: kmemleak clean"
fi
