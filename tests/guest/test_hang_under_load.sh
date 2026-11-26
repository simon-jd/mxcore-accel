#!/bin/sh
# A stalled head job is reset while another process keeps submitting.
. /tests/lib.sh
/tests/mxgemm_test hang_under_load || exit 1
