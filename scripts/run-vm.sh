#!/usr/bin/env bash
# Boot the test guest under KVM and judge the run from the serial log.
# Usage: scripts/run-vm.sh [--kernel kasan|kcsan] [--tests a,b] [--append "..."] [--qemu-args ARGS...]
# Exit 0 only if out/serial.log has "MXCORE-TEST: PASS" and no kernel splat.
set -euo pipefail
cd "$(dirname "$0")/.."
# MXCORE_DEVICE overrides the accelerator -device string (default mxcore-accel,id=mx).
if [ -z "${MXCORE_IN_DEVBOX:-}" ]; then
    MXCORE_DEVBOX_ARGS="-e MXCORE_DEVICE=${MXCORE_DEVICE:-mxcore-accel,id=mx} -e MXCORE_VM_TIMEOUT=${MXCORE_VM_TIMEOUT:-300}" \
        exec devbox/run.sh scripts/run-vm.sh "$@"
fi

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

splat="$(grep -E 'BUG:|KASAN:|WARNING:|possible recursive locking|Kernel panic|kmemleak: [0-9]+ new suspected' "$SERIAL" | grep -v 'BUG: KCSAN:' | head -5 || true)"
# KCSAN also reports long-known benign races in unrelated core code (n_tty, ...). Fail only on reports
# whose stacks touch our driver or the DRM / dma-fence / scheduler code it uses; list the others.
kcsan="$(awk '/BUG: KCSAN:/ { inrep = 1; hdr = $0; ours = 0 }
              inrep && /mxcore|drm_|dma_fence|dma_resv|drm_sched/ { ours = 1 }
              inrep && /Reported by Kernel Concurrency Sanitizer/ { print (ours ? "OURS " : "other ") hdr; inrep = 0 }' "$SERIAL")"
if [ -n "$kcsan" ]; then
    echo "run-vm: KCSAN reports:"; echo "$kcsan"
    ours="$(echo "$kcsan" | grep '^OURS' | head -5 || true)"
    if [ -n "$ours" ]; then splat="$splat${splat:+
}$ours"; fi
fi
if [ $qrc -eq 124 ]; then echo "run-vm: timeout"; fi
if [ -n "$splat" ]; then
    echo "run-vm: kernel splat:"; echo "$splat"; exit 1
fi
if grep -q '^MXCORE-TEST: PASS' "$SERIAL"; then
    echo "run-vm: PASS"; exit 0
fi
echo "run-vm: $(grep -a '^MXCORE-TEST' "$SERIAL" || echo 'no verdict') (qemu rc=$qrc)"
exit 1
