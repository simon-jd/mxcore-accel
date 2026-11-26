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
for s in c-kasan c-kcsan rtl-kasan; do
    f="$OUT/serial-$s.log"
    [ -f "$f" ] || continue
    echo
    echo "Serial \`serial-$s.log\`:"
    echo
    echo '```'
    grep -a -E '^(probe|small|max|multi|bad|close_queued|wait_timeout|lost_irq|reset_waiting|stall_inflight|pause_at_timeout|kill_inflight|stress): |^MXCORE-TEST: |BUG: KCSAN' "$f" |
        sed -E 's/^\[ *[0-9.]+\] //' || true
    echo '```'
done
echo
