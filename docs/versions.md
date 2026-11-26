# Pinned versions

| Item | Version / pin | Where |
|---|---|---|
| Devbox base image | `ubuntu:24.04@sha256:562111b88caa79c71391c0c4d3c2114a7d5c35915c20561fd893cb1e07929e6b` | `devbox/Dockerfile` |
| Devbox image | `mxcore-accel-devbox:2`, built 2026-11-24, id `sha256:faf7ee232d0673baa6ffe746788a68d319a9f2ffa3f901738d3348c2b9d22066` (`:1` was the same without Verilator) (apt packages are not version-pinned; rebuild gives the archive's current versions) | `devbox/run.sh` |
| Devbox gcc | 13.3.0-6ubuntu2~24.04.1 | |
| QEMU | tag `v10.2.4`, commit `3e0bcba1ca7d6607ca49a988d165f052a3a53323` (pinned in `scripts/fetch-sources.sh` and checked on every fetch; git clone --depth 1 from https://gitlab.com/qemu-project/qemu.git); built in devbox, x86_64-softmmu; local changes = `patches/qemu/*.patch` applied with `git am` onto branch `mxcore-build` | `scripts/fetch-sources.sh`, `scripts/build-qemu.sh` |
| mxcore-accel PCI ID | `1234:11f7` (QEMU vendor; free in v10.2.4, see `docs/device.md`) | `patches/qemu/` |
| Linux | 7.3.6 (latest stable on 2026-11-24 per kernel.org releases.json), `linux-7.3.6.tar.xz` sha256 `8183d475a76a0faffa92d6cd500af421f589dfd0300a0f1060bb875e11d45723`, pinned in `scripts/fetch-sources.sh` and checked on every fetch, also from a local `MXCORE_SOURCES` cache; matched against `sha256sums.asc` from cdn.kernel.org (hash checked; the PGP signature on that file is not verified: no gpg/keyring in the devbox) | `scripts/fetch-sources.sh` |
| Guest kernel config | `x86_64_defconfig` + `guest/kconfig.fragment` (KASAN generic inline, PROVE_LOCKING, DEBUG_ATOMIC_SLEEP, KMEMLEAK, DYNAMIC_DEBUG); KCSAN flavour adds `guest/kconfig.kcsan`. `DRM_GEM_DMA_HELPER` and `DRM_SCHED` are hidden symbols, pulled in built-in via `DRM_PANEL_MIPI_DBI=y` (+`SPI=y`) and `DRM_ACCEL_AMDXDNA=y` | `scripts/build-kernel.sh` |
| Guest userspace | busybox-static from the devbox (Ubuntu 24.04 package) | `scripts/build-initramfs.sh` |
| Verilator | 5.020-1 (Ubuntu 24.04 package in the devbox) | `rtl-backend/build.sh` |
| H1 RTL | `rtl/mx_dot.sv` at H1 commit `3e73790a30adf94bfdec3f69e217c87a23f21d2c` ("h1: wrap-up for review", H1's state when H3 was pinned. H1 has moved on since: at H1 `0236f6b` on 2026-11-25, `git -C <H1> diff --stat 3e73790 0236f6b -- rtl/mx_dot.sv vectors/directed.vec vectors/random_s1.vec` is empty, and the newer vector files there are for other formats (e4m3/e5m2/fp32_add/tile), so the pin is still current for what H3 uses; mx_dot.sv as of "h1: ARCH=0 micro-architecture", which added ARCH=0 next to the ARCH=1 used here), taken with `git show` (H1's working tree is not used); built with `ARCH=1`; `vectors/*.vec` at the same commit | `rtl-backend/build.sh`, `scripts/h1-vectors.sh` |
