#!/usr/bin/env bash
# Build driver/ as an out-of-tree module for build/linux-<flavor> (default kasan).
# Usage: scripts/build-driver.sh [kasan|kcsan]   -> build/driver-<flavor>/mxcore_accel.ko
set -euo pipefail
cd "$(dirname "$0")/.."
FLAVOR="${1:-kasan}"
if [ $# -gt 1 ] || { [ "$FLAVOR" != kasan ] && [ "$FLAVOR" != kcsan ]; }; then
    echo "usage: scripts/build-driver.sh [kasan|kcsan]" >&2; exit 2
fi
if [ -z "${MXCORE_IN_DEVBOX:-}" ]; then exec devbox/run.sh scripts/build-driver.sh "$@"; fi
[ -f "build/linux-$FLAVOR/Module.symvers" ] || { echo "build/linux-$FLAVOR not built (scripts/build-kernel.sh $FLAVOR)" >&2; exit 1; }
make -C driver FLAVOR="$FLAVOR" W=1
ls -l "build/driver-$FLAVOR/mxcore_accel.ko"
