#!/usr/bin/env bash
# Build the guest test binaries (static) into build/guest-bin/ and the test cases into out/cases/.
set -euo pipefail
cd "$(dirname "$0")/.."
if [ -z "${MXCORE_IN_DEVBOX:-}" ]; then exec devbox/run.sh scripts/build-guest-tests.sh "$@"; fi
mkdir -p build/guest-bin
# Sanitized uapi headers of the pinned kernel (drm.h etc.).
[ -f build/kheaders/include/drm/drm.h ] ||
    make -s -C third_party/linux O="$PWD/build/linux-kasan" headers_install INSTALL_HDR_PATH="$PWD/build/kheaders"
gcc -O2 -g -Wall -Wextra -Werror -std=gnu11 -static -pthread \
    -I include/uapi/drm -isystem build/kheaders/include -I build/kheaders/include/drm \
    -o build/guest-bin/mxgemm_test tests/guest/mxgemm_test.c
# Cases: small and max for the bit-exact tests, mp0..mp3 for the multi-process test.
python3 scripts/gen-gemm-case.py small 4 4 64
python3 scripts/gen-gemm-case.py max 256 256 4096
for i in 0 1 2 3; do python3 scripts/gen-gemm-case.py "mp$i" $((8 + 8 * i)) $((24 - 4 * i)) $((256 * (i + 1))); done
python3 scripts/gen-gemm-case.py min1 1 1 32
python3 scripts/gen-gemm-case.py --extremes extremes
ls -l build/guest-bin out/cases
