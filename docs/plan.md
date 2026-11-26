# H3 MXCore Accelerator (QEMU device + Linux accel driver) Implementation Plan

> Steps use checkbox (`- [ ]`) syntax; tick them in this file as you go and commit the ticks with the work. Tests come
> before the code they check.

**Goal:** A PCIe device `mxcore-accel` in QEMU that executes MXFP4 matrix multiplies through a swappable `mx_dot`
backend (C reference now, H1's Verilated RTL later), and an out-of-tree Linux DRM accel driver for it with GEM
buffers, submit/wait ioctls, interrupts, DRM-scheduler timeouts, device reset and crash cleanup, all tested inside a
KVM guest.

**Architecture:** Everything that needs kernel or QEMU build dependencies runs in a Docker dev container
(`devbox/`, with `/dev/kvm` passed through), because the host lacks them and the build user has no sudo. QEMU and Linux are
pinned upstream releases; our QEMU changes are kept as patches. The device does DMA and interrupts in C and asks a
backend for each block dot product; the driver uses the DRM accel core, GEM DMA helpers and `drm_sched`.

**Tech Stack:** C (QEMU device, kernel module, guest tests), QEMU stable 10.2.x, Linux latest stable 7.x from
kernel.org, DRM accel / GEM DMA / drm_sched, KASAN + lockdep (+ one KCSAN run), QEMU qtest, Python 3.12 via `uv`
for host scripts, Docker.

`<portfolio>` is the directory that holds this repository and H1's `mxcore` (see `scripts/h1-path.sh`). Since the
independent review (I4), `devbox/run.sh` mounts the checkout at its own path instead of `<portfolio>` at `/work`.

**Spec:** `<portfolio>/docs/design.md` (H3 section) and `<portfolio>/contracts/mx_dot.md`
(binding for the arithmetic and `mxdot_ref`). Read both before Task 1.

## Global Constraints

- Repository: `<portfolio>/mxcore-accel` (new git repo, branch `main`). Never write outside it.
  `<portfolio>/mxcore` belongs to the H1 project, developed at the same time: read-only for you, and only in
  Tasks 3 and 8.
- No sudo; builds and VMs run through `devbox/run.sh`. Pin and record every version, tag, tarball hash and image
  digest in `docs/versions.md`. Third-party trees live in `third_party/` (git-ignored); our QEMU changes are committed
  as `patches/qemu/*.patch` (`git format-patch` against the pinned tag) and applied by `scripts/build-qemu.sh`.
- PCI IDs: vendor `0x1234`, device `0x11f7` (check that QEMU's tree does not use `0x11f7`; if it does, pick a free one
  and record it).
- The device and driver interfaces below are fixed for this run; change them only together with this plan.
- Every number in `docs/results/` states the command, versions and git commit.
- Commit after each task with `h3: <task>`; no trailer lines in commits.
- Keep `STATUS.md` current: first line `STATE: RUNNING|WAITING-H1|DONE|BLOCKED`, then the current task and a one-line
  note. `WAITING-H1` only at Task 8's gate.

## Device interface (BAR0, 4 KiB, little endian)

These interface tables are the plan of record. The current interface is `docs/device.md` (registers, descriptor,
behaviour) and `include/uapi/drm/mxcore_accel.h` (ioctls, structs, status values). Task 8 added the PROGRESS
register and ERROR_CODE 5 below.

| Offset | Name | Access | Meaning |
|---|---|---|---|
| 0x000 | ID | RO | `0x4D584331` ("MXC1") |
| 0x004 | VERSION | RO | `0x00010000` |
| 0x008 | CTRL | RW | bit0 ENABLE; bit1 RESET (write 1: drop queued work, clear ring state, self-clears) |
| 0x00C | STATUS | RO | bit0 BUSY; bit1 ERROR |
| 0x010 | IRQ_STATUS | RW1C | bit0 DONE; bit1 ERROR |
| 0x014 | IRQ_MASK | RW | same bits; 1 = enabled |
| 0x018/0x01C | RING_BASE_LO/HI | RW | guest-physical base of the descriptor ring (64-byte aligned) |
| 0x020 | RING_SIZE | RW | entries, power of two, 2..256 |
| 0x024 | RING_TAIL | RW | doorbell: index after the last valid descriptor |
| 0x028 | RING_HEAD | RO | index of the next descriptor the device will read |
| 0x02C | COMPLETED_SEQ_LO | RO | `seq` of the last finished descriptor (low 32 bits) |
| 0x030 | COMPLETED_SEQ_HI | RO | high 32 bits |
| 0x034 | ERROR_CODE | RO | 0 none; 1 bad size; 2 DMA fault; 3 reserved; 4 ring misconfigured; 5 backend failure (added in Task 8) |
| 0x038 | BACKEND | RO | 0 C reference; 1 RTL |
| 0x03C | PROGRESS | RO | count (mod 2^32) of block dot products computed (added in Task 8) |

Descriptor (64 bytes): `u64 a_addr, u64 b_addr, u64 c_addr, u32 m, u32 n, u32 k, u32 flags, u64 seq, u8 rsvd[16]`.
- A: M rows × (K/32) blocks; B: N columns × (K/32) blocks; each block is a 32-byte slot (16 bytes of elements in the
  contract's C layout, 1 byte scale, 15 bytes zero). C: row-major M × N `float` bit patterns.
- C[i][j] = FP32 sum over the K/32 block results of row i of A and column j of B, added in increasing block order with
  binary32 round-to-nearest-even after each addition (starting from +0.0).
- Limits: 1 ≤ M, N ≤ 256; 32 ≤ K ≤ 4096, K % 32 == 0. Violations → ERROR_CODE 1, IRQ ERROR, no writes to C.
- One MSI-X vector; DONE raised per descriptor completed while IRQ_MASK.DONE is set.
- Fault hooks (QOM properties, set with `qom-set` over QMP, for tests only): `x-fault-delay-ms` (delay each
  completion), `x-fault-drop-irq` (complete without raising the interrupt), `x-fault-stall` (stop processing until
  cleared or reset).

## Driver interface (`include/uapi/drm/mxcore_accel.h`)

Plan of record; the header itself is the current definition.

`DRM_COMMAND_BASE + n`, all structs naturally aligned with explicit padding:
- `0 MXCORE_BO_CREATE { u64 size; u32 handle (out); u32 pad; }` — DMA-contiguous buffer (GEM DMA helpers)
- `1 MXCORE_BO_MMAP_OFFSET { u32 handle; u32 pad; u64 offset (out); }`
- `2 MXCORE_SUBMIT { u32 a_handle, b_handle, c_handle, pad; u64 a_offset, b_offset, c_offset; u32 m, n, k, flags; u64 seq (out); }`
- `3 MXCORE_WAIT { u64 seq; s64 timeout_ns; s32 status (out: 0 ok, -ETIMEDOUT, -EIO); u32 pad; }`

Device node: `/dev/accel/accel<N>` via `DRIVER_COMPUTE_ACCEL`.

## Review Focus

1. A process is killed with jobs in flight → its BOs are freed only after their jobs finish or are cancelled; no
   leak, no KASAN report; other processes unaffected (Task 7 `test_kill_inflight`).
2. Device reset while another process waits → the waiter gets `-EIO` or completes, never hangs (Task 7
   `test_reset_while_waiting`).
3. Bad sizes (K % 32 ≠ 0, M = 0, M > 256, offsets past the BO) → `-EINVAL` at submit, device never DMAs outside the
   BO (Task 6 `test_bad_sizes`; Task 4 qtest `test_bad_descriptor`).
4. A BO closed by userspace while its job is queued → job still completes safely (Task 6 `test_close_bo_queued`).
5. A lost interrupt → the scheduler timeout recovers and later jobs work (Task 7 `test_lost_irq`).

---

### Task 1: Repository and dev container (phase 0)

**Files:** Create `README.md` (placeholder), `.gitignore` (`third_party/`, `build/`, `.venv/`, `out/`), `STATUS.md`,
`docs/versions.md`, `devbox/Dockerfile`, `devbox/run.sh`.

- [x] `devbox/Dockerfile`: `ubuntu:24.04` pinned by digest; packages: build-essential, flex, bison, bc, libelf-dev,
  libssl-dev, libglib2.0-dev, libpixman-1-dev, meson, ninja-build, python3-venv, git, curl, cpio, kmod, busybox-static,
  dwarves, pkg-config, xz-utils, zstd.
- [x] `devbox/run.sh <cmd...>`: `docker run --rm --device /dev/kvm -v <portfolio>:/work -w
  /work/mxcore-accel -u "$(id -u):$(id -g)" --group-add "$(getent group kvm | cut -d: -f3)" <image> "$@"`; builds the
  image if missing.
- [x] Verify: `devbox/run.sh gcc --version`; `devbox/run.sh test -w /dev/kvm`. Commit.

### Task 2: Pinned QEMU, Linux and a guest that boots (phase 0)

**Files:** Create `scripts/fetch-sources.sh`, `scripts/build-qemu.sh`, `scripts/build-kernel.sh`,
`scripts/build-initramfs.sh`, `scripts/run-vm.sh`, `guest/kconfig.fragment`, `guest/kconfig.kcsan`, `guest/init`.

- [x] Fetch: QEMU latest 10.2.x tag (git clone --depth 1); Linux latest stable 7.x tarball from cdn.kernel.org with
  its sha256 checked against `sha256sums.asc`. Record both.
- [x] Kernel config: `x86_64_defconfig` + fragment: DRM, DRM_ACCEL, DRM_GEM_DMA_HELPER, DRM_SCHED, PCI_MSI, MODULES,
  DEBUG_KERNEL, KASAN (generic), PROVE_LOCKING, DEBUG_ATOMIC_SLEEP, KMEMLEAK, DYNAMIC_DEBUG; the KCSAN fragment
  replaces KASAN with KCSAN.
- [x] Initramfs: busybox, `/init` that mounts proc/sys/dev/debugfs, runs `/tests/run-all.sh`, prints exactly
  `MXCORE-TEST: PASS` or `MXCORE-TEST: FAIL <name>` and powers off.
- [x] `scripts/run-vm.sh [--qemu-args ...]`: q35, `-accel kvm`, 2 vCPUs, 2 GiB, serial to `out/serial.log`, QMP on
  `out/qmp.sock`, timeout 300 s; exit 0 only when the serial log has `MXCORE-TEST: PASS`.
- [x] Verify with an empty test list: boots and passes. Commit.

### Task 3: C reference `mxdot_ref` (phase 0)

**Files:** Create `qemu-device/mxdot_ref.c`, `qemu-device/mxdot_ref.h`, `tests/host/test_mxdot_ref.c`,
`scripts/check-ref-vs-h1.sh`, `Makefile` target `make host-test`.

**Interfaces (Produces):** `uint32_t mxdot_ref(const uint8_t a[16], uint8_t a_scale, const uint8_t b[16],
uint8_t b_scale);` exactly per the contract; `uint32_t fp32_add_rne(uint32_t x, uint32_t y);` for the K-order sum.

- [x] Tests first (`make host-test`): the contract's cases computed by hand: S=5 with scales 127/127 → `0x3FA00000`;
  NaN scale on A, on B → `0x7FC00000`; cancellation → `0x00000000`; all code 7 with scales 0xFE/0xFE → `0x7F800000`
  and negated → `0xFF800000`; a subnormal tie in each direction; a round-to-signed-zero case; `fp32_add_rne` on
  normal, subnormal and Inf inputs.
- [x] Implement with integer arithmetic only (no host float).
- [x] `scripts/check-ref-vs-h1.sh`: if `../mxcore/vectors/*.vec` exist, run every line through `mxdot_ref` and
  require exact equality; print the count checked. Not a gate yet. Commit.

### Task 4: QEMU device with the C backend (phase 0)

**Files:** Create in `patches/qemu/`: `hw/misc/mxcore_accel.c`, `hw/misc/mxcore_accel_backend.h`, Kconfig
`MXCORE_ACCEL` (default y with PCI), meson entry, and `tests/qtest/mxcore-accel-test.c` + meson entry; `docs/device.md`.

**Interfaces:** `typedef struct MxBackend { const char *name; uint32_t (*dot)(void *opaque, const uint8_t a[16],
uint8_t sa, const uint8_t b[16], uint8_t sb); void *opaque; } MxBackend;` Device property `backend=c|rtl`
(default `c`; `rtl` arrives in Task 8).

- [x] qtests first: `test_ids_and_defaults` (vendor/device, ID, VERSION, BACKEND=0, IRQ_MASK=0);
  `test_single_gemm` (M=N=2, K=64 in guest memory; C equals values computed with `mxdot_ref` + `fp32_add_rne`);
  `test_ring_wraparound` (RING_SIZE=4, 10 descriptors); `test_bad_descriptor` (K=48 → ERROR_CODE 1, C untouched);
  `test_reset_clears` (stall, queue 3, RESET → HEAD=TAIL=0, no writes after reset); `test_fault_hooks`.
- [x] Implement: MMIO handlers; ring processing in a bottom half; work per descriptor scheduled on the virtual clock
  (cost ∝ M·N·K/32) so the guest sees asynchrony; `pci_dma_read/write`; MSI-X; QOM fault properties.
- [x] `scripts/build-qemu.sh` applies the patches and builds `qemu-system-x86_64` + qtests in the devbox; all qtests
  pass. `docs/device.md` copies the interface tables above. Commit. **Phase 0 done.**

### Task 5: Driver probe, interrupts and device node (phase 1)

**Files:** Create `driver/mxcore_drv.c`, `driver/mxcore_hw.h` (register offsets from this plan), `driver/Kbuild`,
`driver/Makefile` (out-of-tree against `third_party/linux` build dir), `tests/guest/test_probe.sh`.

- [x] Guest test first: module loads; `/dev/accel/accel0` exists; debugfs file `mxcore/regs` shows ID `0x4d584331`;
  unload is clean (no KASAN/lockdep splat in `out/serial.log` — `run-vm.sh` fails on any `BUG:`, `KASAN:`,
  `WARNING:` or `possible recursive locking`).
- [x] Implement probe/remove, BAR map, MSI-X with a threaded handler that reads/clears IRQ_STATUS, ring allocation
  (coherent DMA), `drm_dev` with `DRIVER_COMPUTE_ACCEL`. Commit.

### Task 6: GEM buffers, submit and wait (phase 1)

**Files:** Create `include/uapi/drm/mxcore_accel.h`, `driver/mxcore_gem.c`, `driver/mxcore_job.c`,
`tests/guest/mxgemm_test.c`, `scripts/gen-gemm-case.py` (uses `mxdot_ref` via a small shared library), test data under
`out/cases/`.

- [x] Guest tests first: `test_gemm_small` (M=N=4, K=64) and `test_gemm_max` (256×256×4096) bit-exact against
  host-generated expected C; `test_multi_process` (4 processes × 16 submits each, all correct, all seqs completed);
  `test_bad_sizes` (each invalid case → `-EINVAL`, no device activity); `test_close_bo_queued` (submit, close all handles
  before WAIT, job completes, no KASAN, memory freed after completion — check with `kmemleak`); `test_wait_timeout`
  (WAIT on a stalled device with 10 ms → `-ETIMEDOUT`, device then recovers after clearing the stall).
- [x] Implement ioctls per the uapi above with GEM DMA helpers, per-file BO tables, job objects that hold BO
  references until completion, a completion path from the IRQ handler that signals per-job fences, WAIT on the fence.
- [x] Commit. **Phase 1 done**: write `docs/review/phase1.md` (one page: design, what is ours vs reused — QEMU PCI/DMA
  APIs, DRM accel/GEM helpers —, numbers, open questions). This is the minimum resume-ready version; do not stop.

### Task 7: drm_sched timeouts, reset and crash cleanup (phase 2)

**Files:** Modify `driver/mxcore_job.c` (move submission to `drm_sched`), create `driver/mxcore_reset.c`,
`tests/guest/test_faults.sh` + helpers, `scripts/qmp.py` (host side, sets fault hooks while the guest test runs, via a
control channel on a second serial port), `docs/results/faults.md`.

- [x] Tests first: `test_lost_irq` (drop-irq hook → job times out at the module param `job_timeout_ms` (default 500),
  device reset, next jobs pass); `test_reset_while_waiting` (stall + two processes waiting → both get `-EIO` or
  complete after reset, none hang past 2 s); `test_kill_inflight` (kill -9 a process with 8 jobs queued; others
  continue; no leak in kmemleak; no KASAN); `test_stress_mixed` (60 s of random submits/kills/fault toggles, then all
  invariants hold).
- [x] Implement: `drm_sched` entity per file, `run_job` writes descriptors, `timedout_job` resets via CTRL.RESET and
  rebuilds the ring, guilty job gets `-ETIMEDOUT`, innocents resubmitted.
- [x] Run the whole guest suite on the KASAN+lockdep kernel and once on the KCSAN kernel; record results. Commit.

### Task 8: RTL backend from H1 (phase 3, gated)

**Gate:** `<portfolio>/mxcore/STATUS.md` contains the line `PHASE1: DONE` **and**
`scripts/check-ref-vs-h1.sh` passes on H1's vectors. If not, set `STATE: WAITING-H1`, stop, and on the next run check
again.

**Files:** Create `rtl-backend/build.sh` (Verilator `--cc` of `../mxcore/rtl/mx_dot.sv` with `ARCH=1` at the H1 commit
recorded in `docs/versions.md`), `rtl-backend/mxdot_rtl.cpp` (C ABI `uint32_t mxdot_rtl_dot(void *ctx, ...)` that
drives the handshake cycle by cycle, with reset at init), patch the QEMU device for `backend=rtl`.

- [x] Tests first: qtest `test_single_gemm` and `test_ring_wraparound` pass with `backend=rtl`; host test runs all H1
  vector lines through `mxdot_rtl_dot` bit-exact; the full guest suite passes with `-device mxcore-accel,backend=rtl`.
- [x] Record wall time per GEMM for `c` vs `rtl` in `docs/results/backends.md`. Commit.

### Task 9: Wrap-up

**Files:** `README.md` (first screen: what it is, numbers, ours vs reused), `docs/review/final.md` (one page),
`STATUS.md` → `STATE: DONE`.

- [x] Clean rebuild from scratch in the devbox; host tests, qtests and the guest suite pass; commit.
