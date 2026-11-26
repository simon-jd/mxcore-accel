REVIEW: DONE
VERDICT: NOT-READY

# Recheck round 2: mxcore-accel (H3), HEAD ebfb339

Reviewer: a fresh independent reviewer, who wrote neither the code, the independent review
(`docs/review/independent-review.md`), the round-1 recheck (`docs/review/recheck-round1.md`) nor the fixes
(`docs/review/fix-notes.md`). Date: 2026-11-25, host home-ubuntu. The host was heavily shared during this recheck
(load average 27-32 by `uptime` at the end).

This time the full regression **was run**. From a clean detached worktree `build/recheck-wt` at ebfb339, the reviewer
ran `scripts/check-all.sh --clean` **without** `MXCORE_SOURCES`. QEMU was cloned from gitlab, and the Linux tarball
was downloaded from cdn.kernel.org and checked against the pinned sha256. Logs are in `build/recheck-logs/` (git-ignored).

## Why NOT-READY

`check-all.sh --clean` **failed** at its 18th of 20 steps (`vm-c-kcsan`). All 13 guest tests passed
(`MXCORE-TEST: PASS`), but `scripts/check-serial.sh` failed the run on a KCSAN report that is not in the driver (I-1).
The reviewer then ran the step that had not run (RTL/KASAN): PASS. A second C/KCSAN run: PASS, with 0 KCSAN reports.
So the code works. But the headline regression is intermittent, and the README claim "KCSAN kernel: no KCSAN reports"
did not hold in one of two runs. Every other claim was reproduced, exactly or within host-dependent variance (table below).

## Open findings

### Critical

None.

### Important

**I-1. `check-all.sh --clean` fails intermittently: the KCSAN filter blames the driver for a core-kernel race.**
`scripts/check-serial.sh:12-14` marks a KCSAN report "OURS" if any line between `BUG: KCSAN:` and the end of the
report matches `mxcore|drm_|dma_fence|dma_resv|drm_sched`. That includes the frames of the task that an unrelated
interrupt happened to land on. In this run (`build/recheck-logs/serial-c-kcsan-run1.log:566-607`) the report was
`data-race in __synchronize_hardirq / handle_irq_event`. One side was the 8250 UART's `synchronize_irq` while a guest
process closed a serial port (`serial8250_do_shutdown` ← `tty_release` ← `do_exit`). The other side was that same
IRQ's `handle_irq_event`, on an interrupt that arrived while another task was in
`dma_fence_wait_timeout` ← `mxcore_wait_ioctl`, below `asm_common_interrupt`. Both accesses hit the same
`irq_desc`, so the race is in core IRQ/serial code. Only the interrupted frames name the driver. Effects:
- The README "Try it" claim that `check-all.sh --clean` passes, and fix-notes' "Final regression", hold only some of
  the time: 1 of 2 KCSAN runs here failed, and the fix round's runs had 0 reports.
- `README.md:18` ("KCSAN kernel: 13/13, no KCSAN reports") and `docs/results/faults.md` ("no KCSAN reports at all")
  overstate it. One report did occur, though not in driver code.
- `scripts/test-check-serial.sh`'s `kcsan_other` case does not cover a report where driver frames appear only in
  the interrupted context.

Repro: run `scripts/run-vm.sh --kernel kcsan` (C backend, full suite) a few times. Run 1 here gave
`vm-c-kcsan FAIL ... OURS [ 73.658874] BUG: KCSAN: data-race in __synchronize_hardirq / handle_irq_event`
(`build/recheck-logs/check-all.log`, `vm-c-kcsan-run1.log`). Run 2 gave `run-vm: PASS`, 0 reports.
Fix direction: ignore frames from an interrupt-entry line (`asm_common_interrupt`, `asm_sysvec_*`) to the end of
that access's stack, or match only the top frames of each access. Add this report as a `test-check-serial` case.
Reword the KCSAN claim to "no KCSAN reports in driver or DRM/fence code".

### Minor

