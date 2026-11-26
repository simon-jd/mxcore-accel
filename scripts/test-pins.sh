#!/usr/bin/env bash
# The build reads its pins only from scripts/pins.sh; docs/versions.md is for people and must quote every value there.
# Also checks that pins.sh is plain NAME=value lines and pins every name the scripts use.
# Usage: scripts/test-pins.sh (part of make host-test)
set -euo pipefail
cd "$(dirname "$0")/.."
fail=0
re='^([A-Z][A-Z0-9_]*)=([A-Za-z0-9._-]+)$'
while IFS= read -r line; do
    case "$line" in ''|'#'*) continue ;; esac
    if ! [[ "$line" =~ $re ]]; then
        echo "FAIL scripts/pins.sh: not a plain NAME=value line: $line"; fail=1; continue
    fi
    name="${BASH_REMATCH[1]}" value="${BASH_REMATCH[2]}"
    if grep -qwF -- "$value" docs/versions.md; then
        echo "ok   $name $value"
    else
        echo "FAIL $name: docs/versions.md does not quote $value"; fail=1
    fi
done < scripts/pins.sh
for name in QEMU_TAG QEMU_COMMIT LINUX_VER LINUX_SHA256 H1_COMMIT; do
    grep -q "^$name=" scripts/pins.sh || { echo "FAIL $name: not pinned in scripts/pins.sh"; fail=1; }
done
if [ $fail = 0 ]; then echo "test-pins: PASS"; else echo "test-pins: FAIL"; exit 1; fi
