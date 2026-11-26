#!/usr/bin/env bash
# No file of the repository names a path inside a user's home directory (/home/<user>/..., /Users/<user>/...):
# the repository is published, and such a path leaks the build host's user name. Write <portfolio>/... (the
# directory that holds this repository, docs/plan.md) or a repository-relative path instead.
# Not scanned: build outputs, fetched sources, core dumps (all in .gitignore), git's own files, and tool worktrees
# under hidden directories (.<tool>/worktrees, copies of this tree). The scan does not use git, so it also works in the devbox from a
# worktree, whose .git points outside the mount.
# Usage: scripts/test-no-host-paths.sh (part of make host-test)
set -euo pipefail
cd "$(dirname "$0")/.."
# A user name after /home/ or /Users/, then a '/', any other non-name character, or the end of the line.
PAT='/(home|Users)/[A-Za-z_][A-Za-z0-9_.-]*([^A-Za-z0-9_.-]|$)'

scan() {   # scan <dir>: print each offending line as ./file:line:text
    (cd "$1" && find . \( -path ./.git -o -path ./build -o -path ./out -o -path ./third_party \
        -o -path './.*/worktrees' -o -path ./.venv \) -prune -o -type f ! -name core ! -name 'core.*' -print0 |
        { xargs -0 -r grep -nHIE -- "$PAT" || true; })
}

fail=0
bad() { echo "FAIL $*"; fail=1; }

# Self-check: a home path is found in a tracked kind of file, not in build/, and prose like /home/... passes.
T="$(mktemp -d)"
trap 'rm -rf "$T"' EXIT
H=/home   # the fixtures are assembled at run time, so this file does not match itself
mkdir -p "$T/clean/docs" "$T/clean/build" "$T/clean/.tool/worktrees/a" "$T/dirty/docs" "$T/dirty2/.tool" \
    "$T/dirty3"
printf 'logs in <portfolio>/archive/; reviews grep for /home/... and `/home/`\n' > "$T/clean/docs/a.md"
printf 'a build log may say %s/someone/x/\n' "$H" > "$T/clean/build/log"
printf 'a worktree copy may say %s/someone/x/\n' "$H" > "$T/clean/.tool/worktrees/a/log"
printf 'archive %s/someone/Desktop/x/\n' "$H" > "$T/dirty/docs/a.md"
printf 'path = "%s/someone/x"\n' "$H" > "$T/dirty2/.tool/settings.toml"
printf 'cd %s/someone\n' "$H" > "$T/dirty3/run.sh"
[ -z "$(scan "$T/clean")" ] && echo "ok   clean" || bad "self-check: a clean tree was flagged: $(scan "$T/clean")"
[ -n "$(scan "$T/dirty")" ] && echo "ok   home-path" || bad "self-check: a path in a home directory was not found"
[ -n "$(scan "$T/dirty2")" ] && echo "ok   tool-settings" || bad "self-check: a path in a hidden tool directory's settings was not found"
[ -n "$(scan "$T/dirty3")" ] && echo "ok   home-at-end" || bad "self-check: a home directory at the end of a line was not found"

hits="$(scan .)"
if [ -n "$hits" ]; then
    bad "paths inside a home directory:"
    echo "$hits" | head -20
fi
if [ $fail = 0 ]; then echo "test-no-host-paths: PASS"; else echo "test-no-host-paths: FAIL"; exit 1; fi