- **m-1. Documented ranges come from one run and read like bounds.** `README.md:21` and `docs/results/faults.md` quote
  "reset 690–717 ms after it stopped", "replayed 4–14 ms later" and "8–9 resets". This recheck measured
  `stall_inflight` 734 ms (RTL/KASAN), a 15 ms replay gap (C/KASAN 728→743 ms, RTL 735→750 ms) and 10 resets (RTL
  stress). These are inside the tests' limits (950 ms) and plausible on a host at load ~30, but outside the quoted
  ranges. Quote them as one run's values, or as ranges over several runs.
  Repro: run the three suites and `grep -h 'stall_inflight:\|reset_waiting: pid\|stress: 60' out/serial-*.log`.
- **m-2. The logs the docs cite as evidence are not in the repository.** README, `backends.md` and `faults.md` cite
  `out/fix-wt-check.log`, `out/serial-*.log` and `out/rtl-test-*.log`, but `.gitignore:4` ignores `out/`
  (`git ls-files out` → 0). They exist only on this host. The numbers can be regenerated with `check-all.sh`, and this
  recheck regenerated them within variance. But a published repo points at files a reader cannot see. Commit a small
  results summary, or say the logs are local.
- **m-3. In a passing run, `test_pause_at_timeout` does not show that the timeout handler ran.** `mxgemm_test.c`
  prints `timeouts +0` in every passing log. The `timeouts` counter (`driver/mxcore_reset.c:156`) counts only timeouts
  that ended in a reset, so `+0` is expected, but it reads as "no timeout fired". Nothing asserts that the handler
  ran and took the "finished during the probe" path. The only guard is wall time ≥ 550 ms. The test can fail: the
  fix round's pre-fix log (`out/serial-pause-at-timeout-prefix.log:496-497`) shows `status -110 ... resets +1`. But it
  would pass vacuously if the timeout stopped firing at 500 ms. A debugfs count of handler entries, asserted +1,
  would close that. (A mutation run with the probe set back to 50 ms was not completed after the driver had been built. The edit
  was reverted.)
- **m-4. Little slack in the stress test's "long stall ⇒ reset" check.** `ST_LONG_STALL_US` is 800 ms
  (`mxgemm_test.c`, stress). The worst-case reset is now about 500 + 200 (probe) ms after the stall starts, leaving
  about 100 ms of scheduling slack on a loaded host. It did not fail in 4 runs at load ~30, and it fails loudly. A
  longer threshold (for example 1000 ms) would remove that risk.

## Earlier findings: status

| Finding | Status | Evidence (this recheck) |
|---|---|---|
| I1 stall in flight reset after 2 periods | **Fixed, reproduced** | `test_stall_inflight` passed in all 4 guest runs: 712 (C/KASAN), 716 / 708 (C/KCSAN), 734 ms (RTL), all with `extensions +0`. The pre-fix failure was not re-run; it comes from the fix round's `out/serial-stall-inflight-prefix.log` |
| I2 faults.md stale | **Fixed** | docs match the fix round's logs. This run's values are in the same range apart from m-1 |
| I3 stress cannot fail | **Fixed, reproduced** | each stress run had 7 stalls ≥ 800 ms and passed the `resets > 0`, `-ETIMEDOUT > 0`, `lost irqs > 0` asserts (resets +8 / +9 / +8 / +10) |
| I4 checkout location | **Fixed, reproduced** | the whole `check-all.sh --clean` ran from `build/recheck-wt`, apart from I-1. No files owned by another user under `build/` afterwards |
| I5 numbers without artifacts | Fixed, with m-2 | docs cite the run and command. The cited logs exist locally but are git-ignored |
| M1 vector naming | Fixed | README:13 |
| M2 kmemleak skip (lib.sh) | **Fixed, reproduced** | `test-guest-kmemleak: PASS` (host). `kmemleak clean` ×4 per guest run |
| M3 splat grep | **Fixed, reproduced** | `test-check-serial` 14/14. See I-1 for the KCSAN classifier gap |
| M4 C backend checks plumbing | Fixed (doc) | `backends.md` "Bit-exactness" |
| M5 old H1 pin | **Fixed, reproduced** | `rtl-backend: ... (H1 3e73790, ARCH=1, Verilator 5.020)`, 0 mismatches |
| M6 `~/Desktop` paths | **Fixed, reproduced** | `git grep` for `/home/`, `Desktop`, `hw-portfolio`: no hits outside `docs/review` |
| M7 lost IRQ count | Reasoning accepted | 34-37 lost IRQs for 34-35 drop windows here, inside fix-notes' 0-2-per-window argument. `test_lost_irq` +1 exactly, all runs |
| round-1 m1 `test_probe.sh` kmemleak skip | **Fixed, reproduced** | `probe: kmemleak clean` in every serial log. `test-guest-kmemleak` scans every guest script |
| round-1 m2 brief pause resets a healthy job | **Fixed, reproduced** (pass side) | `pause_at_timeout: ... finished after 600 ms, status 0, ... resets +0` in all 4 runs. Fail side from the fix round's prefix log. See m-3 |
| round-1 m3 "H1's final" | Fixed | `docs/versions.md` |
| round-1 m4 host RTL timing | **Fixed, reproduced** | this run: 2,591 ns isolated / 1,180 ns streamed, inside the quoted 1.7-2.7 / 0.9-1.2 µs |
| round-1 m5 `MXCORE_SOURCES` skips Linux hash | **Fixed, reproduced** | `test-fetch-sources` PASS (both fake caches rejected). The network path here printed `qemu v10.2.4 commit 3e0bcba... (pinned)` and `linux-7.3.6.tar.xz sha256 8183d475... (pinned ...)` |
| round-1 m6 README links outside repo | **Fixed, reproduced** | `contracts/mx_dot.md` in repo. `test-doc-links: PASS` |

