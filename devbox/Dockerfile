# mxcore-accel dev container: everything that needs kernel/QEMU build deps runs here.
FROM ubuntu:24.04@sha256:562111b88caa79c71391c0c4d3c2114a7d5c35915c20561fd893cb1e07929e6b

ENV DEBIAN_FRONTEND=noninteractive
RUN apt-get update && apt-get install -y --no-install-recommends \
        build-essential flex bison bc libelf-dev libssl-dev libglib2.0-dev libpixman-1-dev \
        meson ninja-build python3 python3-venv git curl ca-certificates cpio kmod busybox-static \
        dwarves pkg-config xz-utils zstd file procps rsync verilator \
    && rm -rf /var/lib/apt/lists/*
