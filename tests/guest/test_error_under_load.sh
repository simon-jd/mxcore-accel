#!/bin/sh
# A device error is reset through the error path while another process submits.
. /tests/lib.sh
/tests/mxgemm_test error_under_load || exit 1
