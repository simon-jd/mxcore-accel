#!/usr/bin/env bash
# Run every line of H1's vector files, at the H1 commit pinned in docs/versions.md, through mxdot_ref;
# require exact equality. H1's repository is read through git only (scripts/h1-vectors.sh).
set -euo pipefail
cd "$(dirname "$0")/.."
make -s build/host/mxdot_tool
mapfile -t vecs < <(scripts/h1-vectors.sh)
echo "check-ref-vs-h1: ${#vecs[@]} file(s), H1 commit $(cut -c1-7 build/h1/commit)"
build/host/mxdot_tool "${vecs[@]}"
