#!/usr/bin/env bash
# Judge one guest test run from its serial log and QEMU's exit status, and print the verdict.
# Usage: scripts/judge-run.sh <serial log> <qemu rc> <expected test count>
#   <expected test count>: how many tests the guest was asked to run (run-vm.sh counts --tests or tests/guest/list).
# run-vm.sh calls it; scripts/test-judge-run.sh tests it.
# Exit 0 only if the log has "MXCORE-TEST: PASS" and no kernel splat (scripts/check-serial.sh).
set -euo pipefail
usage() { echo "usage: scripts/judge-run.sh <serial log> <qemu rc> <expected test count>" >&2; exit 2; }
[ $# -eq 3 ] || usage
SERIAL="$1" QRC="$2" WANT="$3"
for n in "$QRC" "$WANT"; do case "$n" in ''|*[!0-9]*) usage ;; esac; done

splat=0
"$(dirname "$0")/check-serial.sh" "$SERIAL" || splat=1
if [ "$QRC" -eq 124 ]; then echo "run-vm: timeout"; fi
[ $splat = 0 ] || exit 1
if grep -q '^MXCORE-TEST: PASS' "$SERIAL"; then
    echo "run-vm: PASS"; exit 0
fi
echo "run-vm: $(grep -a '^MXCORE-TEST' "$SERIAL" || echo 'no verdict') (qemu rc=$QRC)"
exit 1
