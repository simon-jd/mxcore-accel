#!/bin/sh
# Reload the driver after jobs ran, then run a job that outlasts job_timeout_ms on the new instance: it must still
# finish normally with a correct C. The device keeps COMPLETED_SEQ across the reload while the new driver instance
# numbers its jobs from 1 again (RR-C2), so a stale COMPLETED_SEQ must not make the new job look finished.
. /tests/lib.sh
fail() { echo "reload_after_jobs: FAIL: $*"; exit 1; }

/tests/mxgemm_test small || exit 1      # at least one job completed on this instance
done_seq="$(sed -n 's/^DONE_SEQ_LO *//p' /sys/kernel/debug/mxcore/regs)"
rmmod mxcore_accel || fail "rmmod"
insmod /lib/modules/mxcore_accel.ko || fail "insmod"
[ -c /dev/accel/accel0 ] || fail "/dev/accel/accel0 missing after the reload"
echo "reload_after_jobs: driver reloaded, device DONE_SEQ_LO $done_seq"
# A 600 ms job (job_timeout_ms 500): it must finish after ~600 ms through the progress probe, not at ~500 ms.
/tests/mxgemm_test pause_at_timeout || exit 1
check_kmemleak reload_after_jobs
