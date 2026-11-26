#!/usr/bin/env bash
# scripts/check-all.sh must print "check-all: PASS" last, and only once its final check (the bit-exact lines of the C
# and the RTL guest suite) has passed. Runs a copy of it in a stub tree under build/ in which every script it calls
# succeeds at once and the stub run-vm.sh writes the serial log. Usage: scripts/test-check-all.sh (part of make host-test)
set -euo pipefail
cd "$(dirname "$0")/.."
mkdir -p build
T="$(mktemp -d "$PWD/build/test-check-all.XXXXXX")"
trap 'rm -rf "$T"' EXIT
fail=0

stub_tree() {   # stub_tree <dir>: check-all.sh, and a stub that exits 0 for every other script it may call
    mkdir -p "$1/scripts" "$1/devbox" "$1/rtl-backend"
    cp scripts/check-all.sh "$1/scripts/"
    for f in scripts/*.sh devbox/run.sh rtl-backend/build.sh; do
        case "$f" in scripts/check-all.sh|scripts/run-vm.sh) continue ;; esac
        printf '#!/bin/sh\nexit 0\n' > "$1/$f"
    done
    # The guest suite: a PASS log, with a bit-exact line unless the backend (c or rtl) is listed in $NO_BITEXACT.
    cat > "$1/scripts/run-vm.sh" <<'EOF'
#!/bin/sh
mkdir -p out
case "$MXCORE_DEVICE" in *backend=rtl*) b=rtl ;; *) b=c ;; esac
case " $NO_BITEXACT " in
    *" $b "*) echo "MXCORE-TEST: PASS" > out/serial.log ;;
    *) printf 'small: 4x4x64 seq 1 bit-exact, backend %s\nMXCORE-TEST: PASS\n' "$b" > out/serial.log ;;
esac
EOF
    chmod +x "$1"/scripts/*.sh "$1/devbox/run.sh" "$1/rtl-backend/build.sh"
}

expect() {   # expect <pass|fail> <name> <backends without a bit-exact line>
    local want="$1" name="$2" rc=0
    stub_tree "$T/$name"
    NO_BITEXACT="$3" "$T/$name/scripts/check-all.sh" > "$T/$name.out" 2>&1 || rc=$?
    if [ "$want" = pass ] && { [ $rc -ne 0 ] || [ "$(tail -n1 "$T/$name.out")" != "check-all: PASS" ]; }; then
        echo "FAIL $name: want exit 0 with 'check-all: PASS' last, got exit $rc:"; tail -n 4 "$T/$name.out" | sed 's/^/    /'
        fail=1
    elif [ "$want" = fail ] && { [ $rc -eq 0 ] || grep -q '^check-all: PASS' "$T/$name.out"; }; then
        echo "FAIL $name: want a failure without 'check-all: PASS', got exit $rc:"; tail -n 4 "$T/$name.out" | sed 's/^/    /'
        fail=1
    else
        echo "ok   $name"
    fi
}

expect pass all-bit-exact ''
expect fail no-rtl-bit-exact 'rtl'
expect fail no-bit-exact 'c rtl'
if [ $fail = 0 ]; then echo "test-check-all: PASS"; else echo "test-check-all: FAIL"; exit 1; fi
