#!/bin/sh
# A lost-interrupt no-hang must not disarm recovery of a later stalled head.
. /tests/lib.sh
/tests/mxgemm_test hang_after_nohang || exit 1
