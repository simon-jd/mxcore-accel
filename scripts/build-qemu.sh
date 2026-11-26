#!/usr/bin/env bash
# Apply patches/qemu/*.patch on top of the pinned QEMU tag and build qemu-system-x86_64 (+ our qtest).
# Usage: scripts/build-qemu.sh [--no-apply]   (--no-apply builds the current third_party/qemu tree as is)
# Output: build/qemu/qemu-system-x86_64, build/qemu/tests/qtest/mxcore-accel-test (once the patch adds it)
set -euo pipefail
cd "$(dirname "$0")/.."
if [ $# -gt 1 ] || { [ $# = 1 ] && [ "$1" != --no-apply ]; }; then
    echo "usage: scripts/build-qemu.sh [--no-apply]" >&2; exit 2
fi
if [ -z "${MXCORE_IN_DEVBOX:-}" ]; then exec devbox/run.sh scripts/build-qemu.sh "$@"; fi

. scripts/pins.sh
PROJ="$PWD"
SRC="$PROJ/third_party/qemu"
OUT="$PROJ/build/qemu"
GIT=(git -C "$SRC" -c user.name=mxcore-build -c user.email=build@localhost -c advice.detachedHead=false)

if [ "${1:-}" != --no-apply ]; then
    if [ -n "$("${GIT[@]}" status --porcelain --untracked-files=no)" ]; then
        echo "third_party/qemu has uncommitted changes; commit them on mxcore-dev first" >&2
        exit 1
    fi
    # A git am that failed in an earlier run (a patch that did not apply) leaves its session behind, and every later
    # git am refuses to start while it is there. Drop it; the branch is rebuilt from the tag below anyway.
    if [ -d "$("${GIT[@]}" rev-parse --absolute-git-dir)/rebase-apply" ]; then
        echo "dropping the git am session a failed earlier run left in third_party/qemu"
        "${GIT[@]}" am --abort
    fi
    "${GIT[@]}" checkout -q -f -B mxcore-build "$QEMU_TAG"
    shopt -s nullglob
    patches=("$PROJ"/patches/qemu/*.patch)
    if [ ${#patches[@]} -gt 0 ]; then
        "${GIT[@]}" am -q "${patches[@]}"
    fi
    echo "applied ${#patches[@]} patch(es) on $QEMU_TAG"
fi
# The device carries a copy of the C reference; it must match qemu-device/.
for f in mxdot_ref.c mxdot_ref.h; do
    if [ -f "$SRC/hw/misc/$f" ] && ! cmp -s "$SRC/hw/misc/$f" "$PROJ/qemu-device/$f"; then
        echo "hw/misc/$f in the QEMU patch differs from qemu-device/$f; re-export the patches" >&2
        exit 1
    fi
done

mkdir -p "$OUT"
if [ ! -f "$OUT/build.ninja" ]; then
    (cd "$OUT" && "$SRC/configure" --target-list=x86_64-softmmu --enable-kvm --disable-docs \
        --disable-gtk --disable-sdl --disable-vnc --disable-opengl --disable-spice --disable-xen \
        --disable-user)
fi
ninja -C "$OUT" qemu-system-x86_64
if [ -f "$SRC/tests/qtest/mxcore-accel-test.c" ]; then
    ninja -C "$OUT" tests/qtest/mxcore-accel-test
fi
echo "qemu: $OUT/qemu-system-x86_64"
