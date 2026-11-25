#!/bin/sh
# A job the device already started stalls: reset about one timeout period after PROGRESS stops, not two.
. /tests/lib.sh
/tests/mxgemm_test stall_inflight || exit 1
