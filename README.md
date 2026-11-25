# mxcore-accel

A PCIe MXFP4 matrix-multiply accelerator modelled in QEMU, an out-of-tree Linux DRM accel driver for it built on
`drm_sched` with timeouts, reset, replay and crash cleanup, and two interchangeable arithmetic backends: our C
reference and H1's `mx_dot` RTL, Verilated and driven cycle by cycle. A guest process allocates buffers on
`/dev/accel/accel0`, submits GEMMs (M, N ≤ 256, K ≤ 4096) and gets results bit-exact to the `mx_dot` contract
(`../contracts/mx_dot.md`).

## Numbers

| What | Result |
|---|---|
| C reference vs H1's test vectors (expected values from H1's Python reference model, exact rationals) | 101,276 / 101,276 identical (H1 `3e73790`; `scripts/check-ref-vs-h1.sh`) |
| C reference vs host-double oracle | 6,000,036 checks, 0 failures |
| RTL backend (Verilated H1 `mx_dot`, ARCH=1) vs the same vectors | 101,283 / 101,283 identical (H1 `3e73790`; `make rtl-test`) |
| QEMU qtests | 6/6 with C, 5/5 with RTL (fault-timing test is C only) |
| Guest suite: KASAN + lockdep + kmemleak kernel | 11/11 with C, 11/11 with RTL; no splats, no leaks |
| Guest suite: KCSAN kernel | 11/11, no data races in our code |
| 256×256×4096 GEMM, submit to done | 348 ms with C, 8.6 s with RTL (25×), both bit-exact |
| 60 s stress (kills, stalls, dropped IRQs, delay changes) | 7,572 jobs ok with C, 3,129 with RTL; every fault recovered |
| Hang recovery | guilty job `-ETIMEDOUT` at ~500 ms, innocent queued job replayed and correct ~15 ms later |

## Ours vs reused

| Ours | Reused |
|---|---|
| Device model (`patches/qemu/`): registers, descriptor ring, DMA, timing, fault hooks, RTL worker thread, PROGRESS | QEMU PCIe/MSI-X/DMA/timer/BH/QOM infrastructure, qtest |
| `mxdot_ref` + `fp32_add_rne` (integer-only, contract-exact) | — |
| RTL backend glue (`rtl-backend/`): handshake driver, C ABI, build | H1's `rtl/mx_dot.sv` (separate project), Verilator 5.020 |
| Driver (`driver/`): uapi, validation, job lifetime, ring, IRQ path, timeout/reset/replay, progress-aware timeout | DRM accel core, GEM DMA helpers, `drm_sched`, `dma_fence`, `dma_resv` |
| Guest harness: initramfs, test programs, serial verdicts, KASAN/KCSAN triage, host-controlled fault injection over QMP | Linux 7.3.6 (KASAN, KCSAN, lockdep, kmemleak), KVM, busybox |

## Try it

Everything runs in the devbox container (`devbox/`), from any checkout location (a git worktree too; H1's repository is
found by `scripts/h1-path.sh`, `$MXCORE_H1` overrides it). `scripts/check-all.sh --clean` rebuilds from scratch and runs
every suite (about 10 minutes on a 32-thread host, mostly the two kernels and three guest runs; logs in
`out/check/`). Step by step:

```
scripts/fetch-sources.sh                          # QEMU v10.2.4 and Linux 7.3.6 into third_party/ (pinned, docs/versions.md)
devbox/run.sh make host-test                      # C reference unit tests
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
- `docs/review/phase1.md`, `docs/review/final.md`: reviews.
- `docs/versions.md`: every pinned version.
- `docs/plan.md`: the task plan.
