#!/usr/bin/env bash
# Development helper: our QEMU changes are commits on branch mxcore-dev in third_party/qemu.
# Copies qemu-device/mxdot_ref.[ch] into the tree, amends them into the last commit if they changed,
# and regenerates patches/qemu/*.patch against the pinned tag.
set -euo pipefail
cd "$(dirname "$0")/.."
. scripts/pins.sh
SRC=third_party/qemu
G=(git -C "$SRC" -c user.name=mxcore-dev -c user.email=dev@localhost)
[ "$("${G[@]}" rev-parse --abbrev-ref HEAD)" = mxcore-dev ] || { echo "third_party/qemu is not on mxcore-dev" >&2; exit 1; }
cp qemu-device/mxdot_ref.c qemu-device/mxdot_ref.h "$SRC/hw/misc/"
"${G[@]}" add -A
"${G[@]}" diff --cached --quiet || "${G[@]}" commit -q --amend --no-edit
rm -f patches/qemu/*.patch
mkdir -p patches/qemu
"${G[@]}" format-patch -q --no-signature -o "$PWD/patches/qemu" "$QEMU_TAG..mxcore-dev"
ls patches/qemu
