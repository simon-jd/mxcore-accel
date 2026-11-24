#!/bin/sh
# Stalled device with two processes waiting: timeout, reset, replay; nobody hangs.
. /tests/lib.sh
/tests/mxgemm_test reset_waiting || exit 1
dmesg | grep -q 'timed out: reset' || { echo "reset_waiting: FAIL: no reset message in dmesg"; exit 1; }
