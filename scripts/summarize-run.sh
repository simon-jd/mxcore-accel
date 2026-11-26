#!/usr/bin/env bash
# Print the result lines of one scripts/check-all.sh run as Markdown, for docs/results/runs.md.
# out/ is git-ignored, so the logs the docs cite live only on the machine that ran them; this keeps their numbers.
# Usage: scripts/summarize-run.sh <step log dir (out/check)> <serial log dir (out)> <summary log (check-all stdout)> <title>
# Each out/check block is labeled with the log it came from. Per-case qtest lines keep their case
# names (ok N /path). Per-case FAIL lines are kept too: unnumbered "not ok /path - ...", "Bail out!",
# ": FAIL", and a line that starts with "FAIL " or "FAIL:". Also kept: "test-" and "check-" verdicts
# (the name may contain digits) and "skip <name>:". The summary still keeps the overall check-all: line.
set -euo pipefail
CHECK="$1"; OUT="$2"; SUMMARY="$3"; TITLE="$4"
# Result lines from one step log. "ok N" is a qtest case (the rest of the line is its name).
# "not ok" is a per-case failure with or without a number. Host-test noise ("ok   clean") does not match.
RESULT_RE='^(PASS: |FAIL[: ]|checked |rtl: |(test|check)-[a-z0-9-]+: |skip [a-z0-9-]+: |ok [0-9]|not ok |Bail out!)|: FAIL($|[[:space:]:])'

echo "## $TITLE"
echo
echo '```'
grep -h -E '^[a-z0-9-]+ +(ok|FAIL)|^check-all: ' "$SUMMARY" || true
echo '```'
echo
echo '```'
first=1
for f in "$CHECK"/*.log; do
    [ -f "$f" ] || continue
    block="$(grep -E "$RESULT_RE" "$f" || true)"
    [ -n "$block" ] || continue
    if [ "$first" = 0 ]; then echo; fi
    first=0
    echo "$(basename "$f"):"
    printf '%s\n' "$block"
done
echo '```'
# Serial logs: the result lines a test printed while it ran, i.e. the "<name>: ..." lines between
# "MXCORE-RUN: <wrapper>" and "MXCORE-RUN: <wrapper> ok|FAILED", except a wrapper's own "test_<x>: ok", which
# repeats the marker. A per-case ": FAIL" line is kept even when a kernel timestamp precedes it (the timestamp
# is stripped below). Plus the MXCORE-TEST verdict and any KCSAN report header, wherever they are. The serial
# console ends lines with CR LF; lines are printed as they are.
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
        inrun && /: FAIL/ { print; next }
        inrun && /^[a-z_]+: / && !/^test_[a-z_]+: ok\r?$/ { print }
    ' "$f" | sed -E 's/^\[ *[0-9.]+\] //' || true
    echo '```'
done
echo
