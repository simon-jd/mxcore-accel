#!/bin/sh
# Four threads submit and wait on one fd for ~10 s with jobs queued up: all correct, quiescent, nothing leaked.
# A regression net for the concurrent fence-table prune of RR-C3 (KASAN in the serial log catches a hit).
. /tests/lib.sh
/tests/mxgemm_test threads || exit 1
check_kmemleak threads
