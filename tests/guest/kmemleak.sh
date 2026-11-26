#!/bin/sh
# Sourced by the guest tests (not run by itself; not in /tests/list).
# check_kmemleak NAME: fail if kmemleak reports an unreferenced object allocated by the driver, and fail
# (not skip) if kmemleak is not available. MXCORE_KMEMLEAK / MXCORE_KMEMLEAK_WAIT exist only for the host
# test scripts/test-guest-kmemleak.sh.
check_kmemleak() {
    kml="${MXCORE_KMEMLEAK:-/sys/kernel/debug/kmemleak}"
    [ -w "$kml" ] || { echo "$1: FAIL: $kml not writable, leak check not run"; exit 1; }
    sleep "${MXCORE_KMEMLEAK_WAIT:-6}"     # kmemleak ignores objects younger than 5 s
    # A regular file (the host test's snapshot) already holds the report. "echo scan >"
    # would truncate it, so a leak that is present would vanish before the grep.
    # The guest debugfs file is that exact path: writing "scan" there starts a scan.
    if [ ! -f "$kml" ] || [ "$kml" = /sys/kernel/debug/kmemleak ]; then
        echo scan > "$kml"
        echo scan > "$kml"
    fi
    if grep -q -E 'mxcore|drm_gem_dma|drm_sched' "$kml"; then
        grep -B3 -A14 -E 'mxcore|drm_gem_dma|drm_sched' "$kml" | head -60
        echo "$1: FAIL: kmemleak reports a leak in the driver"
        exit 1
    fi
    echo "$1: kmemleak clean"
}
