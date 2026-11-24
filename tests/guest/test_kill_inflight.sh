#!/bin/sh
# kill -9 a process with 8 jobs on the ring; another process carries on; nothing leaks.
. /tests/lib.sh
/tests/mxgemm_test kill_inflight || exit 1
check_kmemleak kill_inflight
