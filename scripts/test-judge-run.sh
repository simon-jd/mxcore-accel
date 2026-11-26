#!/usr/bin/env bash
# scripts/judge-run.sh (the verdict of scripts/run-vm.sh) must pass a good run and fail every bad one.
# The fixtures are serial logs written like the guest's console (CRLF line ends) to a temp dir under build/.
# Usage: scripts/test-judge-run.sh (part of make host-test)
set -euo pipefail
cd "$(dirname "$0")/.."
mkdir -p build
T="$(mktemp -d "$PWD/build/test-judge-run.XXXXXX")"
trap 'rm -rf "$T"' EXIT
fail=0

serial() {   # serial <name> <tests that pass> <verdict line, or ''> [extra line before the verdict]
    {
        echo "MXCORE-INIT: running tests"
        for i in $(seq 1 "$2"); do
            echo "MXCORE-RUN: test_$i.sh"
            echo "test_$i: ok"
            echo "MXCORE-RUN: test_$i.sh ok"
        done
        if [ -n "${4:-}" ]; then echo "$4"; fi
        if [ -n "$3" ]; then echo "$3"; fi
    } | sed 's/$/\r/' > "$T/$1.log"
}

expect() {   # expect <pass|fail> <name> <pattern in output, or ''> <qemu rc> <expected test count>
    local want="$1" name="$2" pattern="$3" got
    if scripts/judge-run.sh "$T/$name.log" "$4" "$5" > "$T/$name.out" 2>&1; then got=pass; else got=fail; fi
    if [ "$got" != "$want" ]; then
        echo "FAIL $name: want $want, got $got:"; sed 's/^/    /' "$T/$name.out"; fail=1
    elif [ -n "$pattern" ] && ! grep -q "$pattern" "$T/$name.out"; then
        echo "FAIL $name: $got without saying '$pattern':"; sed 's/^/    /' "$T/$name.out"; fail=1
    else
        echo "ok   $name"
    fi
}

serial good 13 'MXCORE-TEST: PASS'
expect pass good 'run-vm: PASS' 0 13

serial splat 13 'MXCORE-TEST: PASS' 'BUG: KASAN: slab-use-after-free in mxcore_free_job+0x1c/0x80'
expect fail splat 'run-vm: kernel splat' 0 13

serial test-failed 3 'MXCORE-TEST: FAIL test_4.sh' 'MXCORE-RUN: test_4.sh FAILED'
expect fail test-failed 'MXCORE-TEST: FAIL test_4.sh' 0 13

serial timeout-no-verdict 3 ''
expect fail timeout-no-verdict 'run-vm: timeout' 124 13

# A PASS line is not enough: every test asked for must have run, at least one, and QEMU must have exited 0.
serial missing-test 12 'MXCORE-TEST: PASS'
expect fail missing-test '12 of 13 tests ok' 0 13

serial zero-tests 0 'MXCORE-TEST: PASS'
expect fail zero-tests '0 of 13 tests ok' 0 13

serial zero-expected 0 'MXCORE-TEST: PASS'
expect fail zero-expected 'no test ran' 0 0

serial qemu-crash 13 'MXCORE-TEST: PASS'
expect fail qemu-crash 'qemu rc=134' 134 13

serial timeout-after-pass 13 'MXCORE-TEST: PASS'
expect fail timeout-after-pass 'run-vm: timeout' 124 13

if [ $fail = 0 ]; then echo "test-judge-run: PASS"; else echo "test-judge-run: FAIL"; exit 1; fi
