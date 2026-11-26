#!/usr/bin/env bash
# The guest test registry agrees with itself: the tests/guest/test_*.sh wrappers are exactly the tests that
# tests/guest/list names (what /tests/run-all.sh runs), and every "mxgemm_test <test>" a wrapper runs is a test
# in the tests[] table of tests/guest/mxgemm_test.c, which has no test that no wrapper runs.
# Usage: scripts/test-guest-list.sh (part of make host-test)
set -euo pipefail
cd "$(dirname "$0")/.."
G=tests/guest
C="$G/mxgemm_test.c"
T="$(mktemp -d)"
trap 'rm -rf "$T"' EXIT
fail=0
bad() { echo "FAIL $*"; fail=1; }

# Wrappers vs list. run-all.sh drops the lines that start with '#' and word-splits the rest; so do we.
find "$G" -maxdepth 1 -name 'test_*.sh' -printf '%f\n' | sort > "$T/wrappers"
{ grep -v '^#' "$G/list" || true; } | tr -s ' \t' '\n\n' | sed '/^$/d' | sort > "$T/list"
sort -u "$T/list" > "$T/list.uniq"
[ -s "$T/wrappers" ] || bad "no $G/test_*.sh wrappers"
[ -s "$T/list" ] || bad "$G/list names no test"
for t in $(uniq -d "$T/list"); do bad "$G/list names $t twice"; done
for t in $(comm -23 "$T/wrappers" "$T/list.uniq"); do bad "$G/$t is not in $G/list"; done
for t in $(comm -13 "$T/wrappers" "$T/list.uniq"); do bad "$G/list names $t, which does not exist"; done
for t in $(cat "$T/wrappers"); do
    [ -x "$G/$t" ] || bad "$G/$t is not executable (run-all.sh executes it)"
done

# The tests[] table: the first string of every '{ "name", ...' entry from "tests[] = {" to the closing "};".
{ sed -n '/tests\[\][[:space:]]*=[[:space:]]*{/,/^};/p' "$C" | grep -oE '\{[[:space:]]*"[a-z0-9_]+"' || true; } |
    tr -dc 'a-z0-9_\n' | sort > "$T/table"
sort -u "$T/table" > "$T/table.uniq"
[ -s "$T/table" ] || bad "no tests found in the tests[] table of $C"
for t in $(uniq -d "$T/table"); do bad "$C: test $t is in tests[] twice"; done

# The tests the wrappers run: every non-comment line that mentions mxgemm_test must name one.
for w in $(cat "$T/wrappers"); do
    while IFS= read -r line; do
        [[ "$line" =~ ^[[:space:]]*# ]] && continue
        names="$({ grep -oE 'mxgemm_test[[:space:]]+[a-z0-9_]+' <<< "$line" || true; } | awk '{ print $2 }')"
        [ -n "$names" ] || bad "$G/$w: cannot tell which mxgemm_test test this line runs: $line"
        for name in $names; do
            grep -qx "$name" "$T/table.uniq" || bad "$G/$w runs mxgemm_test $name, which is not in the tests[] table"
            echo "$name" >> "$T/used"
        done
    done < <(grep 'mxgemm_test' "$G/$w" || true)
done
touch "$T/used"
sort -u "$T/used" -o "$T/used"
for t in $(comm -23 "$T/table.uniq" "$T/used"); do bad "$C: test $t is run by no wrapper"; done

if [ $fail = 0 ]; then echo "test-guest-list: PASS"; else echo "test-guest-list: FAIL"; exit 1; fi
