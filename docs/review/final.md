# Final review: mxcore-accel (H3)

**State (2026-11-24):** All nine tasks are done. A guest submits MXFP4 GEMMs to a QEMU PCIe device through an
out-of-tree DRM accel driver and gets results bit-exact to the `mx_dot` contract with either backend: our C
reference or H1's RTL, Verilated. Every suite passes after a clean rebuild (`scripts/check-all.sh --clean`).

*Note added 2026-11-25:* this is the 2026-11-24 snapshot. The independent review's fixes (`docs/review/fix-notes.md`)
add a 12th guest test (`test_stall_inflight`) and change the timeout probe. Current numbers are in `README.md` and
`docs/results/`.

## What was built, beyond Phase 1 (`docs/review/phase1.md`)

- **drm_sched (Task 7).** Jobs go through a `drm_sched` entity per file. `run_job` writes the descriptor and
  returns a hardware fence; the IRQ thread retires up to COMPLETED_SEQ.
- **Timeouts and recovery** (`driver/mxcore_reset.c`, `docs/results/faults.md`):
  - *lost interrupt*: retire and continue, no reset;
  - *slow but progressing*: extend;
  - *hung or errored*: pause the scheduler work queue, CTRL.RESET, fail the guilty job, replay the innocent ones
    with their original seqs and fences.
  - `drm_sched_stop`/`start` were tried first. They caused a KASAN use-after-free with replay because `start`
    completes jobs whose callbacks `stop` removed. They were replaced by `drm_sched_wqueue_stop`/`start` plus
    `DRM_GPU_SCHED_STAT_NO_HANG`.
- **Crash cleanup.** Killing a process with jobs on the ring leaves the device consistent and frees every BO;
  kmemleak is clean.
- **RTL backend (Task 8)** (`rtl-backend/`, `docs/results/backends.md`):
  - H1's `mx_dot.sv` (ARCH=1, pinned commit) is Verilated into a shared library with a C ABI, which drives the
    valid/ready handshake cycle by cycle.
  - At ~1 µs per block, a maximum GEMM takes 8.6 s. That led to two changes: a worker thread in the device, so
    the BQL is not held, and a PROGRESS register. The driver extends a timeout while PROGRESS moves, at most 120
    periods.

## Verification

| Layer | Evidence |
|---|---|
| Arithmetic | C reference = H1 vectors (101,276), = host-double oracle (6.0M checks); RTL backend = the same vectors (101,283) |
| Device | 6 qtests (C), 5 with RTL; patches re-exported from branch `mxcore-dev` and applied to a pinned v10.2.4 |
| Driver | 11 guest tests on KASAN+lockdep+kmemleak with both backends, and on KCSAN: bit-exact GEMMs, bad submits, close while queued, wait timeout, lost IRQ, reset with replay, kill in flight, 60 s randomized fault stress |

## Decisions worth a second look

- **The device runs one descriptor at a time.** This keeps the replay logic simple: the ring head is always
  the guilty job. A pipelined device would have to say which descriptor failed.
- **PROGRESS is device-wide.** A job queued behind slow work can get one extra period for its predecessors'
  progress. A hung job is still reset within one further period.
- **The fault hooks are test-only QOM properties (`x-fault-*`).** The guest drives them through a ttyS1↔QMP
  bridge, so the guest-side test owns both the fault and the check.
- **The RTL backend is real-time, not virtual-time.** The qtest that checks exact virtual-clock timing is
  skipped with it, and the other qtests also wait in real time.

## Known limits

- There is no IOMMU in the guest. The driver enforces bounds, and the device trusts descriptors.
- Errored fences stay in the per-file table until the file is closed.
- The Verilated model is single-threaded at ~450 ns per cycle. Simulating more RTL instances in parallel, or
  using a multi-lane ARCH, would be the next step for speed.
- Migration is not supported, and the vmstate is marked unmigratable.
- Apt packages in the devbox are not version-pinned. Versions are recorded in `docs/versions.md`.
