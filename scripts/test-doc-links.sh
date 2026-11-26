#!/usr/bin/env bash
# Every file a published doc points to (markdown links and `path.md` references) must exist inside this
# repository, so the repo stands on its own. Usage: scripts/test-doc-links.sh (part of make host-test)
set -euo pipefail
cd "$(dirname "$0")/.."
root="$(pwd -P)"
fail=0
for doc in README.md docs/versions.md docs/results/*.md; do
    dir="$(dirname "$doc")"
    # [text](target) links, and `something.md` paths in backticks.
    { grep -oE '\]\([^)#]+' "$doc" | sed 's/^](//' || true
      grep -oE '`[^` ]+\.md`' "$doc" | tr -d '`' || true; } | sort -u |
    while read -r t; do
        case "$t" in http://*|https://*|mailto:*) continue ;; esac
        p="$dir/$t"
        [ -e "$p" ] || p="$t"      # backticked paths are often written from the repo root
        if [ ! -e "$p" ]; then echo "FAIL $doc: $t does not exist"; exit 1; fi
        case "$(cd "$(dirname "$p")" && pwd -P)/" in
            "$root"/*) ;;
            *) echo "FAIL $doc: $t is outside the repository"; exit 1 ;;
        esac
    done || fail=1
done
if [ $fail = 0 ]; then echo "test-doc-links: PASS"; else echo "test-doc-links: FAIL"; exit 1; fi
