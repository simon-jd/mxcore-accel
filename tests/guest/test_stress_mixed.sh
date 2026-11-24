#!/bin/sh
# 60 s of random submits, kills and fault toggles; then quiescent, idle, correct and leak-free.
. /tests/lib.sh
/tests/mxgemm_test stress "${MXCORE_STRESS_SECONDS:-60}" || exit 1
check_kmemleak stress
