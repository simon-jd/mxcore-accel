#!/usr/bin/env bash
# Run a command inside the mxcore-accel dev container (builds the image if missing).
# Usage: devbox/run.sh <cmd...>
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
PROJ="$(dirname "$HERE")"
ROOT="$(dirname "$PROJ")"            # ~/Desktop/hw-portfolio
IMAGE="${MXCORE_DEVBOX_IMAGE:-mxcore-accel-devbox:2}"

if ! docker image inspect "$IMAGE" >/dev/null 2>&1; then
    docker build -t "$IMAGE" "$HERE" >&2
fi

KVM_GID="$(getent group kvm | cut -d: -f3 || true)"
[ -n "$KVM_GID" ] || KVM_GID="$(stat -c %g /dev/kvm)"

mkdir -p "$PROJ/build/home"
TTY=()
[ -t 0 ] && [ -t 1 ] && TTY=(-it)

exec docker run --rm "${TTY[@]}" --device /dev/kvm \
    -v "$ROOT":/work -w /work/mxcore-accel \
    -u "$(id -u):$(id -g)" --group-add "$KVM_GID" \
    -e HOME=/work/mxcore-accel/build/home -e MXCORE_IN_DEVBOX=1 \
    ${MXCORE_DEVBOX_ARGS:-} \
    "$IMAGE" "$@"
