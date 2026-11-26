#!/usr/bin/env bash
# Build out/initramfs.cpio.gz: static busybox, guest/init, tests/guest/* (+ compiled test binaries in
# build/guest-bin/, test data in out/cases/), and build/driver-<flavor>/*.ko if built.
# Usage: scripts/build-initramfs.sh [kasan|kcsan]   (default kasan; must match the kernel run-vm boots)
set -euo pipefail
cd "$(dirname "$0")/.."
FLAVOR="${1:-kasan}"
if [ $# -gt 1 ] || { [ "$FLAVOR" != kasan ] && [ "$FLAVOR" != kcsan ]; }; then
    echo "usage: scripts/build-initramfs.sh [kasan|kcsan]" >&2; exit 2
fi
if [ -z "${MXCORE_IN_DEVBOX:-}" ]; then exec devbox/run.sh scripts/build-initramfs.sh "$@"; fi

ST=build/initramfs
rm -rf "$ST"
mkdir -p "$ST"/{bin,sbin,proc,sys,dev,tmp,tests,lib/modules,usr/bin,usr/sbin}
cp /bin/busybox "$ST/bin/busybox"
cp guest/init "$ST/init"
chmod 755 "$ST/init"
cp tests/guest/* "$ST/tests/"
[ -d build/guest-bin ] && cp build/guest-bin/* "$ST/tests/" 2>/dev/null || true
[ -d out/cases ] && cp -r out/cases "$ST/tests/cases"
ls build/driver-$FLAVOR/*.ko >/dev/null 2>&1 && cp build/driver-$FLAVOR/*.ko "$ST/lib/modules/"
chmod 755 "$ST"/tests/*.sh 2>/dev/null || true

mkdir -p out
(cd "$ST" && find . -print0 | cpio --null -o -H newc -R 0:0 --quiet) | gzip -1 > out/initramfs.cpio.gz
echo "initramfs: out/initramfs.cpio.gz ($(du -h out/initramfs.cpio.gz | cut -f1))"
