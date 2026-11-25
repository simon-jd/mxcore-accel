#!/usr/bin/env bash
# Check that the devbox steps work from a checkout that is not at the original location:
# make a git worktree of HEAD under build/reloc-wt, run `make host-test rtl-test` there (both go through the devbox
# and H1's repository), then remove the worktree. Usage: scripts/test-relocatable.sh
set -euo pipefail
cd "$(dirname "$0")/.."
WT=build/reloc-wt
LOG=out/reloc-wt.log
mkdir -p out
git worktree remove --force "$WT" 2>/dev/null || rm -rf "$WT"
git worktree prune
git worktree add -q --detach "$WT" HEAD
rc=0
make -C "$WT" host-test rtl-test > "$LOG" 2>&1 || rc=$?
# Nothing the devbox writes may end up outside the worktree's own build/ (or be owned by another user).
stray="$(find build -maxdepth 2 -not -user "$(id -u)" -print -quit)"
git worktree remove --force "$WT" || { rm -rf "$WT"; git worktree prune; }
if [ $rc -ne 0 ]; then
    echo "test-relocatable: FAIL (make exit $rc), see $LOG"; tail -n 5 "$LOG"; exit 1
fi
if [ -n "$stray" ]; then
    echo "test-relocatable: FAIL, file not owned by $(id -un): $stray"; exit 1
fi
grep -q 'checked .* mismatches 0' "$LOG" || { echo "test-relocatable: FAIL, no RTL check line in $LOG"; exit 1; }
echo "test-relocatable: PASS ($(grep -o 'checked [0-9]* mismatches 0' "$LOG" | tail -n1))"
