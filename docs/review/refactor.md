REVIEW: DONE

# Refactor wrap-up

Commit range `873cfd1..1ce66f9` (review `ded1807`, completeness round `1ce66f9`). The pass fixed verified defects and made the tree easier to test. The uapi structs, ioctl numbers, register map, descriptor and PCI IDs are unchanged. The one behaviour change is RR-I1: WAIT now returns `-EIO` for a job lost to a reset, which is what the header already said. `-ETIMEDOUT` only means "not finished yet".

## What changed

Before, the guest program hand-rolled its buffer setup and kept its test list in several places that had drifted. `check-all.sh` could print PASS before its last check, a VM run could pass with tests missing or QEMU failing, and the H1 vector checks passed when they checked nothing. The driver mixed the progress probe and the reset in one function, and a dead job looked like a live one. QEMU finished a descriptor from an unguarded timer, so a C write into the device's own registers could free the buffer under the DMA. Pins were scraped out of a Markdown table, and the devbox forwarded only the variables each script remembered.

After this range the guest tests share the `gemm` helpers and one dispatch table. `scripts/test-guest-list.sh` checks that the wrappers, `tests/guest/list` and the dispatch name the same tests. Two tests were added: two threads submitting on one fd, and a reload after jobs (15 guest tests, was 13). `scripts/pins.sh` is the pin source. The devbox forwards every `MXCORE_*` variable. `scripts/judge-run.sh` accepts a run only when QEMU exits 0, the verdict is PASS and every listed test ran. H1 checks fail closed. A half-extracted Linux tree and a wedged `git am` are rejected. `make host-test` runs checkpatch `--strict` on the driver. The timeout path is a progress probe plus a reset/replay helper. `hw_seq` starts from the device's `COMPLETED_SEQ` at probe. Fence pruning holds the xarray lock. A killed file's queued jobs are drained before the module comes out, and a head job that finishes during the reset is not used to blame the next one. QEMU patches 0003-0006 share one register header between the device and the qtests (12 C qtests, 11 with RTL), complete a descriptor from a guarded bottom half, and reject a ring head past the ring.

## Findings fixed

| Finding | Commit | What |
|---|---|---|
| RR-C1 | `0e999e3` (test `cb4636e`) | C write into the device's own registers is error 2; completion runs from a guarded BH |
| RR-C2 | `05815b1` (test `77f80ee`) | after a reload, `hw_seq` starts at the device's `COMPLETED_SEQ` |
| RR-C3 | `1836277` (test `d1a9c3d`) | fence prune takes the xarray lock; two threads on one fd is a guest test |
| RR-I1 | `45f2976` (test `c980db4`, docs `0a002ea`) | the guilty job of a reset is `-EIO`; the uapi comment lists `-ENODEV` and `-ENOENT` |
| RR-I3 | `19555da` | `test_reset_while_waiting` requires the innocent job to succeed |
| RR-I4 | `0a002ea` | the reuse table no longer claims `dma_resv` |
| RR-I5, RR-m5 | `5bb59ef` | queued jobs of a killed file are drained before the driver is removed |
| RR-m2 | `5de986c` | a head job that finishes during the reset does not blame the next job |
| RR-m7 | `cb4636e` | qtests cover in-flight reset, a held completion, and `COMPLETED_SEQ` kept across reset |
| RR-m8 | `6d0d243` (test `cb4636e`) | `RING_HEAD` and the end of the ring are checked |
| RR-m9 | `4dc168c` | `docs/device.md` matches the model (no FLR, error-2 write, reset and PROGRESS) |
| RR-m11 | `753cb36` | `docs/results/backends.md` no longer calls the guest RTL run an independent arithmetic check. The missing end-to-end cases stay open (below) |
| RR-m14 | `4dc168c`, `45f2976` | C is documented as little-endian, and every NaN in C as `0x7FC00000` |
| RR-m15 | `3ae9fcc` (test `461f71b`) | H1 vector checks fail when there are no vectors |
| RR-m16 | `45b618e`, `125d7e1`, `f873c7a` | the VM verdict counts the tests that ran, `check-all` prints PASS after its last check, and the guest list is checked |
| RR-m17 | `45b618e` | a PASS line with a failed QEMU exit fails the run |
| RR-m20, RR-m21 | `a327a48`, `f873c7a` | one dispatch and the `gemm` helpers; the registry check keeps them aligned |
| RR-m22 | `44b010e`, `e91ea09`, `99eb09f` | `MXCORE_ERR_BACKEND`, one QEMU register header, plan tables name PROGRESS and error 5 |
| RR-m23 | `0e9f687` | devbox forwards `MXCORE_*`; kernel flavours are validated |
| RR-m25, RR-m38 | `44b010e`, `bd3cdb5` | driver is checkpatch `--strict` clean; the gate uses `-f` because these commits have no Signed-off-by |
| RR-m26 | `3a0af01` | pins live in `scripts/pins.sh`, and a host test checks `docs/versions.md` against them |
| RR-m28 | `0e9f687`, `c6a81e4` | `check-ref-vs-h1.sh` runs in the devbox; README states the host requirements and where H1 comes from |
| RR-m29 | `b2da703`, `e947447` | a half-extracted Linux tree is rejected, and a failed `git am` no longer wedges the next QEMU build. The review had left this; it was done on the way |
| RR-m30 | `645885c`, `2454dd6` | small and max GEMM timing text, and the stale "~8 s" comment |
| RR-m31 | `7eb2425` | README splits the 6,000,036 checks and the 101,283 lines (101,276 + 7) |
| RR-m32 | `60296cb` | the replay gap is the difference of two submit-to-done times, not a replay latency |
| RR-m33 | `53fc4c4` | `job_timeout_ms` describes the progress probe (the fix run's watchdog commit `6165979` replaced that text with the watchdog's clock alone; the round-4 acceptance put the probe back) |
| RR-m34 | `09dd599`, `0a002ea` | the uapi and README say completion is reported only by WAIT |
| RR-m35 | `09dd599` | the uapi says a contiguous BO above 4 MiB fails with `-ENOMEM` |
| RR-m37 | `bd3cdb5` | checkpatch `--strict` runs in `make host-test`. Sparse and `__le32` stay open (below) |
| RR-m39 | `0a002ea` | README records that there is no hosted CI |
| C-1 | `2405ba2` | the R1 citation points at `docs/review/recheck-round2.md` |
| I-1 | `72a9f3f` | `test_kill_inflight` waits until jobs are on the ring and asserts the count. The R2 RTL cell in `docs/results/faults.md` stays "0 jobs", which is what that run logged |
| m-1 | `88d2898` | R1 is the recheck run at `ebfb339`, counted once, and it used network sources |
| m-2 | `157aa53` | R0's long-stall count, the six fault scripts, and the round-1 RTL timing credit |

