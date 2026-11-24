#!/bin/sh
# Completion interrupt dropped by the device: the job timeout recovers it without a reset.
. /tests/lib.sh
exec /tests/mxgemm_test lost_irq
