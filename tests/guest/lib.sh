#!/bin/sh
# Sourced by the guest tests: make sure the driver is loaded.
grep -q '^mxcore_accel ' /proc/modules || insmod /lib/modules/mxcore_accel.ko || { echo "insmod failed"; exit 1; }
[ -c /dev/accel/accel0 ] || { echo "/dev/accel/accel0 missing"; exit 1; }

. /tests/kmemleak.sh   # check_kmemleak
