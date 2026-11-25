#!/usr/bin/env bash
# scripts/check-serial.sh must flag every kind of kernel splat in a serial log and pass a clean one.
# Usage: scripts/test-check-serial.sh (part of make host-test)
set -euo pipefail
cd "$(dirname "$0")/.."
T="$(mktemp -d)"
trap 'rm -rf "$T"' EXIT
fail=0
expect() {   # expect <pass|splat> <name> <log line>
    printf '%s\nMXCORE-RUN: test_probe.sh ok\nMXCORE-TEST: PASS\n' "$3" > "$T/$2.log"
    if scripts/check-serial.sh "$T/$2.log" > "$T/$2.out" 2>&1; then got=pass; else got=splat; fi
    if [ "$got" = "$1" ]; then echo "ok   $2"; else echo "FAIL $2: want $1, got $got"; fail=1; fi
}
expect pass  clean       'random: crng init done'
expect splat bug         'BUG: kernel NULL pointer dereference, address: 0000000000000008'
expect splat kasan       'BUG: KASAN: slab-use-after-free in mxcore_free_job+0x1c/0x80'
expect splat warning     'WARNING: CPU: 1 PID: 77 at drivers/gpu/drm/scheduler/sched_main.c:1100'
expect splat lockdep     'WARNING: possible recursive locking detected'
expect splat panic       'Kernel panic - not syncing: Fatal exception'
expect splat kmemleak    'kmemleak: 2 new suspected memory leaks (see /sys/kernel/debug/kmemleak)'
expect splat hung_task   'INFO: task mxgemm_test:93 blocked for more than 30 seconds.'
expect splat gpf         'general protection fault, probably for non-canonical address 0xdead000000000100: 0000 [#1] SMP'
expect splat oops        'Oops: 0002 [#1] PREEMPT SMP NOPTI'
expect splat ubsan       'UBSAN: shift-out-of-bounds in drivers/accel/mxcore/mxcore_job.c:12:3'
expect splat rcu_stall   'rcu: INFO: rcu_preempt detected stalls on CPUs/tasks:'
expect splat soft_lockup 'watchdog: BUG: soft lockup - CPU#1 stuck for 26s! [mxgemm_test:90]'
expect pass  kcsan_other 'BUG: KCSAN: data-race in n_tty_receive_buf_common / n_tty_write'
if [ $fail = 0 ]; then echo "test-check-serial: PASS"; else echo "test-check-serial: FAIL"; exit 1; fi
