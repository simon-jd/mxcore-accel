#!/usr/bin/env bash
# Extract H1's vectors/*.vec at the commit pinned in scripts/pins.sh (H1_COMMIT) into build/h1/vectors/.
# Reads H1 (scripts/h1-path.sh) only through git (never its working tree). Prints the extracted file paths, one per line.
set -euo pipefail
cd "$(dirname "$0")/.."
# build/h1/commit names the commit of the last successful run only: a failed run must not leave an older one behind.
rm -f build/h1/commit
. scripts/pins.sh
H1="$(scripts/h1-path.sh)"
COMMIT="$H1_COMMIT"
OUT=build/h1/vectors
rm -rf "$OUT"
mkdir -p "$OUT"
n=0
while IFS= read -r f; do
    case "$f" in *.vec) ;; *) continue ;; esac
    git -C "$H1" show "$COMMIT:$f" > "$OUT/$(basename "$f")"
    echo "$OUT/$(basename "$f")"
    n=$((n + 1))
done < <(git -C "$H1" ls-tree --name-only "$COMMIT" vectors/)
[ "$n" -gt 0 ] || { echo "h1-vectors: no vectors/*.vec at H1 ${COMMIT:0:7}" >&2; exit 1; }
echo "$COMMIT" > build/h1/commit
