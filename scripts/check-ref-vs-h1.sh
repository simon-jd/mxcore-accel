#!/usr/bin/env bash
# Run every line of H1's vector files, at the H1 commit pinned in docs/versions.md, through mxdot_ref;
# require exact equality. H1's repository is read through git only (scripts/h1-vectors.sh).
# Runs in the devbox like every other step (devbox/run.sh mounts H1 read-only).
set -euo pipefail
cd "$(dirname "$0")/.."
if [ -z "${MXCORE_IN_DEVBOX:-}" ]; then exec devbox/run.sh scripts/check-ref-vs-h1.sh "$@"; fi
make -s build/host/mxdot_tool
# A plain assignment, so that set -e stops here when h1-vectors.sh fails.
list="$(scripts/h1-vectors.sh)"
mapfile -t vecs <<< "$list"
echo "check-ref-vs-h1: ${#vecs[@]} file(s), H1 commit $(cut -c1-7 build/h1/commit)"
build/host/mxdot_tool "${vecs[@]}"
