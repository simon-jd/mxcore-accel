#!/usr/bin/env bash
# scripts/check-all.sh must print "check-all: PASS" last, and only once its final check (the bit-exact lines of the C
# and the RTL guest suite, each from its own backend, and the RTL qtests on backend=rtl) has passed. Runs a copy of it in a stub tree under build/ in which every script it calls
# succeeds at once and the stub run-vm.sh writes the serial log. Usage: scripts/test-check-all.sh (part of make host-test)
set -euo pipefail
cd "$(dirname "$0")/.."
unset MXCORE_QTEST_BACKEND MXCORE_DEVICE NO_BITEXACT   # devbox/run.sh forwards the caller's MXCORE_* variables
mkdir -p build
T="$(mktemp -d "$PWD/build/test-check-all.XXXXXX")"
trap 'rm -rf "$T"' EXIT
fail=0

stub_tree() {   # stub_tree <dir>: check-all.sh, and a stub that exits 0 for every other script it may call
    mkdir -p "$1/scripts" "$1/devbox" "$1/rtl-backend"
    cp scripts/check-all.sh "$1/scripts/"
    for f in scripts/*.sh devbox/run.sh rtl-backend/build.sh; do
        case "$f" in scripts/check-all.sh|scripts/run-vm.sh|scripts/run-qtests.sh) continue ;; esac
        printf '#!/bin/sh\nexit 0\n' > "$1/$f"
    done
    # The qtests: the QEMU command line the real qtest prints, with backend=rtl when MXCORE_QTEST_BACKEND=rtl.
    cat > "$1/scripts/run-qtests.sh" <<'EOF'
#!/bin/sh
echo "# starting QEMU: exec qemu-system-x86_64 -device mxcore-accel,id=mx,addr=04.0${MXCORE_QTEST_BACKEND:+,backend=$MXCORE_QTEST_BACKEND} -accel qtest"
echo "ok 1 /x86_64/mxcore-accel/single_gemm"
EOF
    # The guest suite: a PASS log, with a bit-exact line unless the backend (c or rtl) is listed in $NO_BITEXACT.
    cat > "$1/scripts/run-vm.sh" <<'EOF'
#!/bin/sh
mkdir -p out
case "$MXCORE_DEVICE" in *backend=rtl*) b=rtl ;; *) b=c ;; esac
case " $NO_BITEXACT " in
    *" $b "*) echo "MXCORE-TEST: PASS" > out/serial.log ;;
    *) printf 'small: 4x4x64 seq 1 bit-exact, backend %s\nMXCORE-TEST: PASS\n' "$b" > out/serial.log ;;
esac
EOF
    chmod +x "$1"/scripts/*.sh "$1/devbox/run.sh" "$1/rtl-backend/build.sh"
}

expect() {   # expect <pass|fail> <name> <backends without a bit-exact line> [sed script for the check-all.sh copy]
    local want="$1" name="$2" rc=0
    stub_tree "$T/$name"
    [ -z "${4:-}" ] || sed -i "$4" "$T/$name/scripts/check-all.sh"
    NO_BITEXACT="$3" "$T/$name/scripts/check-all.sh" > "$T/$name.out" 2>&1 || rc=$?
    if [ "$want" = pass ] && { [ $rc -ne 0 ] || [ "$(tail -n1 "$T/$name.out")" != "check-all: PASS" ]; }; then
        echo "FAIL $name: want exit 0 with 'check-all: PASS' last, got exit $rc:"; tail -n 4 "$T/$name.out" | sed 's/^/    /'
        fail=1
    elif [ "$want" = fail ] && { [ $rc -eq 0 ] || grep -q '^check-all: PASS' "$T/$name.out"; }; then
        echo "FAIL $name: want a failure without 'check-all: PASS', got exit $rc:"; tail -n 4 "$T/$name.out" | sed 's/^/    /'
        fail=1
    else
        echo "ok   $name"
    fi
}

expect pass all-bit-exact ''
expect fail no-rtl-bit-exact 'rtl'
expect fail no-bit-exact 'c rtl'
# The RTL suite's device string lost backend=rtl: the suite runs on C and must not count as the RTL run.
expect fail rtl-suite-on-c '' 's/^RTL_DEV=.*/RTL_DEV=mxcore-accel,id=mx/'
# The RTL qtest step lost MXCORE_QTEST_BACKEND=rtl: it runs the C backend and must not count as the RTL qtests.
expect fail rtl-qtests-on-c '' 's/env MXCORE_QTEST_BACKEND=rtl //'
if [ $fail = 0 ]; then echo "test-check-all: PASS"; else echo "test-check-all: FAIL"; exit 1; fi
