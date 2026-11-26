#!/usr/bin/env bash
# Kernel style gate: checkpatch.pl --strict from the pinned Linux tree on the driver and the uapi header must report
# nothing at all (no error, warning or check). Usage: scripts/check-kernel-style.sh (part of make host-test; needs
# third_party/linux from scripts/fetch-sources.sh). File mode (-f): the commits themselves carry no Signed-off-by.
set -euo pipefail
cd "$(dirname "$0")/.."
CP=third_party/linux/scripts/checkpatch.pl
[ -f "$CP" ] || { echo "check-kernel-style: FAIL, no $CP (run scripts/fetch-sources.sh)"; exit 1; }
files=(driver/*.c driver/*.h include/uapi/drm/mxcore_accel.h)
out="$(perl "$CP" --strict --no-tree --terse --show-types -f "${files[@]}" 2>&1 || true)"
if [ -n "$out" ]; then
    echo "$out"
    echo "check-kernel-style: FAIL (${#files[@]} files)"
    exit 1
fi
echo "check-kernel-style: PASS (${#files[@]} files, checkpatch --strict clean)"
