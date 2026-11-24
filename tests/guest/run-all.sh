#!/bin/sh
# Runs every test named in /tests/list (one per line, '#' comments) in order; stops at the first failure
# and writes its name to /tmp/failed. An optional MXCORE_TESTS=a,b on the kernel command line
# (passed to init as an environment variable) restricts the run.
cd /tests
if [ -n "${MXCORE_TESTS:-}" ]; then
    list="$(echo "$MXCORE_TESTS" | tr , ' ')"
else
    list="$(grep -v '^#' /tests/list 2>/dev/null)"
fi
for t in $list; do
    echo "MXCORE-RUN: $t"
    if ! "/tests/$t"; then
        echo "MXCORE-RUN: $t FAILED"
        echo "$t" > /tmp/failed
        exit 1
    fi
    echo "MXCORE-RUN: $t ok"
done
exit 0
