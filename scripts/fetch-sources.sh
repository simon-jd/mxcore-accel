#!/usr/bin/env bash
# Fetch pinned upstream sources (scripts/pins.sh) into third_party/ (git-ignored). Idempotent.
set -euo pipefail
cd "$(dirname "$0")/.."
. scripts/pins.sh   # QEMU_TAG QEMU_COMMIT LINUX_VER LINUX_SHA256

QEMU_URL=https://gitlab.com/qemu-project/qemu.git
LINUX_URL=https://cdn.kernel.org/pub/linux/kernel/v7.x

mkdir -p third_party
cd third_party

# MXCORE_SOURCES=<dir>: take the sources from another checkout's third_party/ instead of the network. QEMU is cloned
# from that git repository at the pinned tag; the Linux tarball is copied from there and extracted here. Both are
# checked against the hashes pinned in scripts/pins.sh, as on the network path, so a cache cannot change what gets built.
SRC_CACHE="${MXCORE_SOURCES:+$(realpath "$MXCORE_SOURCES")}"
if [ ! -d qemu/.git ]; then
    if [ -n "$SRC_CACHE" ]; then
        git clone -q --depth 1 --branch "$QEMU_TAG" "file://$SRC_CACHE/qemu" qemu
        git -C qemu remote set-url origin "$QEMU_URL"
    else
        git clone -q --depth 1 --branch "$QEMU_TAG" "$QEMU_URL" qemu
    fi
fi
got="$(git -C qemu rev-parse "$QEMU_TAG^{commit}")"
if [ "$got" != "$QEMU_COMMIT" ]; then
    echo "qemu $QEMU_TAG is commit $got, not the pinned $QEMU_COMMIT" >&2
    exit 1
fi
echo "qemu $QEMU_TAG commit $got (pinned)"

tarball="linux-$LINUX_VER.tar.xz"
if [ ! -d "linux-$LINUX_VER" ]; then
    if [ -n "$SRC_CACHE" ]; then
        if [ ! -f "$SRC_CACHE/$tarball" ]; then
            echo "no $tarball in $SRC_CACHE (run scripts/fetch-sources.sh in that checkout first)" >&2
            exit 1
        fi
        cp -f "$SRC_CACHE/$tarball" .
        echo "$tarball copied from $SRC_CACHE"
    elif [ ! -f "$tarball" ]; then
        curl -fsSLO "$LINUX_URL/$tarball"
        curl -fsSL "$LINUX_URL/sha256sums.asc" -o linux-sha256sums.asc
        want="$(awk -v f="$tarball" '$2==f {print $1}' linux-sha256sums.asc)"
        if [ "$want" != "$LINUX_SHA256" ]; then
            echo "sha256sums.asc lists '$want' for $tarball, not the pinned $LINUX_SHA256" >&2
            exit 1
        fi
    fi
    got="$(sha256sum "$tarball" | cut -d' ' -f1)"
    if [ "$got" != "$LINUX_SHA256" ]; then
        echo "sha256 mismatch for $tarball: want $LINUX_SHA256 (pinned) got $got" >&2
        rm -f "$tarball"
        exit 1
    fi
    echo "$tarball sha256 $got (pinned; the same hash as cdn.kernel.org sha256sums.asc)"
    # Extract beside the final place and rename once complete: an extraction that stops partway must not leave a
    # linux-<ver> that the check above takes as ready. The tarball is kept (git-ignored) so that other checkouts
    # can use this one as MXCORE_SOURCES.
    tmp="linux-$LINUX_VER.extracting"
    rm -rf "$tmp"
    mkdir "$tmp"
    tar -xf "$tarball" -C "$tmp"
    mv "$tmp/linux-$LINUX_VER" "linux-$LINUX_VER"
    rmdir "$tmp"
fi
ln -sfn "linux-$LINUX_VER" linux
echo "linux $LINUX_VER ready"
