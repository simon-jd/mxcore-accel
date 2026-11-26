#!/usr/bin/env bash
# Build the guest kernel out of tree. Usage: scripts/build-kernel.sh [kasan|kcsan]
# Output: build/linux-<flavor>/arch/x86/boot/bzImage (also the dir the driver builds against).
set -euo pipefail
cd "$(dirname "$0")/.."
FLAVOR="${1:-kasan}"
if [ $# -gt 1 ] || { [ "$FLAVOR" != kasan ] && [ "$FLAVOR" != kcsan ]; }; then
    echo "usage: scripts/build-kernel.sh [kasan|kcsan]" >&2; exit 2
fi
if [ -z "${MXCORE_IN_DEVBOX:-}" ]; then exec devbox/run.sh scripts/build-kernel.sh "$FLAVOR"; fi

SRC=third_party/linux
OUT=build/linux-$FLAVOR
mkdir -p "$OUT"
make -s -C "$SRC" O="$PWD/$OUT" x86_64_defconfig
frags=(guest/kconfig.fragment)
[ "$FLAVOR" = kcsan ] && frags+=(guest/kconfig.kcsan)
"$SRC"/scripts/kconfig/merge_config.sh -m -O "$OUT" "$OUT/.config" "${frags[@]}" >/dev/null
make -s -C "$SRC" O="$PWD/$OUT" olddefconfig

# Every requested option must have survived olddefconfig (a later fragment overrides an earlier one).
declare -A want
for f in "${frags[@]}"; do
    while IFS= read -r line; do
        case "$line" in ''|'#'*) continue ;; esac
        want["${line%%=*}"]="$line"
    done < "$f"
done
fail=0
for key in "${!want[@]}"; do
    line="${want[$key]}"; val="${line#*=}"
    if [ "$val" = n ]; then
        grep -q "^$key=" "$OUT/.config" && { echo "config: $key should be off" >&2; fail=1; }
    else
        grep -qx "$line" "$OUT/.config" || { echo "config: $line not set (got: $(grep "^$key=\|$key is not set" "$OUT/.config"))" >&2; fail=1; }
    fi
done
[ $fail = 0 ] || exit 1

make -s -C "$SRC" O="$PWD/$OUT" -j"$(nproc)" bzImage modules
make -s -C "$SRC" O="$PWD/$OUT" -j"$(nproc)" modules_prepare
echo "kernel $FLAVOR: $OUT/arch/x86/boot/bzImage"
