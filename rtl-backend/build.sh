#!/usr/bin/env bash
# Build the RTL backend: H1's rtl/mx_dot.sv (ARCH=1) at the commit pinned in docs/versions.md, compiled by Verilator,
# plus mxdot_rtl.cpp, into build/rtl-backend/libmxdot_rtl.so (C ABI, see mxdot_rtl.h).
# H1's repository is only read (git show of the pinned commit), never its working tree.
set -euo pipefail
cd "$(dirname "$0")/.."
if [ -z "${MXCORE_IN_DEVBOX:-}" ]; then exec devbox/run.sh rtl-backend/build.sh "$@"; fi

H1="$(scripts/h1-path.sh)"
COMMIT="$(grep -m1 '^| H1 RTL |' docs/versions.md | grep -o '[0-9a-f]\{40\}')"
[ -n "$COMMIT" ] || { echo "rtl-backend: no H1 RTL commit in docs/versions.md" >&2; exit 1; }
OUT=build/rtl-backend
mkdir -p "$OUT/src"
git -C "$H1" show "$COMMIT:rtl/mx_dot.sv" > "$OUT/src/mx_dot.sv.new"
if ! cmp -s "$OUT/src/mx_dot.sv.new" "$OUT/src/mx_dot.sv"; then
    mv "$OUT/src/mx_dot.sv.new" "$OUT/src/mx_dot.sv"
else
    rm "$OUT/src/mx_dot.sv.new"
fi
echo "$COMMIT" > "$OUT/h1-commit"

# Generate, then compile with make: Verilator 5.020's own --build -j aborts on a fresh tree
# ("attempted to destroy locked Thread Pool").
{
    verilator --cc -O3 --x-assign fast --x-initial fast --noassert \
        -Wno-fatal -GARCH=1 --top-module mx_dot --prefix Vmx_dot \
        -CFLAGS "-fPIC" -Mdir "$OUT/obj" "$OUT/src/mx_dot.sv" &&
    make -C "$OUT/obj" -f Vmx_dot.mk -j "$(nproc)" OPT_FAST=-O3 OPT_SLOW=-O2 OPT_GLOBAL=-O2 \
        Vmx_dot__ALL.a libverilated.a
} > "$OUT/verilator.log" 2>&1 || { tail -n 30 "$OUT/verilator.log" >&2; exit 1; }

VROOT="$(verilator --getenv VERILATOR_ROOT)"
g++ -std=c++17 -O2 -fPIC -shared -fvisibility=hidden -Wall -Wextra -Werror \
    -isystem "$OUT/obj" -isystem "$VROOT/include" -isystem "$VROOT/include/vltstd" -Irtl-backend \
    -o "$OUT/libmxdot_rtl.so" rtl-backend/mxdot_rtl.cpp \
    "$OUT/obj/Vmx_dot__ALL.a" "$OUT/obj/libverilated.a" -Wl,--exclude-libs,ALL -pthread -latomic
echo "rtl-backend: $OUT/libmxdot_rtl.so (H1 ${COMMIT:0:7}, ARCH=1, Verilator $(verilator --version | cut -d' ' -f2))"
