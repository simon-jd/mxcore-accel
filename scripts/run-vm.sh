#!/usr/bin/env bash
# Boot the test guest under KVM and judge the run from the serial log.
# Usage: scripts/run-vm.sh [--kernel kasan|kcsan] [--tests a,b] [--append "..."] [--qemu-args ARGS...]
# Exit 0 only if out/serial.log has "MXCORE-TEST: PASS", an "ok" line for every test asked for, no kernel splat, and
# QEMU exited 0 (the verdict is scripts/judge-run.sh).
set -euo pipefail
cd "$(dirname "$0")/.."
# MXCORE_DEVICE overrides the accelerator -device string (default mxcore-accel,id=mx); MXCORE_VM_TIMEOUT (seconds,
# default 300), MXCORE_QEMU, MXCORE_SERIAL and MXCORE_QMP override the defaults below. devbox/run.sh passes them in.
if [ -z "${MXCORE_IN_DEVBOX:-}" ]; then exec devbox/run.sh scripts/run-vm.sh "$@"; fi

FLAVOR=kasan
TESTS=""
APPEND_EXTRA=""
QARGS=()
while [ $# -gt 0 ]; do
    case "$1" in
        --kernel) FLAVOR="$2"; shift 2 ;;
        --tests) TESTS="$2"; shift 2 ;;
        --append) APPEND_EXTRA="$2"; shift 2 ;;
        --qemu-args) shift; QARGS=("$@"); break ;;
        *) echo "unknown arg $1" >&2; exit 2 ;;
    esac
done
case "$FLAVOR" in kasan|kcsan) ;; *) echo "unknown kernel flavor '$FLAVOR' (kasan|kcsan)" >&2; exit 2 ;; esac
# How many tests the guest is asked to run, split as tests/guest/run-all.sh splits them: the --tests list,
# or the non-comment lines of tests/guest/list (the copy in the initramfs).
if [ -n "$TESTS" ]; then
    NTESTS=$(( $(printf '%s\n' "${TESTS//,/ }" | wc -w) ))
else
    NTESTS=$(( $({ grep -v '^#' tests/guest/list || true; } | wc -w) ))
fi

QEMU="${MXCORE_QEMU:-build/qemu/qemu-system-x86_64}"
KERNEL=build/linux-$FLAVOR/arch/x86/boot/bzImage
INITRD=out/initramfs.cpio.gz
SERIAL="${MXCORE_SERIAL:-out/serial.log}"
QMP="${MXCORE_QMP:-out/qmp.sock}"
mkdir -p out
rm -f "$SERIAL" "$QMP"

APPEND="console=ttyS0 panic=-1 kasan.fault=report loglevel=7 $APPEND_EXTRA"
[ -n "$TESTS" ] && APPEND="$APPEND MXCORE_TESTS=$TESTS"

# Guest control channel: ttyS1 <-> out/ctl.sock <-> scripts/qmp.py serve <-> QMP (tests/guest/hostctl).
CTL="${QMP%.sock}-ctl.sock"
rm -f "$CTL"
python3 scripts/qmp.py serve "$CTL" "$QMP" > "${SERIAL%.log}-hostctl.log" 2>&1 &
bridge=$!

set +e
timeout "${MXCORE_VM_TIMEOUT:-300}" "$QEMU" -machine q35 -accel kvm -cpu host -smp 2 -m 2G \
    -nographic -no-reboot -monitor none \
    -kernel "$KERNEL" -initrd "$INITRD" -append "$APPEND" \
    -serial "file:$SERIAL" -qmp "unix:$QMP,server=on,wait=off" \
    -chardev "socket,id=ctl,path=$CTL,server=on,wait=off" -device isa-serial,chardev=ctl,index=1 \
    -device "${MXCORE_DEVICE:-mxcore-accel,id=mx}" \
    "${QARGS[@]}"
qrc=$?
kill "$bridge" 2>/dev/null
wait "$bridge" 2>/dev/null
set -e

exec scripts/judge-run.sh "$SERIAL" "$qrc" "$NTESTS"
