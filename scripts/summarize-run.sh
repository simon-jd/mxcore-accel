#!/usr/bin/env bash
# Print the result lines of one scripts/check-all.sh run as Markdown, for docs/results/runs.md.
# out/ is git-ignored, so the logs the docs cite live only on the machine that ran them; this keeps their numbers.
# Usage: scripts/summarize-run.sh <step log dir (out/check)> <serial log dir (out)> <summary log (check-all stdout)> <title>
set -euo pipefail
CHECK="$1"; OUT="$2"; SUMMARY="$3"; TITLE="$4"

echo "## $TITLE"
echo
echo '```'
grep -h -E '^[a-z0-9-]+ +(ok|FAIL)|^check-all: ' "$SUMMARY" || true
echo '```'
echo
echo '```'
grep -h -E '^PASS: |^checked |^rtl: |^test-[a-z-]+: |^(not )?ok [0-9]' "$CHECK"/*.log 2>/dev/null || true
echo '```'
# Serial logs: the result lines a test printed while it ran, i.e. the "<name>: ..." lines between
# "MXCORE-RUN: <wrapper>" and "MXCORE-RUN: <wrapper> ok|FAILED" (kernel lines start with a timestamp and do not
# match), except a wrapper's own "test_<x>: ok", which repeats the marker. Plus the MXCORE-TEST verdict and any
# KCSAN report header, wherever they are. The serial console ends lines with CR LF; lines are printed as they are.
for s in c-kasan c-kcsan rtl-kasan; do
    f="$OUT/serial-$s.log"
    [ -f "$f" ] || continue
    echo
    echo "Serial \`serial-$s.log\`:"
    echo
    echo '```'
    LC_ALL=C awk '
        /^MXCORE-RUN: [^ ]+ (ok|FAILED)\r?$/ { inrun = 0; next }
        /^MXCORE-RUN: / { inrun = 1; next }
        /^MXCORE-TEST: / || /BUG: KCSAN/ { print; next }
        inrun && /^[a-z_]+: / && !/^test_[a-z_]+: ok\r?$/ { print }
    ' "$f" | sed -E 's/^\[ *[0-9.]+\] //' || true
    echo '```'
done
echo
