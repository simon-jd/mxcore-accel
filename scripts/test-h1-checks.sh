#!/usr/bin/env bash
# The H1-vector checks must fail when they check nothing: scripts/check-ref-vs-h1.sh and make rtl-test with H1's
# repository missing, and mxdot_tool given no vector line at all. Usage: scripts/test-h1-checks.sh (part of make
# host-test). The rtl-test case needs build/rtl-backend/libmxdot_rtl.so (rtl-backend/build.sh) and is skipped without it.
set -euo pipefail
cd "$(dirname "$0")/.."
make -s build/host/mxdot_tool
mkdir -p build
T="$(mktemp -d "$PWD/build/test-h1-checks.XXXXXX")"
trap 'rm -rf "$T"' EXIT
fail=0
NO_H1="$T/no-h1"   # never created

expect_fail() {   # expect_fail <name> <pattern in output> <command...>: must exit non-zero and say why
    local name="$1" want="$2"; shift 2
    if "$@" > "$T/$name.out" 2>&1; then
        echo "FAIL $name: exit 0:"; tail -n 5 "$T/$name.out" | sed 's/^/    /'; fail=1
    elif ! grep -q "$want" "$T/$name.out"; then
        echo "FAIL $name: failed without saying '$want':"; tail -n 5 "$T/$name.out" | sed 's/^/    /'; fail=1
    else
        echo "ok   $name"
    fi
}

expect_fail ref-vs-h1-no-h1 'h1-vectors:' env MXCORE_H1="$NO_H1" scripts/check-ref-vs-h1.sh
RTL_LIB=build/rtl-backend/libmxdot_rtl.so
if [ -f "$RTL_LIB" ]; then
    # -o: use the library as it is; this case is about the vectors, not about rebuilding the RTL.
    expect_fail rtl-test-no-h1 'h1-vectors:' env MXCORE_H1="$NO_H1" make -s -o "$RTL_LIB" rtl-test
else
    echo "skip rtl-test-no-h1: no $RTL_LIB (built by rtl-backend/build.sh)"
fi
: > "$T/empty.vec"
printf '# a comment and a blank line, no vector\n\n' > "$T/comments.vec"
expect_fail mxdot-no-files      'no vector lines' build/host/mxdot_tool
expect_fail mxdot-empty-file    'no vector lines' build/host/mxdot_tool "$T/empty.vec"
expect_fail mxdot-comments-only 'no vector lines' build/host/mxdot_tool "$T/comments.vec"
if [ $fail = 0 ]; then echo "test-h1-checks: PASS"; else echo "test-h1-checks: FAIL"; exit 1; fi
