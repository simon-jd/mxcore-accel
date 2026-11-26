#!/usr/bin/env bash
# Build everything and run every test suite. Usage: scripts/check-all.sh [--clean]
#   --clean   delete build/ and out/ first (a rebuild from scratch; third_party/ sources are kept)
# Each step runs in the devbox through its own script. Logs: out/check/<step>.log; serial logs out/serial-<run>.log.
# Needs H1 (scripts/h1-path.sh: $MXCORE_H1, default mxcore next to the main checkout) for the RTL source at the pinned commit and its vectors.
set -euo pipefail
cd "$(dirname "$0")/.."

if [ $# -gt 1 ] || { [ $# = 1 ] && [ "$1" != --clean ]; }; then
    echo "usage: scripts/check-all.sh [--clean]" >&2; exit 2
fi
if [ "${1:-}" = --clean ]; then
    rm -rf build out
fi
LOG=out/check
mkdir -p "$LOG"

step() {
    local name="$1"; shift
    local t0=$SECONDS
    if "$@" > "$LOG/$name.log" 2>&1; then
        printf '%-22s ok   (%ds)\n' "$name" $((SECONDS - t0))
    else
        printf '%-22s FAIL (%ds), see %s\n' "$name" $((SECONDS - t0)) "$LOG/$name.log"
        tail -n 20 "$LOG/$name.log"
        exit 1
    fi
}

vm() {   # vm <name> <kernel flavor> [MXCORE_DEVICE]
    local name="$1" flavor="$2" dev="${3:-mxcore-accel,id=mx}"
    step "initramfs-$name" scripts/build-initramfs.sh "$flavor"
    step "vm-$name" env MXCORE_DEVICE="$dev" MXCORE_VM_TIMEOUT=1200 scripts/run-vm.sh --kernel "$flavor"
    cp out/serial.log "out/serial-$name.log"
}

RTL_DEV=mxcore-accel,id=mx,backend=rtl,rtl-lib=$PWD/build/rtl-backend/libmxdot_rtl.so

step fetch-sources      scripts/fetch-sources.sh
step devbox             devbox/run.sh true
step host-test          devbox/run.sh make host-test
step ref-vs-h1          scripts/check-ref-vs-h1.sh
step rtl-backend        rtl-backend/build.sh
step rtl-test           devbox/run.sh make rtl-test
step qemu               scripts/build-qemu.sh
step qtest-c            env MXCORE_QTEST_BACKEND= scripts/run-qtests.sh
step qtest-rtl          env MXCORE_QTEST_BACKEND=rtl scripts/run-qtests.sh
step kernel-kasan       scripts/build-kernel.sh kasan
step kernel-kcsan       scripts/build-kernel.sh kcsan
step driver-kasan       scripts/build-driver.sh kasan
step driver-kcsan       scripts/build-driver.sh kcsan
step guest-tests        scripts/build-guest-tests.sh
vm c-kasan   kasan
vm c-kcsan   kcsan
vm rtl-kasan kasan "$RTL_DEV"

# The last check: the C and the RTL suite each printed their bit-exact lines, and ran on the backend they are named
# after (mxgemm_test prints the BACKEND register on its small/max lines). PASS only after it.
for s in c-kasan rtl-kasan; do
    grep -h "bit-exact" "out/serial-$s.log" || { echo "check-all: FAIL, no bit-exact line in out/serial-$s.log"; exit 1; }
    seen="$({ grep -a "bit-exact" "out/serial-$s.log" | grep -o 'backend [a-z]*' || true; } | sort -u | tr '\n' ' ')"
    if [ "$seen" != "backend ${s%%-*} " ]; then
        echo "check-all: FAIL, out/serial-$s.log ran on '${seen:-no backend}', want backend ${s%%-*}"; exit 1
    fi
done
# The RTL qtests ran on the RTL backend too: the qtest log shows each QEMU command line.
grep -q -- '-device mxcore-accel[^ ]*,backend=rtl' "$LOG/qtest-rtl.log" ||
    { echo "check-all: FAIL, $LOG/qtest-rtl.log has no QEMU started with backend=rtl"; exit 1; }
echo "check-all: PASS"
