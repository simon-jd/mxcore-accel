#!/bin/sh
# Close every handle of a queued job, let it finish, then make sure nothing of ours leaked (kmemleak).
. /tests/lib.sh
/tests/mxgemm_test close_queued || exit 1
check_kmemleak close_queued
