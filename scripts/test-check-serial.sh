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
expect splat rcu_self    'rcu: INFO: rcu_preempt self-detected stall on CPU'
expect splat rcu_expedited 'rcu: INFO: rcu_preempt detected expedited stalls on CPUs/tasks: { 1-... } 21002 jiffies s: 157 root: 0x2/.'
expect splat soft_lockup 'watchdog: BUG: soft lockup - CPU#1 stuck for 26s! [mxgemm_test:90]'
expect pass  kcsan_other 'BUG: KCSAN: data-race in n_tty_receive_buf_common / n_tty_write'
# A KCSAN report is only ours if a driver/DRM frame is in an access's own stack, not in the context an interrupt
# landed on (below asm_common_interrupt / asm_sysvec_*). The first case is the real report from round-2 recheck I-1.
kcsan_report() {   # kcsan_report <frames of the write access, '|'-separated> <frames of the read access>
    local t='[   73.658892] '
    printf '%s==================================================================\n' "$t"
    printf '%sBUG: KCSAN: data-race in __synchronize_hardirq / handle_irq_event\n%s\n' "$t" "$t"
    printf '%swrite to 0xffff91ab81084400 of 4 bytes by interrupt on cpu 1:\n' "$t"
    echo "$1" | tr '|' '\n' | sed "s/^/$t /"
    printf '%s\n%sread to 0xffff91ab81084400 of 4 bytes by task 837 on cpu 0:\n' "$t" "$t"
    echo "$2" | tr '|' '\n' | sed "s/^/$t /"
    printf '%s\n%svalue changed: 0x1d440200 -> 0x1d400200\n%s\n' "$t" "$t" "$t"
    printf '%sReported by Kernel Concurrency Sanitizer on:\n' "$t"
    printf '%sCPU: 0 UID: 0 PID: 837 Comm: stty Tainted: G           O        7.3.6 #1\n' "$t"
}
IRQ_TOP='handle_irq_event+0xbc/0xe0|handle_edge_irq+0x1dd/0x3c0|__common_interrupt+0x48/0x130|common_interrupt+0x7a/0x90'
INTERRUPTED='_raw_spin_unlock_irqrestore+0x2a/0x50|dma_fence_default_wait+0x3ac/0x500|dma_fence_wait_timeout+0x1c2/0x6b0'
INTERRUPTED="$INTERRUPTED"'|mxcore_wait_ioctl+0xde/0x260 [mxcore_accel]|drm_ioctl_kernel+0xea/0x180|drm_ioctl+0x30f/0x640'
INTERRUPTED="$INTERRUPTED"'|__x64_sys_ioctl+0xc2/0x110|do_syscall_64+0x116/0x530|entry_SYSCALL_64_after_hwframe+0x77/0x7f'
SERIAL_CLOSE='__synchronize_hardirq+0x5c/0x110|__synchronize_irq+0x3a/0x150|synchronize_irq+0x16/0x20'
SERIAL_CLOSE="$SERIAL_CLOSE"'|serial8250_do_shutdown+0x2df/0x650|uart_close+0x40/0x110|tty_release+0x1d4/0x9e0'
expect pass  kcsan_irq_interrupted \
    "$(kcsan_report "$IRQ_TOP|asm_common_interrupt+0x26/0x40|$INTERRUPTED" "$SERIAL_CLOSE")"
expect pass  kcsan_sysvec_interrupted \
    "$(kcsan_report "$IRQ_TOP|asm_sysvec_apic_timer_interrupt+0x1a/0x20|$INTERRUPTED" "$SERIAL_CLOSE")"
expect splat kcsan_driver_irq \
    "$(kcsan_report "mxcore_irq+0x30/0x90 [mxcore_accel]|$IRQ_TOP|asm_common_interrupt+0x26/0x40|$INTERRUPTED" "$SERIAL_CLOSE")"
expect splat kcsan_driver_task \
    "$(kcsan_report "$IRQ_TOP|asm_common_interrupt+0x26/0x40|_raw_spin_unlock_irqrestore+0x2a/0x50" "$INTERRUPTED")"
expect splat kcsan_driver_header 'BUG: KCSAN: data-race in mxcore_job_run / mxcore_irq'
# A new BUG: KCSAN header must classify the report that is still open. The first case is a truncated
# driver report followed by a complete unrelated one (fail). The second is truncated unrelated, then
# a complete unrelated one (pass).
trunc_ours='BUG: KCSAN: data-race in mxcore_irq_thread / mxcore_job_run

write to 0xffff888000000000 of 8 bytes by task 1 on cpu 0:
 mxcore_irq_thread+0x10/0x20 [mxcore]
BUG: KCSAN: data-race in n_tty_read / n_tty_write

read to 0xffff888000000100 of 8 bytes by task 2 on cpu 1:
 n_tty_read+0x1/0x2

Reported by Kernel Concurrency Sanitizer on:'
trunc_other='BUG: KCSAN: data-race in n_tty_read / n_tty_write

read to 0xffff888000000100 of 8 bytes by task 2 on cpu 1:
 n_tty_read+0x1/0x2
BUG: KCSAN: data-race in n_tty_read / n_tty_write

read to 0xffff888000000100 of 8 bytes by task 2 on cpu 1:
 n_tty_read+0x1/0x2

Reported by Kernel Concurrency Sanitizer on:'
expect splat kcsan_trunc_ours "$trunc_ours"
expect pass  kcsan_trunc_other "$trunc_other"
if [ $fail = 0 ]; then echo "test-check-serial: PASS"; else echo "test-check-serial: FAIL"; exit 1; fi
