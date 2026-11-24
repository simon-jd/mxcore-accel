#!/usr/bin/env bash
# Run every line of H1's vector files (../mxcore/vectors/*.vec, read-only) through mxdot_ref; require exact equality.
set -euo pipefail
cd "$(dirname "$0")/.."
make -s build/host/mxdot_tool
shopt -s nullglob
vecs=(../mxcore/vectors/*.vec)
if [ ${#vecs[@]} -eq 0 ]; then
    echo "check-ref-vs-h1: no H1 vectors yet (../mxcore/vectors/*.vec); checked 0"
    exit 0
fi
echo "check-ref-vs-h1: ${#vecs[@]} file(s), H1 commit $(git -C ../mxcore rev-parse --short HEAD 2>/dev/null || echo unknown)"
build/host/mxdot_tool "${vecs[@]}"