## Left open

These were left because each one changes behaviour, the kernel config, or an interface, or it is the owner's call. Nothing in this wrap-up changes code to close them.

Items closed later are listed in docs/review/fix-notes.md '## Fix run before round 4'.

| Finding | Why it is still open |
|---|---|
| RR-I2 | a hang's timeout is re-armed by every job pushed to the ring. Fixing it needs a driver-side watchdog and changes when a hang is recovered |
| RR-m1, RR-m36 | a per-file job cap or BO budget would change SUBMIT and BO_CREATE errors |
| RR-m3 | WAIT on another file's seq returns 0 immediately. Changing that is a uapi behaviour change |
| RR-m4 | `dma_fence_init` still uses the external-lock form |
| RR-m6 | the device-error path has no test hook that raises ERROR |
| RR-m10 | `backend=c` still computes a descriptor with the BQL held (the guarded-BH patch says so) |
| RR-m11 | guest and qtest blocks still use scales 118..137, so NaN, overflow and subnormals are host-only |
| RR-m12 | no accepted submit uses a non-zero offset or a shared BO |
| RR-m13 | the element-order host checks cannot fail |
| RR-m18 | the guest kernel still has no hung-task, soft-lockup or UBSAN detector, and `scripts/check-serial.sh` was not changed in this range |
| RR-m19 | the uapi negatives named in the review are still untested |
| RR-m24 | the RTL backend ABI is still declared three times |
| RR-m27 | the QEMU build still downloads meson subprojects |
| RR-m37 | sparse is not in the devbox, and gcc does not check `__le32` |
| RR-m40 | the guest has no `FAILSLAB` or `FAIL_PAGE_ALLOC` |
| RR-m41 | QEMU is still built without ASan, UBSan or TSan |
| m-3 | the round-3 scratch run's 2,842 RTL jobs and 3 ms gap are not one of R0-R4. The published ranges stay the min-max of R0-R4 |
| m-4 | `pause_at_timeout` can still fail if the timeout work runs very late. It did not in R4 |
| m-5 | a truncated KCSAN report followed by another is still dropped. `scripts/check-serial.sh` was not edited |
| m-6 | the host kmemleak test still has no leak-present case, and stress still requires some reset rather than one per long stall |

## Regressions

Both runs are `scripts/check-all.sh --clean` from a clean detached worktree at `1ce66f9`, with `MXCORE_SOURCES` pointing at the main checkout's `third_party`. Neither showed a KASAN splat or a `BUG: KCSAN` line.

The earlier run's logs are archived on the build host (outside the repository) (`refactor-check-all.log` ends `check-all: PASS`; serial logs and `refactor-wt-out/check/`). From those logs: qtests 12/12 C and 11/11 RTL; `PASS: 6000036 checks, 0 failures`; `checked 101276` and `checked 101283`; host RTL 1,069 ns streamed and 2,053 ns isolated; 15 guest tests ok in each suite. First max GEMM 862.8 ms C and 8,544.1 ms RTL on KASAN (16 extensions), 366.1 ms on KCSAN. Stress ok counts 6,320 and 7,656 with C, 2,870 with RTL. The RTL/C ratio on that KASAN pair is 8,544.1/862.8 ms = 9.9×, below the R0-R4 minimum of 13×, and 2,870 RTL jobs is above the R0-R4 maximum of 2,814. Both are in the same direction as R4 (a faster RTL GEMM, more jobs finished). Every checked result was bit-exact, and the run passed.

R4 is the run recorded in `docs/results/runs.md`. It started at 2026-11-26T07:31:24Z. The 1-minute load average, sampled every 30 s, was 2.32-39.40 (23 samples). `check-all: PASS`, same pass counts, host RTL 923 ns streamed and 1,687 ns isolated. First max GEMM 345.0 ms C / 8,244.3 ms RTL on KASAN (24×, 16 extensions) and 343.8 ms on KCSAN. Stress ok counts 8,110 and 7,806 with C, 2,814 with RTL. Guilty jobs were `-EIO` at 723, 726 and 729 ms. `check-kernel-style: PASS (7 files, checkpatch --strict clean)` is in that run's `host-test` log. Where R4 moved a published minimum or maximum, README and `docs/results/` now say min-max over R0-R4 and name this run.
