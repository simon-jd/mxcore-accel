# mxcore-accel

A PCIe MXFP4 matrix-multiply accelerator modelled in QEMU, an out-of-tree Linux DRM accel driver for it built on
`drm_sched` with timeouts, reset, replay and crash cleanup, and two interchangeable arithmetic backends: our C
reference and H1's `mx_dot` RTL, Verilated and driven cycle by cycle. A guest process allocates buffers on
`/dev/accel/accel0`, submits GEMMs (M, N ≤ 256, K ≤ 4096) and gets results bit-exact to the `mx_dot` contract
([`contracts/mx_dot.md`](contracts/mx_dot.md), a copy of the portfolio-level contract shared with H1).

## Numbers

| What | Result |
|---|---|
| C reference vs H1's test vectors (expected values from H1's Python reference model, exact rationals) | 101,276 / 101,276 identical (H1 `3e73790`; `scripts/check-ref-vs-h1.sh`) |
| C reference unit tests: `mxdot_ref` vs a host-double oracle, `fp32_add_rne` vs host float addition, hand-computed cases | 6,000,036 checks (2,000,000 random blocks + 4,000,000 random additions + 36 hand cases), 0 failures (`make host-test`) |
| RTL backend (Verilated H1 `mx_dot`, ARCH=1) vs H1's vectors plus our 7 hand-written lines (`tests/host/sample.vec`) | 101,283 / 101,283 identical (101,276 + 7; H1 `3e73790`; `make rtl-test`) |
| QEMU qtests | 12/12 with C, 11/11 with RTL (fault-timing test is C only; R4 in [docs/results/runs.md](docs/results/runs.md)) |
| Guest suite: KASAN + lockdep + kmemleak kernel | 15/15 with C, 15/15 with RTL; no splats, no leaks |
| Guest suite: KCSAN kernel | 15/15, no KCSAN reports in driver, DRM or dma-fence code |
| 256×256×4096 GEMM, submit to done | first run per suite: 337–870 ms with C (KASAN and KCSAN kernels), 8.2–10.5 s with RTL (13–24× C on the same kernel and run), always bit-exact (host under load, see below) |
| 60 s stress (kills, stalls of 0.1–1.3 s, dropped IRQs, delay changes) | 5,247–8,110 jobs ok with C, 2,434–2,814 with RTL; 8–10 resets and 32–39 lost IRQs recovered per run, all checks bit-exact |
| Hang recovery | guilty job failed (`-ETIMEDOUT` in R0–R3; `-EIO` since the refactor, see `docs/results/faults.md`) 723–763 ms after its submit (500 ms timeout + 200 ms progress probe + scheduling); innocent queued job replayed and correct, its submit-to-done time 4–26 ms longer than the guilty job's (two processes with different submit times; the gap mostly measures the test's own un-stall round trip, see `docs/results/faults.md`); a job that stalls mid-flight is reset 690–734 ms after it stopped; a healthy job that makes no progress for 100 ms at its timeout finishes, not reset |

Ranges are observed min–max values, not bounds, over the five full regressions R0–R4 in
[docs/results/runs.md](docs/results/runs.md) (R0–R3 on 2026-11-25, R4 on 2026-11-26 UTC). Each was
`scripts/check-all.sh --clean` in a clean worktree: R0, R2, R3 and R4 with
`env MXCORE_SOURCES=<main checkout>/third_party`, and R1, the round-2 recheck's run at `ebfb339`, with sources
fetched from the network. The logs (`out/`) are git-ignored and stay on the machine that ran them;
`docs/results/runs.md` keeps their result lines. The host was shared with other work (load average 14–39 on R0–R3;
R4's 1-minute load average, sampled every 30 s, was 2.32–39.40), so wall times vary from run to run and are slower
than on an idle host. The pass/fail results do not depend on it.

## Ours vs reused

| Ours | Reused |
|---|---|
| Device model (`patches/qemu/`): registers, descriptor ring, DMA, timing, fault hooks, RTL worker thread, PROGRESS | QEMU PCIe/MSI-X/DMA/timer/BH/QOM infrastructure, qtest |
| `mxdot_ref` + `fp32_add_rne` (integer-only, contract-exact) | — |
| RTL backend glue (`rtl-backend/`): handshake driver, C ABI, build | H1's `rtl/mx_dot.sv` (separate project), Verilator 5.020 |
| Driver (`driver/`): uapi, validation, job lifetime, ring, IRQ path, timeout/reset/replay, progress-aware timeout | DRM accel core, GEM DMA helpers, `drm_sched`, `dma_fence` |
| Guest harness: initramfs, test programs, serial verdicts, KASAN/KCSAN triage, host-controlled fault injection over QMP | Linux 7.3.6 (KASAN, KCSAN, lockdep, kmemleak), KVM, busybox |

Synchronisation is explicit: a job's completion is reported by `MXCORE_WAIT` only, and buffers carry no implicit
fences (the driver adds nothing to their reservation objects; see the uapi header).

## Requirements

- An x86-64 Linux host with KVM (`/dev/kvm`, which `devbox/run.sh` passes to every step) and Docker usable without
  sudo. The devbox image is built on first use.
- On the host: bash, git, curl, tar with xz support, and sha256sum. `scripts/fetch-sources.sh` runs on the host.
- Network access for the first fetch (QEMU from gitlab.com, Linux from cdn.kernel.org), the devbox image build, and
  the meson subprojects that QEMU's build downloads.
- H1's repository, checked out as `mxcore` next to this repository's main checkout or pointed to by `$MXCORE_H1`, and
  containing commit `3e73790` (see `docs/versions.md`). It is only read, through git.

## Try it

Apart from `scripts/fetch-sources.sh`, everything runs in the devbox container (`devbox/`), from any checkout location
(a git worktree too; H1's repository is found by `scripts/h1-path.sh`, `$MXCORE_H1` overrides it).
`scripts/check-all.sh --clean` rebuilds from scratch and runs every suite (about 10 minutes on a 32-thread host, mostly
the two kernels and three guest runs; logs in `out/check/`). There is no hosted CI: the guest suites need KVM and two
kernel builds, so `check-all.sh --clean` is the gate, and `docs/results/runs.md` keeps the result lines of each full run.
Step by step:

```
scripts/fetch-sources.sh                          # QEMU v10.2.4 and Linux 7.3.6 into third_party/ (pinned, docs/versions.md)
devbox/run.sh make host-test                      # C reference unit tests, harness and style checks
scripts/check-ref-vs-h1.sh                        # C reference vs H1's vectors (H1 repo: scripts/h1-path.sh)
rtl-backend/build.sh && devbox/run.sh make rtl-test
scripts/build-qemu.sh && scripts/run-qtests.sh    # MXCORE_QTEST_BACKEND=rtl for the RTL backend
scripts/build-kernel.sh kasan && scripts/build-driver.sh kasan
scripts/build-guest-tests.sh && scripts/build-initramfs.sh kasan && scripts/run-vm.sh
```

## Docs

- `docs/device.md`: the device interface and behaviour.
- `docs/results/faults.md`: timeouts, reset, replay and crash cleanup, with results.
- `docs/results/backends.md`: C vs RTL timing.
- `docs/review/phase1.md`, `docs/review/final.md`, `docs/review/refactor.md`: reviews.
- `docs/versions.md`: every pinned version.
- `docs/plan.md`: the task plan.
