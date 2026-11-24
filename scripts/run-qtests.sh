#!/usr/bin/env bash
# Run the mxcore-accel qtests against build/qemu (built by scripts/build-qemu.sh).
# Usage: scripts/run-qtests.sh [gtest args, e.g. -p /mxcore-accel/single_gemm]
# MXCORE_QTEST_BACKEND=rtl runs them with -device mxcore-accel,backend=rtl, loading the RTL library
# from $MXCORE_RTL_LIB (default build/rtl-backend/libmxdot_rtl.so, built by rtl-backend/build.sh).
set -euo pipefail
cd "$(dirname "$0")/.."
if [ -z "${MXCORE_IN_DEVBOX:-}" ]; then
    MXCORE_DEVBOX_ARGS="-e MXCORE_QTEST_BACKEND=${MXCORE_QTEST_BACKEND:-} -e MXCORE_RTL_LIB=${MXCORE_RTL_LIB:-}" \
        exec devbox/run.sh scripts/run-qtests.sh "$@"
fi
export QTEST_QEMU_BINARY=build/qemu/qemu-system-x86_64
if [ "${MXCORE_QTEST_BACKEND:-}" = rtl ]; then
    export MXCORE_RTL_LIB="$(realpath "${MXCORE_RTL_LIB:-build/rtl-backend/libmxdot_rtl.so}")"
fi
exec build/qemu/tests/qtest/mxcore-accel-test --tap -k "$@"
