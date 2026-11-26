#!/usr/bin/env bash
# Run a command inside the mxcore-accel dev container (builds the image if missing).
# Usage: devbox/run.sh <cmd...>
# The checkout is mounted at its own absolute path (so it works from any location, including a git worktree),
# and H1's repository (scripts/h1-path.sh) read-only at its own path when it exists.
# Environment: every MXCORE_* variable of the caller is passed in as it is (-e NAME), except
#   MXCORE_IN_DEVBOX (set to 1 here), MXCORE_H1 (set here to scripts/h1-path.sh's answer, which honours the caller's)
#   and MXCORE_DEVBOX_*, the settings of this script: MXCORE_DEVBOX_IMAGE (image name) and MXCORE_DEVBOX_ARGS (extra
#   docker run flags, split on spaces).
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
PROJ="$(dirname "$HERE")"
IMAGE="${MXCORE_DEVBOX_IMAGE:-mxcore-accel-devbox:2}"

if ! docker image inspect "$IMAGE" >/dev/null 2>&1; then
    docker build -t "$IMAGE" "$HERE" >&2
fi

KVM_GID="$(getent group kvm | cut -d: -f3 || true)"
[ -n "$KVM_GID" ] || KVM_GID="$(stat -c %g /dev/kvm)"

H1="$("$PROJ/scripts/h1-path.sh")"
H1_MOUNT=()
[ -d "$H1" ] && H1_MOUNT=(-v "$H1:$H1:ro")

ENV_FWD=()
for name in $(compgen -e); do
    case "$name" in
        MXCORE_IN_DEVBOX|MXCORE_H1|MXCORE_DEVBOX_*) ;;
        MXCORE_*) ENV_FWD+=(-e "$name") ;;
    esac
done

mkdir -p "$PROJ/build/home"
TTY=()
[ -t 0 ] && [ -t 1 ] && TTY=(-it)

exec docker run --rm "${TTY[@]}" --device /dev/kvm \
    -v "$PROJ:$PROJ" "${H1_MOUNT[@]}" -w "$PROJ" \
    -u "$(id -u):$(id -g)" --group-add "$KVM_GID" \
    -e HOME="$PROJ/build/home" -e MXCORE_IN_DEVBOX=1 -e MXCORE_H1="$H1" "${ENV_FWD[@]}" \
    ${MXCORE_DEVBOX_ARGS:-} \
    "$IMAGE" "$@"
