#!/usr/bin/env bash
# Every guest test that checks kmemleak must use check_kmemleak (tests/guest/kmemleak.sh), which fails
# loudly when kmemleak is missing instead of skipping the check. Usage: scripts/test-guest-kmemleak.sh
# (part of make host-test)
set -euo pipefail
cd "$(dirname "$0")/.."
T="$(mktemp -d)"
trap 'rm -rf "$T"' EXIT
fail=0
lib=tests/guest/kmemleak.sh
run() {   # run <want pass|fail> <name> <kmemleak path>
    if [ -f "$lib" ] && MXCORE_KMEMLEAK="$3" MXCORE_KMEMLEAK_WAIT=0 \
        sh -c ". ./$lib; check_kmemleak $2" > "$T/$2.out" 2>&1; then got=pass; else got=fail; fi
    if [ "$got" = "$1" ]; then echo "ok   $2"; else echo "FAIL $2: want $1, got $got"; fail=1; fi
}
: > "$T/kmemleak"
printf 'unreferenced object 0xffff888001234000 (size 64):\n  comm "mxgemm_test", pid 77, jiffies 4294937296\n  backtrace:\n    kmalloc_trace+0x1/0x2\n    mxcore_gem_create+0x10/0x20 [mxcore]\n' > "$T/leak"
run fail missing "$T/no-such-file"
run pass clean   "$T/kmemleak"
run fail leak    "$T/leak"
# No guest test may test for kmemleak itself and skip the check when it is absent.
for f in tests/guest/*.sh; do
    [ "$f" = "$lib" ] && continue
    if grep -q kmemleak "$f" && grep -Eq '\[ -[wre] [^]]*kmemleak' "$f"; then
        echo "FAIL $f: checks kmemleak itself instead of calling check_kmemleak"; fail=1
    fi
done
grep -q 'check_kmemleak probe' tests/guest/test_probe.sh || { echo "FAIL test_probe.sh: no check_kmemleak"; fail=1; }
if [ $fail = 0 ]; then echo "test-guest-kmemleak: PASS"; else echo "test-guest-kmemleak: FAIL"; exit 1; fi
