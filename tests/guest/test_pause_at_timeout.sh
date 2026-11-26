#!/bin/sh
# A healthy job that pauses briefly right at its timeout finishes; the device is not reset.
. /tests/lib.sh
/tests/mxgemm_test pause_at_timeout || exit 1