## Problems the fixes introduced: checked

- `mxcore_timedout_job` (`driver/mxcore_reset.c:105-123`) now polls for up to 200 ms in the scheduler's timeout worker,
  inside `drm_dev_enter`. Sleeping is allowed there. The job is off the pending list during the handler, and the
  "finished during the probe" path returns `NO_HANG` as before. PROGRESS is global, but the device works the ring in
  order, so later jobs cannot move PROGRESS while the head is stalled. No defect found. The cost (hangs are reset
  about 200 ms later, ~725 ms total) is documented.
- `fetch-sources.sh`: the pinned-hash checks work on both paths (reproduced above). If `third_party/linux-7.3.6/` already
  exists it is trusted without re-checking. That is acceptable, because it was checked when extracted.
- New host tests can fail: `test-fetch-sources` checks that both bad caches are rejected *with the right message*.
  `test-guest-kmemleak` has a must-fail case. `test-doc-links` exits non-zero on a missing or outside target. It
  covers only README, `docs/versions.md` and `docs/results/*.md`, which is enough for the published claims.
- I-1 is not caused by the fixes. The classifier predates them. It is a gap the fixes did not cover.

## Hygiene

- Commit trailers: all 36 commits checked (`git log --format=%B`). No `Co-Authored-By`,
  "Generated with" or `Signed-off-by` lines. Author and committer are `simon-jd` with a GitHub noreply address.
- Secrets: `git grep` of HEAD (excluding `docs/review`) for api key / secret / passw / private key / `ghp_` / `sk-` /
  `AKIA` / bearer / token, `/home/`, `Desktop`, user name and e-mail: no hits. The largest tracked file is a 40 KB patch.
- Not in the tree, but worth knowing: an untracked 72 MB core dump `core.18` (2026-11-24) sits in the main checkout's
  root. It is ignored by `.gitignore:6`, so it cannot be committed by accident.

## Reproduction table

R = reproduced in this recheck from `build/recheck-wt` at ebfb339. R~ = reproduced within host-dependent variance
(host load ~27-32). X = contradicted in at least one run.

