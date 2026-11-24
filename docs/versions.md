# Pinned versions

| Item | Version / pin | Where |
|---|---|---|
| Devbox base image | `ubuntu:24.04@sha256:562111b88caa79c71391c0c4d3c2114a7d5c35915c20561fd893cb1e07929e6b` | `devbox/Dockerfile` |
| Devbox image | `mxcore-accel-devbox:1`, built 2026-11-24, id `sha256:7e7f2605cf81b592eb38f1ec09c795510ad656142c0eaea4d08e08d5333227a3` (apt packages are not version-pinned; rebuild gives the archive's current versions) | `devbox/run.sh` |
| Devbox gcc | 13.3.0-6ubuntu2~24.04.1 | |
| QEMU | tag `v10.2.4`, commit `3e0bcba1ca7d6607ca49a988d165f052a3a53323` (git clone --depth 1 from https://gitlab.com/qemu-project/qemu.git); built in devbox, x86_64-softmmu; local changes = `patches/qemu/*.patch` applied with `git am` onto branch `mxcore-build` | `scripts/fetch-sources.sh`, `scripts/build-qemu.sh` |
| mxcore-accel PCI ID | `1234:11f7` (QEMU vendor; free in v10.2.4, see `docs/device.md`) | `patches/qemu/` |
| Linux | 7.3.6 (latest stable on 2026-11-24 per kernel.org releases.json), `linux-7.3.6.tar.xz` sha256 `8183d475a76a0faffa92d6cd500af421f589dfd0300a0f1060bb875e11d45723`, matched against `sha256sums.asc` from cdn.kernel.org (hash checked; the PGP signature on that file is not verified: no gpg/keyring in the devbox) | `scripts/fetch-sources.sh` |
| Guest kernel config | `x86_64_defconfig` + `guest/kconfig.fragment` (KASAN generic inline, PROVE_LOCKING, DEBUG_ATOMIC_SLEEP, KMEMLEAK, DYNAMIC_DEBUG); KCSAN flavour adds `guest/kconfig.kcsan`. `DRM_GEM_DMA_HELPER` and `DRM_SCHED` are hidden symbols, pulled in built-in via `DRM_PANEL_MIPI_DBI=y` (+`SPI=y`) and `DRM_ACCEL_AMDXDNA=y` | `scripts/build-kernel.sh` |
| Guest userspace | busybox-static from the devbox (Ubuntu 24.04 package) | `scripts/build-initramfs.sh` |
