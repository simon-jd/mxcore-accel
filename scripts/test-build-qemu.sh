#!/usr/bin/env bash
# scripts/build-qemu.sh must not stay wedged after a git am that failed in an earlier run (a patch that did not apply
# leaves .git/rebase-apply behind). Runs a copy of the script in a stub tree under build/: a tiny git repository
# tagged with the pinned QEMU tag stands in for third_party/qemu, and its configure exits 1, so nothing is built.
# Usage: scripts/test-build-qemu.sh (part of make host-test)
set -euo pipefail
cd "$(dirname "$0")/.."
. scripts/pins.sh
mkdir -p build
T="$(mktemp -d "$PWD/build/test-build-qemu.XXXXXX")"
trap 'rm -rf "$T"' EXIT
fail=0

W="$T/w" Q="$T/w/third_party/qemu"
mkdir -p "$W/scripts" "$W/patches/qemu" "$Q"
cp scripts/build-qemu.sh scripts/pins.sh "$W/scripts/"
G=(git -C "$Q" -c user.name=t -c user.email=t@t -c advice.detachedHead=false)
git init -q "$Q"
printf 'line 1\n' > "$Q/file"
printf '#!/bin/sh\necho "stub configure: nothing is built" >&2\nexit 1\n' > "$Q/configure"
chmod +x "$Q/configure"
"${G[@]}" add -A
"${G[@]}" commit -q -m base
"${G[@]}" tag "$QEMU_TAG"
# Two patches on top of the tag: "good" applies to it, "bad" only on top of "good".
"${G[@]}" checkout -q -b dev
printf 'line 1\nline 2\n' > "$Q/file"
"${G[@]}" commit -q -am good
printf 'line 1\nline 2 changed\n' > "$Q/file"
"${G[@]}" commit -q -am bad
"${G[@]}" format-patch -q -o "$T/patches" "$QEMU_TAG..dev"

run() {   # run <name> <patch file>: build-qemu.sh with only that patch in patches/qemu/
    rm -f "$W"/patches/qemu/*.patch
    cp "$T"/patches/"$2" "$W/patches/qemu/"
    MXCORE_IN_DEVBOX=1 "$W/scripts/build-qemu.sh" > "$T/$1.out" 2>&1 || true
}
run bad-patch '0002-bad.patch'
if [ ! -d "$Q/.git/rebase-apply" ]; then
    echo "FAIL setup: the bad patch did not leave a git am session behind:"; sed 's/^/    /' "$T/bad-patch.out"; fail=1
fi
run good-patch '0001-good.patch'
if grep -q "^applied 1 patch(es) on $QEMU_TAG" "$T/good-patch.out"; then
    echo "ok   am-after-failed-am"
else
    echo "FAIL am-after-failed-am: the good patch was not applied:"; sed 's/^/    /' "$T/good-patch.out"; fail=1
fi
if [ $fail = 0 ]; then echo "test-build-qemu: PASS"; else echo "test-build-qemu: FAIL"; exit 1; fi