| Claim (source) | Command | Result |
|---|---|---|
| `check-all.sh --clean` passes from a clean checkout, ~10 min (README "Try it", fix-notes) | `scripts/check-all.sh --clean` (network sources, no `MXCORE_SOURCES`) | **X**: 17 steps ok, then `vm-c-kcsan FAIL` (I-1) after 638 s. The skipped `vm-rtl-kasan` was then run by hand: PASS. C/KCSAN re-run: PASS |
| Pinned sources (docs/versions.md) | `fetch-sources` step | **R**: QEMU `3e0bcba1`, Linux 7.3.6 sha256 `8183d475...`. Banner: H1 `3e73790`, Verilator 5.020 |
| C ref vs H1 vectors 101,276 / 101,276 (README:13) | `scripts/check-ref-vs-h1.sh` | **R**: `2 file(s), H1 commit 3e73790`, `checked 101276 mismatches 0 parse-errors 0` |
| C ref vs host-double oracle, 6,000,036 / 0 (README:14) | `make host-test` | **R**: `PASS: 6000036 checks, 0 failures`, sample 7/0, plus 4 script tests PASS |
| RTL backend 101,283 / 101,283 (README:15) | `rtl-backend/build.sh && make rtl-test` | **R**: `checked 101283 mismatches 0 parse-errors 0`, 405,185 cycles |
| Host RTL 0.9-1.2 µs streamed / 1.7-2.7 µs isolated (backends.md) | same | **R**: 1,180 / 2,591 ns |
| qtests 6/6 C, 5/5 RTL (README:16) | `scripts/run-qtests.sh` (± `MXCORE_QTEST_BACKEND=rtl`) | **R**: `ok 1-6` / `ok 1-5` |
| Guest KASAN 13/13 C and RTL, no splats, no leaks (README:17) | `scripts/run-vm.sh --kernel kasan` (C, RTL device) | **R**: 13 `MXCORE-RUN ... ok`, `MXCORE-TEST: PASS`, `run-vm: PASS`, `kmemleak clean` ×4, each |
| KCSAN 13/13, no KCSAN reports (README:18) | `scripts/run-vm.sh --kernel kcsan` ×2 | 13/13 both runs: **R**. "No KCSAN reports": **X** in run 1 (one core-IRQ report, not in the driver, I-1), R in run 2 |
| Max GEMM 372 ms C / 9.0 s RTL (24×), bit-exact (README:19) | `mxgemm_test max` | **R~**: C 461.1 ms (KASAN) / 870.1 and 361.5 ms (KCSAN); RTL 9,274.6 ms, 18 extensions, 0 resets (20× vs C/KASAN). All bit-exact. After stress: C 786.0, RTL 9,235.4 ms |
| 4×4×64: 0.5 ms C / 1.3 ms RTL (backends.md) | `mxgemm_test small` | **R~**: 0.5 ms C, 0.4 ms RTL (KASAN); 2.3 ms C/KCSAN |
| Stress: 7,938 C / 2,704 RTL ok; 8-9 resets, 36-39 lost IRQs (README:20) | `mxgemm_test stress 60` | **R~**: C/KASAN 6,134 ok, 8 resets, 36 lost; C/KCSAN 6,476 / 9 / 37 and 5,247 / 8 / 36; RTL 2,589 ok, 10 resets, 34 lost. All asserts passed, kmemleak clean (m-1) |
| Guilty job `-ETIMEDOUT` at ~725 ms, innocent replayed 4-14 ms later (README:21) | `test_reset_while_waiting` | **R~**: 728→743, 727→741, 735→750 ms (gaps 15/14/15; m-1) |
| Mid-flight stall reset 690-717 ms after it stopped (README:21) | `test_stall_inflight` | **R~**: 712, 716, 708, 734 ms (RTL outside range, m-1); 0 extensions |
| Healthy job pausing 100 ms at its timeout finishes, no reset (README:21) | `test_pause_at_timeout` | **R**: finished at 600 ms, status 0, resets +0 in all 4 runs (m-3) |
| lost_irq recovered ~502-504 ms without reset (faults.md) | `test_lost_irq` | **R~**: 507 / 507 / 508 ms, no reset |
| kill_inflight: bystander ok, kmemleak clean (faults.md) | `test_kill_inflight` | **R**: ok, `kill_inflight: kmemleak clean` |
| Works from any checkout location (README) | the whole run from `build/recheck-wt` | **R**: no files owned by another user left under `build/` |

Scratch files (git-ignored): `build/recheck-logs/` (`check-all.log`, `serial-c-kcsan-run1.log`,
`serial-c-kcsan-run2.log`, `vm-c-kcsan-run{1,2}.log`, `vm-rtl-kasan.log`). The C/KASAN and RTL/KASAN serial logs
were in the worktree's `out/`, which was deleted with the worktree. Their values are quoted above as the reviewer read
them. The worktree `build/recheck-wt` was removed and
pruned (`git worktree list` shows only the main checkout).
