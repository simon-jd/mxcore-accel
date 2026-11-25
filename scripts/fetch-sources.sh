#!/usr/bin/env bash
# Fetch pinned upstream sources into third_party/ (git-ignored). Idempotent.
set -euo pipefail
cd "$(dirname "$0")/.."

QEMU_TAG=v10.2.4
QEMU_URL=https://gitlab.com/qemu-project/qemu.git
LINUX_VER=7.3.6
LINUX_URL=https://cdn.kernel.org/pub/linux/kernel/v7.x

mkdir -p third_party
cd third_party

# MXCORE_SOURCES=<dir>: take the sources from another checkout's third_party/ instead of the network (QEMU is cloned
# from that git repository at the pinned tag; the Linux tree, checksum-verified there, is hard-link copied).
SRC_CACHE="${MXCORE_SOURCES:+$(realpath "$MXCORE_SOURCES")}"
if [ ! -d qemu/.git ]; then
    if [ -n "$SRC_CACHE" ]; then
        git clone -q --depth 1 --branch "$QEMU_TAG" "file://$SRC_CACHE/qemu" qemu
        git -C qemu remote set-url origin "$QEMU_URL"
    else
        git clone -q --depth 1 --branch "$QEMU_TAG" "$QEMU_URL" qemu
    fi
fi
echo "qemu $QEMU_TAG commit $(git -C qemu rev-parse "$QEMU_TAG^{commit}")"

if [ ! -d "linux-$LINUX_VER" ] && [ -n "$SRC_CACHE" ]; then
    cp -al "$SRC_CACHE/linux-$LINUX_VER" "linux-$LINUX_VER"
    cp "$SRC_CACHE/linux-sha256sums.asc" .
    echo "linux-$LINUX_VER copied from $SRC_CACHE"
fi
if [ ! -d "linux-$LINUX_VER" ]; then
    curl -fsSLO "$LINUX_URL/linux-$LINUX_VER.tar.xz"
    curl -fsSL "$LINUX_URL/sha256sums.asc" -o linux-sha256sums.asc
    want="$(awk -v f="linux-$LINUX_VER.tar.xz" '$2==f {print $1}' linux-sha256sums.asc)"
    got="$(sha256sum "linux-$LINUX_VER.tar.xz" | cut -d' ' -f1)"
    if [ -z "$want" ] || [ "$want" != "$got" ]; then
        echo "sha256 mismatch for linux-$LINUX_VER.tar.xz: want '$want' got '$got'" >&2
        exit 1
    fi
    echo "linux-$LINUX_VER.tar.xz sha256 $got (matches sha256sums.asc)"
    tar -xf "linux-$LINUX_VER.tar.xz"
    rm -f "linux-$LINUX_VER.tar.xz"
fi
ln -sfn "linux-$LINUX_VER" linux
echo "linux $LINUX_VER ready"
