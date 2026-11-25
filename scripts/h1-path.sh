#!/usr/bin/env bash
# Print the absolute path of H1's repository (mxcore), which is only ever read through git.
# $MXCORE_H1 if set; otherwise `mxcore` next to the main checkout of this repository (for a git worktree that is
# the checkout the worktree belongs to, not the worktree's own parent directory).
set -euo pipefail
if [ -n "${MXCORE_H1:-}" ]; then echo "$MXCORE_H1"; exit 0; fi
cd "$(dirname "$0")/.."
common="$(git rev-parse --path-format=absolute --git-common-dir 2>/dev/null || true)"
if [ -n "$common" ]; then
    main="$(dirname "$common")"
else
    main="$PWD"
fi
echo "$(dirname "$main")/mxcore"
