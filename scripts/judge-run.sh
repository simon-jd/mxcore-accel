#!/usr/bin/env bash
# Judge one guest test run from its serial log and QEMU's exit status, and print the verdict.
# Usage: scripts/judge-run.sh <serial log> <qemu rc> <expected test count>
#   <expected test count>: how many tests the guest was asked to run (run-vm.sh counts --tests or tests/guest/list).
# run-vm.sh calls it; scripts/test-judge-run.sh tests it.
# Exit 0 only if the log has no kernel splat (scripts/check-serial.sh), has "MXCORE-TEST: PASS" and exactly
# <expected test count> (at least one) "MXCORE-RUN: <test> ok" lines, and QEMU exited 0.
set -euo pipefail
usage() { echo "usage: scripts/judge-run.sh <serial log> <qemu rc> <expected test count>" >&2; exit 2; }
[ $# -eq 3 ] || usage
SERIAL="$1" QRC="$2" WANT="$3"
for n in "$QRC" "$WANT"; do case "$n" in ''|*[!0-9]*) usage ;; esac; done

splat=0
"$(dirname "$0")/check-serial.sh" "$SERIAL" || splat=1
if [ "$QRC" -eq 124 ]; then echo "run-vm: timeout"; fi
[ $splat = 0 ] || exit 1
if ! grep -q '^MXCORE-TEST: PASS' "$SERIAL"; then
    echo "run-vm: $(grep -a '^MXCORE-TEST' "$SERIAL" || echo 'no verdict') (qemu rc=$QRC)"
    exit 1
fi
# The guest console ends its lines with CRLF.
ok="$(tr -d '\r' < "$SERIAL" | grep -ac '^MXCORE-RUN: .* ok$' || true)"
if [ "$ok" -ne "$WANT" ]; then
    echo "run-vm: MXCORE-TEST: PASS but $ok of $WANT tests ok (qemu rc=$QRC)"; exit 1
fi
if [ "$ok" -eq 0 ]; then
    echo "run-vm: MXCORE-TEST: PASS but no test ran (qemu rc=$QRC)"; exit 1
fi
if [ "$QRC" -ne 0 ]; then
    echo "run-vm: MXCORE-TEST: PASS but QEMU failed (qemu rc=$QRC)"; exit 1
fi
echo "run-vm: PASS"
