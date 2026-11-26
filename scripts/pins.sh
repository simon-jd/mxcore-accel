# shellcheck shell=bash
# Pinned upstream inputs: the only place the build reads them from. Sourced (". scripts/pins.sh" from the top of the
# checkout) by scripts/fetch-sources.sh, build-qemu.sh, export-qemu-patches.sh, h1-vectors.sh and rtl-backend/build.sh.
# One NAME=value per line, no expansions: docs/versions.md quotes every value (scripts/test-pins.sh checks it).
QEMU_TAG=v10.2.4
QEMU_COMMIT=3e0bcba1ca7d6607ca49a988d165f052a3a53323
LINUX_VER=7.3.6
LINUX_SHA256=8183d475a76a0faffa92d6cd500af421f589dfd0300a0f1060bb875e11d45723
H1_COMMIT=3e73790a30adf94bfdec3f69e217c87a23f21d2c
