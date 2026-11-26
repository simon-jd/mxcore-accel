#!/usr/bin/env bash
# scripts/fetch-sources.sh must check the pinned hashes when it takes the sources from a local cache
# (MXCORE_SOURCES), not trust that checkout. Runs a copy of the script in a temp dir against fake caches;
# no network. Usage: scripts/test-fetch-sources.sh (part of make host-test)
set -euo pipefail
cd "$(dirname "$0")/.."
T="$(mktemp -d)"
trap 'rm -rf "$T"' EXIT
fail=0
ver="$(. scripts/pins.sh && echo "$LINUX_VER")"
tag="$(. scripts/pins.sh && echo "$QEMU_TAG")"

# A fake QEMU repository whose tag is not the pinned commit.
git init -q "$T/cache/qemu"
git -C "$T/cache/qemu" -c user.name=t -c user.email=t@t commit -q --allow-empty -m fake
git -C "$T/cache/qemu" tag "$tag"
# A fake Linux tree and a tarball that does not match the pinned hash.
mkdir -p "$T/cache/linux-$ver" "$T/src/linux-$ver"
echo fake > "$T/src/linux-$ver/Makefile"
tar -cJf "$T/cache/linux-$ver.tar.xz" -C "$T/src" "linux-$ver"
cp -r "$T/src/linux-$ver/." "$T/cache/linux-$ver/"
echo "0000  linux-$ver.tar.xz" > "$T/cache/linux-sha256sums.asc"

run() {   # run <name> <want pattern in output>: the fetch must fail and say why
    rm -rf "$T/w"; mkdir -p "$T/w/scripts"; cp scripts/fetch-sources.sh scripts/pins.sh "$T/w/scripts/"
    if MXCORE_SOURCES="$T/cache" "$T/w/scripts/fetch-sources.sh" > "$T/$1.out" 2>&1; then
        echo "FAIL $1: fetch-sources accepted it"; fail=1
    elif ! grep -q "$2" "$T/$1.out"; then
        echo "FAIL $1: failed without saying '$2':"; sed 's/^/    /' "$T/$1.out"; fail=1
    else
        echo "ok   $1"
    fi
}
run qemu-wrong-commit "not the pinned"
# A commit hash cannot be faked, so test the Linux check on its own: a copy of the pins with the fake QEMU commit.
rm -rf "$T/w"; mkdir -p "$T/w/scripts"; cp scripts/fetch-sources.sh scripts/pins.sh "$T/w/scripts/"
fake="$(git -C "$T/cache/qemu" rev-parse HEAD)"
sed -i "s/^QEMU_COMMIT=.*/QEMU_COMMIT=$fake/" "$T/w/scripts/pins.sh"
if MXCORE_SOURCES="$T/cache" "$T/w/scripts/fetch-sources.sh" > "$T/linux.out" 2>&1; then
    echo "FAIL linux-bad-tarball: fetch-sources accepted it"; fail=1
elif ! grep -q "sha256 mismatch" "$T/linux.out"; then
    echo "FAIL linux-bad-tarball: failed without 'sha256 mismatch':"; sed 's/^/    /' "$T/linux.out"; fail=1
elif [ -e "$T/w/third_party/linux-$ver/Makefile" ]; then
    echo "FAIL linux-bad-tarball: the unverified tree was left in third_party/"; fail=1
else
    echo "ok   linux-bad-tarball"
fi

# A tarball that matches its pinned hash but cannot be extracted to the end (here: cut in half, and that half
# pinned), standing in for an extraction that was interrupted. The run must fail and must not leave a
# third_party/linux-<ver> that a later run takes as ready.
mkdir -p "$T/src2/linux-$ver" "$T/cache2"
echo fake > "$T/src2/linux-$ver/Makefile"
head -c 2000000 /dev/urandom > "$T/src2/linux-$ver/zz-big"
tar --sort=name -cJf "$T/full.tar.xz" -C "$T/src2" "linux-$ver"
head -c $(( $(stat -c %s "$T/full.tar.xz") / 2 )) "$T/full.tar.xz" > "$T/cache2/linux-$ver.tar.xz"
cp -r "$T/cache/qemu" "$T/cache2/qemu"
rm -rf "$T/w"; mkdir -p "$T/w/scripts"; cp scripts/fetch-sources.sh scripts/pins.sh "$T/w/scripts/"
half="$(sha256sum "$T/cache2/linux-$ver.tar.xz" | cut -d' ' -f1)"
sed -i -e "s/^QEMU_COMMIT=.*/QEMU_COMMIT=$fake/" -e "s/^LINUX_SHA256=.*/LINUX_SHA256=$half/" "$T/w/scripts/pins.sh"
first=0 second=0
MXCORE_SOURCES="$T/cache2" "$T/w/scripts/fetch-sources.sh" > "$T/half1.out" 2>&1 || first=$?
MXCORE_SOURCES="$T/cache2" "$T/w/scripts/fetch-sources.sh" > "$T/half2.out" 2>&1 || second=$?
if [ $first = 0 ]; then
    echo "FAIL linux-half-extracted: the cut tarball extracted without an error:"; sed 's/^/    /' "$T/half1.out"; fail=1
elif [ $second = 0 ]; then
    echo "FAIL linux-half-extracted: a second run accepted the half-extracted tree:"; sed 's/^/    /' "$T/half2.out"
    fail=1
elif [ -e "$T/w/third_party/linux-$ver" ]; then
    echo "FAIL linux-half-extracted: the half-extracted tree was left as third_party/linux-$ver"; fail=1
else
    echo "ok   linux-half-extracted"
fi
if [ $fail = 0 ]; then echo "test-fetch-sources: PASS"; else echo "test-fetch-sources: FAIL"; exit 1; fi
