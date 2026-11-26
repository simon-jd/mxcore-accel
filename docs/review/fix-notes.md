# Fixes for the independent review and its recheck

## Round 3: recheck round 2 (`docs/review/recheck-round2.md`, HEAD ebfb339)

Verdict was NOT-READY on one Important finding (I-1) plus four Minor ones. All five were fixed on 2026-11-25, one
commit each; none was judged wrong. The earlier findings were all marked fixed by that recheck and were not touched.
The full regression was then run twice from a clean worktree: R2 (data run, `4533804`, after the code fixes) and the
final run (see "Final regression (round 3)" below).

| Finding | Commit subject | Test that failed first | Fix |
|---|---|---|---|
| I-1 KCSAN filter blames the driver for a core IRQ race | `h3: fix KCSAN filter blaming the driver for interrupted-context frames` | `scripts/test-check-serial.sh` (in `make host-test`) got the recheck's real report (`__synchronize_hardirq / handle_irq_event`, driver frames only below `asm_common_interrupt`) and an `asm_sysvec_*` variant: both were flagged as ours. A third new case, a report cut off before "Reported by", was not classified at all. Two cases that must still fail (driver frame in the IRQ handler part of the stack, driver frame in the other access's task stack) were added too | `check-serial.sh` skips frames from an interrupt-entry frame to the next access header (`... by task N on cpu M:` / `by interrupt on cpu M:`) and classifies a report that is still open at the end of the log. The recheck's failing log `build/recheck-logs/serial-c-kcsan-run1.log` now gives `other ... __synchronize_hardirq / handle_irq_event` and exit 0. README and `faults.md` now claim "no KCSAN reports in driver, DRM or dma-fence code" and describe this report. `test-check-serial` is 19/19 |
| m-3 `test_pause_at_timeout` can pass without the timeout firing | `h3: fix pause_at_timeout passing without proof the timeout handler ran` | the test now asserts debugfs `timeout_calls` +1 and `probe_finished` +1. On the old driver it failed (`register timeout_calls not in ...`, `out/serial-m3-prefix.log`). With the counters but the timeout temporarily set to 1000 ms (the vacuous case the recheck described), it failed with `timeout handler ran 0 times ...` (`out/serial-m3-mutant-timeout1000.log`); the old test passed that mutant (603 ms, status 0, resets +0) | the driver counts every `mxcore_timedout_job` entry and every job that finishes during the progress probe, shown in debugfs `mxcore/regs`. After: `timeout handler +1, finished during probe +1` in all three suites of R2 |
| m-4 little slack in the stress "long stall implies reset" check | `h3: fix little slack in stress long-stall threshold (800 -> 1000 ms)` | none: the failure needs ~100 ms of host descheduling at the wrong moment and cannot be forced deterministically; the recheck saw no failure in 4 runs either | `ST_LONG_STALL_US` 800 -> 1000 ms (500 ms timeout + 200 ms probe + 300 ms slack). With the seeded schedule, 5 of 21 stalls are >= 1000 ms (was 7 >= 800 ms), so the assertion is still exercised: R2 had 8 / 8 / 9 resets with 7-8 `-ETIMEDOUT` per suite |
| m-1 one-run ranges read like bounds | `h3: fix one-run numbers read as bounds: quote ranges over all runs` | not testable (documentation) | README, `backends.md` and `faults.md` quote min-max over every full regression of the day (R0 `c43373e`, R1 the recheck's `ebfb339`, R2, R3) and say they are observed ranges, not bounds. The single-run tables name their run. Values widened with R1/R2: guilty job 723-763 ms, replay 4-26 ms later, mid-flight stall reset 690-734 ms, stress 8-10 resets / 32-39 lost IRQs, max GEMM C 337-870 ms / RTL 9.0-10.5 s |
| m-2 cited logs are git-ignored | `h3: fix docs citing git-ignored logs: commit run result lines (docs/results/runs.md)` | not testable (documentation) | new `scripts/summarize-run.sh` prints the result lines of one `check-all.sh` run as Markdown; `docs/results/runs.md` holds them for R0, R2 and R3 plus the key lines of the single-test before/after logs. README says that `out/` stays local and points to runs.md |

## Round 2: recheck (`docs/review/recheck-round1.md`, HEAD 8429710)

The recheck found no open Critical or Important finding; its only blocker was that the guest/qtest claims had not
been reproduced. Its six Minor findings were fixed on 2026-11-25, one commit each, and the full regression was then
re-run from a clean worktree (see "Final regression" at the end). Each testable finding got a test that failed first.

| Finding | Commit subject | Test that failed first | Fix |
|---|---|---|---|
| m1 `test_probe.sh` skips kmemleak silently | `h3: fix test_probe skipping kmemleak check silently` | `scripts/test-guest-kmemleak.sh` (now in `make host-test`): failed on `test_probe.sh` and `lib.sh` checking kmemleak themselves, and on `check_kmemleak` not being loadable on its own | `check_kmemleak` moved to `tests/guest/kmemleak.sh` (fails when kmemleak is missing); `lib.sh` and `test_probe.sh` source it. Guest: `probe: kmemleak clean` in all three serial logs |
| m2 a short pause at the timeout resets a healthy job | `h3: fix brief device pause at the timeout resetting a healthy job` | new guest test `test_pause_at_timeout.sh` (`x-fault-delay-ms 600`: no PROGRESS for ~100 ms past the 500 ms timeout, then the job finishes). Before the fix: `status -110 ... resets +1`, reset at 557 ms (`out/serial-pause-at-timeout-prefix.log`) | the timeout handler polls PROGRESS and completion every 10 ms for up to 200 ms (`MXCORE_PROGRESS_PROBE_MS` 50 -> 200). After: finished at 600 ms, status 0, 0 resets, in all three suites. Cost: a real hang is reset up to 200 ms later; `test_stall_inflight`'s bound moved from 800 to 950 ms (one period + probe + slack; two periods would be >= 1200 ms) and now measures 690-717 ms. Stress resets dropped from 13 to 8-9 per run because stalls shorter than ~700 ms at a timeout now ride through; the ">= 800 ms stall implies a reset" assertion still holds |
| m3 "H1's final" out of date | `h3: fix versions.md calling the H1 pin H1's final commit` | -- (documentation) | versions.md says H1 moved on to `0236f6b` and that `git -C <H1> diff --stat 3e73790 0236f6b -- rtl/mx_dot.sv vectors/directed.vec vectors/random_s1.vec` is empty (re-run: 0 lines) |
| m4 host RTL timing differs from the docs | `h3: fix docs numbers after the longer progress probe and host RTL timing as a range` | -- (host-dependent number) | backends.md quotes a range (0.9-1.2 us streamed, 1.7-2.7 us isolated) and lists the three measurements with their logs, including this run's 1,012 / 2,183 ns (`out/rtl-test-fix-wt.log`) |
| m5 `MXCORE_SOURCES` skipped the Linux checksum | `h3: fix MXCORE_SOURCES copying Linux without checking its hash` | `scripts/test-fetch-sources.sh` (now in `make host-test`, no network): a fake cache with a QEMU tag on the wrong commit and a Linux tarball with the wrong hash; both were accepted | `fetch-sources.sh` pins the QEMU commit and the Linux tarball sha256 and checks both on every path. The cache path now copies the *tarball* and extracts it after checking the hash, instead of hard-linking the extracted tree. The main checkout's tarball was downloaded again from cdn.kernel.org and matched (`8183d475...`). The final run's `out/fix-wt-check/fetch-sources.log`: `qemu v10.2.4 commit 3e0bcba... (pinned)`, `linux-7.3.6.tar.xz sha256 8183d475... (pinned; ...)` |
| m6 README links a file outside the repo | `h3: fix README linking a contract outside the repository` | `scripts/test-doc-links.sh` (now in `make host-test`): `FAIL README.md: ../contracts/mx_dot.md is outside the repository` | the contract is copied into the repo as `contracts/mx_dot.md` (identical to the portfolio copy); README links it. All in-tree `contracts/mx_dot.md` references now resolve |

No finding was judged wrong.

## Round 1: independent review (`docs/review/independent-review.md`, HEAD 664d20a)

Fixes made on 2026-11-25, one commit per finding (`h3: fix ...`), plus `h3: fix stall_inflight test missing the C
backend's short in-flight window` (the I1 test rework). Each testable finding got a test that failed before the fix.
Numbers in this round's text (50 ms probe, ~530 ms stall reset) were superseded by round 2's m2 fix.

| Finding | Commit subject | Test that failed first | Fix |
|---|---|---|---|
| I4 checkout location | `h3: fix devbox steps only working from the original checkout location` | `scripts/test-relocatable.sh` (worktree under `build/`, `make host-test rtl-test`): failed with `exec: "rtl-backend/build.sh": no such file or directory` and left a root-owned `build/mxcore-accel/` | `devbox/run.sh` mounts the checkout at its own absolute path and H1 read-only at its path; `scripts/h1-path.sh` finds H1 next to the *main* checkout (`git rev-parse --git-common-dir`), `$MXCORE_H1` overrides; `check-all.sh` builds the RTL `rtl-lib=` path from `$PWD`; `fetch-sources.sh` can take sources from another checkout (`MXCORE_SOURCES`). Same test then: `PASS (checked 101283 mismatches 0)` |
| I1 stall in flight | `h3: fix stalled in-flight job reset only after two timeout periods` | new guest test `test_stall_inflight.sh`: before the fix, an extension was granted 488 ms after the device stopped (see "I1" below) | the timeout handler extends a job only if `PROGRESS` moves during a 50 ms probe taken at the timeout (`MXCORE_PROGRESS_PROBE_MS`), not if it moved since `run_job`; the `run_job` baseline is gone |
| I3 stress cannot fail | `h3: fix stress test passing without any fault reaching recovery` | the author's last RTL log already fails the new assertion: `resets +0, 0 -ETIMEDOUT` with 25 stalls (`out/serial-rtl-kasan.log` before this work) | stalls are now 100–1300 ms; with at least one stall of >= 800 ms the test requires `resets > 0` and `-ETIMEDOUT > 0`, and with any IRQ-drop window `lost irqs > 0` |
| I2, I5 stale / unbacked numbers | `h3: fix results quoted from logs that no longer exist` | — (documentation) | every guest number re-measured by the final `check-all.sh --clean` run below; docs cite `out/serial-<run>.log` and the command |
| M1 vector naming | `h3: fix H1 vectors described as RTL vectors` | — | README and backends.md name H1's Python reference model as the source of expected values |
| M2 kmemleak skip | `h3: fix kmemleak check passing silently when kmemleak is unavailable` | not testable on the host (guest-only shell; both kernels have kmemleak) | `check_kmemleak` fails when `/sys/kernel/debug/kmemleak` is not writable |
| M3 splat grep | `h3: fix splat check missing hung tasks, GPFs, Oopses, UBSAN and RCU stalls` | `scripts/test-check-serial.sh` (now part of `make host-test`): 5 of 14 cases failed (hung_task, gpf, oops, ubsan, rcu_stall) against the old patterns, moved unchanged into `scripts/check-serial.sh` | patterns added; `run-vm.sh` calls `scripts/check-serial.sh` |
| M4 C backend checks plumbing | `h3: fix docs not saying the C-backend guest GEMM checks test plumbing only` | — | paragraph under "Bit-exactness" in `docs/results/backends.md` |
| M5 old H1 pin | `h3: fix RTL backend pinned to an older H1 mx_dot than H1's final` | — (verification gap) | pinned H1 `3e73790` (H1's final, whose `mx_dot.sv` equals H1's current HEAD; vectors unchanged since `2c92d21`). `make rtl-test`: `checked 101283 mismatches 0`; qtests and the RTL guest run in the final run below use it |
| M6 `~/Desktop` paths | `h3: fix docs naming the original checkout location` | — | `docs/plan.md` uses `<portfolio>`; README explains how H1 is found |
| M7 lost IRQ count | — | — | judged not a bug, see below |
| (reproduction table) extensions not checkable | `h3: fix max-GEMM timeout extensions not visible in any log` | — | `mxgemm_test small|max` prints `timeout extensions +N, resets +N` and fails if a healthy job caused a reset |

## I1

The bug: `run_job` saved `PROGRESS` as a baseline and the timeout handler extended the job if `PROGRESS` differed
from it. A job that computed for a while after `run_job` and then stalled therefore always got one extension, so it was
reset after two periods (~1 s) instead of one.

The test (`test_stall_inflight`, `tests/guest/test_stall_inflight.sh`) sets `x-fault-delay-ms 300` and queues two small
jobs (`mp3`). The device starts the second job when the first completes, after the driver's `run_job` ran, so
`PROGRESS` moves after the baseline. That happens to every queued job, and to every job with `backend=rtl`. Once the
first job completes, the test sets `x-fault-stall` while the second job is computed but held. It fails if an
extension is granted more than 100 ms after `PROGRESS` last moved, or if the reset comes more than 800 ms after the
device stopped.

The first version of the test used one `max` job. That version could not fail for the right reason with
`backend=c`: the C backend computes inline in the doorbell write, so the job finished before the stall reached the
device. A single C job also computes before `run_job` reads the baseline, so it never hit the bug. The test was
reworked as described above (`h3: fix stall_inflight test missing the C backend's short in-flight window`).

| Driver | Result (KASAN kernel, `backend=c`, `scripts/run-vm.sh --kernel kasan --tests test_stall_inflight.sh`) |
|---|---|
| before the fix (worktree at `5c150d8`, the I4 commit) | FAIL: `timeout extension granted 488 ms after the device stopped making progress` (`out/serial-stall-inflight-prefix.log`); in a second run with a pre-fix module (built 2026-11-24): stall set at 315 ms, `PROGRESS` last moved at 302 ms, extension at 805 ms, reset at 1308 ms (993 ms after the device stopped) |
| after the fix | PASS: stall set at 322 ms, `PROGRESS` last moved at 302 ms, reset at 865 ms, **543 ms** after the device stopped, `extensions +0` (`out/serial-stall-inflight-fixed.log`) |

The 43 ms over one period is mostly the 50 ms probe. In the final run below, the test also passes with KCSAN and with
`backend=rtl`.

Side finding: the main checkout's `build/linux-*` and `build/qemu` trees had been configured under the old `/work`
mount. After I4 they no longer built (`/work/.../Makefile: No such file or directory`). I ran the build steps by hand
without stopping on that error, so an old module was packed into the initramfs: that is the second pre-fix run
above. The trees were removed and rebuilt. A fresh checkout or
`check-all.sh --clean` (as in the final run) is not affected.

## M7: `lost irqs +42` with 39 IRQ-drop windows is expected, not a misclassification

The stress test's "39 irq drops" counts *windows*, not dropped interrupts. While `x-fault-drop-irq` is on, the device
keeps executing the ring and sets `IRQ_STATUS.DONE` for every job it finishes without raising the MSI
(`patches/qemu/0001-...patch`, `mx_finish`). Nothing retires those jobs until the oldest one's 500 ms timeout: the
handler then retires everything up to `COMPLETED_SEQ` and counts **one** lost IRQ. A window lasts 200–800 ms
(`usleep(200000 + rand % 600000)`), so a window longer than about one period can produce a second timeout and a
second count, and a short window can produce none (the first completion after the window raises an MSI that retires
the silent ones without a count). Up to two counts per window gives a range of 0–78 for 39 windows; 42 is inside it.
The race the review suspects (a timeout firing while a real MSI is pending but its IRQ thread has not run yet) can in
principle also be counted, but it needs a job to finish within the instant its 500 ms timer expires.
`test_lost_irq` (five jobs, one dropped IRQ) requires `lost_irqs` to rise by exactly 1, so none of its normal
completions is counted, and it passes in every suite of the final run below.
Changing code for this would only make the counter's name more precise, so no change was made.

## Final regression (round 2)

Run on 2026-11-25 at commit `c43373e` (the last code commit; later commits change only `README.md`, `docs/` and
`STATUS.md`) in a clean detached worktree, which was removed afterwards (`git worktree remove --force build/fix-wt`;
`git worktree list` shows only the main checkout). Commands, from the main checkout:

```
git worktree add --detach build/fix-wt HEAD
env MXCORE_SOURCES=<main checkout>/third_party build/fix-wt/scripts/check-all.sh --clean
```

`MXCORE_SOURCES` makes `fetch-sources.sh` clone QEMU from the main checkout's repository and copy its Linux tarball
instead of downloading them; since m5 both are checked against the pinned hashes. Summary in `out/fix-wt-check.log`,
step logs in `out/fix-wt-check/`, serial logs copied to `out/serial-c-kasan.log`, `out/serial-c-kcsan.log`,
`out/serial-rtl-kasan.log`, `make rtl-test` output to `out/rtl-test-fix-wt.log`.

**Result: `check-all: PASS`, all 20 steps ok:** fetch-sources, devbox, host-test, ref-vs-h1, rtl-backend, rtl-test,
qemu, qtest-c, qtest-rtl, kernel-kasan, kernel-kcsan, driver-kasan, driver-kcsan, guest-tests and, per suite,
initramfs + vm for c-kasan, c-kcsan and rtl-kasan. Step times add up to about 12 minutes.

| Check | Result |
|---|---|
| host-test | `PASS: 6000036 checks, 0 failures`; sample.vec `checked 7 mismatches 0`; `test-check-serial` 14/14, `test-guest-kmemleak`, `test-doc-links`, `test-fetch-sources` PASS |
| ref-vs-h1 (H1 `3e73790`) | `checked 101276 mismatches 0 parse-errors 0` |
| rtl-test | `checked 101283 mismatches 0 parse-errors 0`; 2,183 ns isolated / 1,012 ns streamed |
| qtests | 6/6 C, 5/5 RTL |
| guest suites | 13/13 tests ok in each of C/KASAN, C/KCSAN, RTL/KASAN; `MXCORE-TEST: PASS`; no splats; no `BUG: KCSAN` line; `kmemleak clean` 4x per run (probe, close_queued, kill_inflight, stress) |
| `test_pause_at_timeout` | finished at 600 ms, status 0, 0 resets (all three) |
| `test_stall_inflight` | reset 713 / 690 / 717 ms after the device stopped, 0 extensions |
| `test_reset_while_waiting` | guilty `-ETIMEDOUT` at 723 / 727 / 724 ms, replayed job ok 4 / 14 / 10 ms later |
| `test_stress_mixed` | C/KASAN 7,938 ok, 7 stalls >= 800 ms, 8 resets, 7 `-ETIMEDOUT`, 38 lost IRQs; C/KCSAN 7,116 ok, 9 resets, 39 lost; RTL 2,704 ok, 9 resets, 7 `-ETIMEDOUT`, 36 lost IRQs |
| max GEMM | bit-exact, 0 resets; C 372.2 / 338.2 ms, RTL 9,037.7 / 9,100.0 ms with 17 / 17 timeout extensions |

The host was shared with other work (load average 14-25 by `uptime` right after the run), so wall times differ from
round 1's run; README and `docs/results/` now quote this run and its command.

## Final regression (round 3)

Run on 2026-11-25 at commit `bf715ae` (all round-3 code, test and doc fixes; later commits change only `README.md`,
`docs/` and `STATUS.md`, to add this run's numbers) in a clean detached worktree, created fresh for the run and
removed afterwards (`git worktree remove --force build/fix-wt`, `git worktree prune`; `git worktree list` shows only
the main checkout). Commands, from the main checkout:

```
git worktree add --detach build/fix-wt HEAD
env MXCORE_SOURCES=<main checkout>/third_party build/fix-wt/scripts/check-all.sh --clean > out/wt2-check.log
mv build/fix-wt/out out/wt2
scripts/summarize-run.sh out/wt2/check out/wt2 out/wt2-check.log "R3: bf715ae (final)"   # appended to docs/results/runs.md
```

**Result: `check-all: PASS`, all 20 steps ok** (kernels 196 s / 172 s, guest suites 100 / 100 / 116 s). Full result
lines: R3 in `docs/results/runs.md`.

| Check | Result |
|---|---|
| host-test | `PASS: 6000036 checks, 0 failures`; sample.vec 7 / 0; `test-check-serial` 19/19, `test-guest-kmemleak`, `test-doc-links`, `test-fetch-sources` PASS |
| ref-vs-h1 (H1 `3e73790`) | `checked 101276 mismatches 0 parse-errors 0` |
| rtl-test | `checked 101283 mismatches 0 parse-errors 0`; 1,730 ns isolated / 936 ns streamed |
| qtests | 6/6 C, 5/5 RTL |
| guest suites | 13/13 ok in each of C/KASAN, C/KCSAN, RTL/KASAN; `MXCORE-TEST: PASS`; no splats; `kmemleak clean` 4x per run |
| KCSAN | one report, `__synchronize_hardirq / handle_irq_event` (8250 `synchronize_irq` on serial close vs. the UART IRQ, which interrupted the idle task): core IRQ/serial code, listed as `other`, run passed. This is the race of round-2 recheck I-1 again, now classified correctly |
| `test_pause_at_timeout` | 602 / 601 / 601 ms, status 0, resets +0, timeout handler +1, finished during probe +1 |
| `test_stall_inflight` | 692 / 709 / 713 ms after the device stopped, 0 extensions |
| `test_reset_while_waiting` | guilty `-ETIMEDOUT` at 744 / 757 / 726 ms, replayed job ok 25 / 6 / 20 ms later |
| `test_stress_mixed` | C/KASAN 5,741 ok, 8 resets, 34 lost IRQs; C/KCSAN 5,403 / 8 / 36; RTL 2,664 / 9 / 37; 5 stalls >= 1000 ms each, all asserts passed |
| max GEMM | bit-exact, 0 resets; first run C 757.2 ms (KASAN) / 682.1 ms (KCSAN), RTL 10,069.9 ms with 19 extensions |

Host load average 29-39 by `uptime` right after the run. R3's values were inside the ranges set from R0-R2 except
`test_lost_irq` 509 ms (range now 501-509), C/KASAN `max` 757 ms and `small` 1.8 ms (`backends.md` ranges widened)
and RTL/C 13× (README); those docs were updated in the commit after this run.

## Fix run before round 4

R5 is `scripts/check-all.sh --clean` at `03bf083` (started 2026-11-26T16:10:08Z, finished 2026-11-26T16:21:21Z,
`check-all: PASS`). Its result lines are the R5 section of `docs/results/runs.md`. The archive is
the build host's R5 evidence archive (outside the repository).
RR-* are findings of `docs/review/refactor-review.md`; m-3 to m-7, C-1 and I-1 here are the round-3 recheck's
(`docs/review/recheck.md` as committed in `ff8c7e6`), not the round-2 items of the same names further up.

| Finding | Commit(s) | Test | Evidence |
|---|---|---|---|
| RR-I2 | `6165979`, `1a02b69`, `5cdbb83`, `66dc4e3` | `hang_under_load`, `error_under_load`, `hang_after_nohang` | R5: guilty `-EIO` at 722 / 728 / 722 ms with 15 pushes; device error at 9 / 4 / 12 ms with `error_resets` +1; after a lost-interrupt no-hang, 534 / 535 / 660 ms with 5 pushes. All inside the tests' limits |
| RR-m6 | `d786d7d` | qtest `fault_error`; `error_under_load` | R5 qtest `ok 12 /x86_64/mxcore-accel/fault_error` on C and RTL; the error-under-load lines above |
| RR-m11 | `b610925` | `gemm_extremes` | R5, each suite: `bit-exact, 24 elements, nan 10 inf 2 subnormal 3 negzero 0 zero_from_negzero 1` |
| RR-m12 | `b610925` | `shared_bo_offsets` | R5, each suite: `bit-exact, 2 submits with non-zero offsets` |
| RR-m13 | `61e2427` | host element-order check in `make host-test` | R5 `PASS: 6000036 checks, 0 failures` |
| RR-m18 (script part) | `8630945` | `scripts/test-check-serial.sh` | R5 `test-check-serial: PASS`. The guest kernel config is still open (below) |
| RR-m19 | `715a5c1`, `b610925` | `uapi_negatives` | R5, each suite: `11 negative cases ok, minimum shape ok` |
| m-3 | `cd9053b` | documentation | README and `docs/results/` say the ranges are observed min-max over R0-R5, not bounds, and that out-of-run values exist. The round-4 acceptance moved the list of those values to `docs/results/runs.md`, "Values outside the R0–R5 ranges", and completed it |
| m-4 | `66dc4e3` | `pause_at_timeout` | a late or cancelled timeout work now fails with that reason. R5 finished at 601 / 601 / 600 ms, handler +1, finished during probe +1, in all three suites |
| m-5 | `8630945` | `scripts/test-check-serial.sh` | an open KCSAN report is classified when the next `BUG: KCSAN` header arrives. R5 `test-check-serial: PASS`. R5's C/KCSAN serial log has no `BUG: KCSAN` line |
| m-6 | `9b71ce3`, `95bb322`, `03bf083`, `d1243be` | `scripts/test-guest-kmemleak.sh`; stress one reset per frozen long stall; `scripts/summarize-run.sh` | R5 `test-guest-kmemleak: PASS`. Each R5 stress line has 5 frozen long stalls and 5 resets before release. The R5 qtest blocks in `docs/results/runs.md` name `qtest-c.log` and `qtest-rtl.log` and keep `/x86_64/mxcore-accel/fault_error`. Host verdicts with digits, `check-*` and `skip` lines, and leading-FAIL per-case lines are kept (H3-WP06 review F1); the re-rendered R5 block in `docs/results/runs.md` is the evidence |

Round-3 C-1 (`2405ba2`) and I-1 (`72a9f3f`) were closed in the refactor. R5 still holds them: `test-doc-links: PASS`
and `check-all: PASS`, and `kill_inflight` logged 8 jobs on the ring in all three suites.

Still open, one reason each:

| Finding | Why it stays open |
|---|---|
| RR-m1, RR-m36 | a per-file job cap or BO budget would change SUBMIT and BO_CREATE errors |
| RR-m3 | WAIT on another file's seq returns 0 immediately, and a WAIT restarted after a signal starts its relative `timeout_ns` again; changing either is a uapi behaviour change |
| RR-m4 | fence-init form, lifetime-sensitive, practically unreachable wrap |
| RR-m10 | C backend under BQL |
| RR-m18 (kernel config) | the guest kernel still has no hung-task, soft-lockup or UBSAN detector |
| RR-m24 | the RTL backend ABI is still declared three times |
| RR-m27 | the QEMU build still downloads meson subprojects |
| RR-m37 | sparse is not in the devbox, and gcc does not check `__le32` |
| RR-m40 | the guest has no `FAILSLAB` or `FAIL_PAGE_ALLOC` |
| RR-m41 | QEMU is still built without ASan, UBSan or TSan |

## Round 4: final acceptance

The round-4 acceptance re-ran the whole gate from a clean worktree at `c3ccf15` (run A4 in `docs/results/runs.md`,
`check-all: PASS`), reviewed the tree independently, had its own commits reviewed again, and fixed what it found:

| Commit | What |
|---|---|
| `aebd477` | the docs named the run archives by an absolute path in the build host's home directory (its user name); now `<portfolio>/...`, and `scripts/test-no-host-paths.sh` in `make host-test` fails on such paths. Git history still holds them (commits `b394f8b`, `cd9053b`); removing them there needs a history rewrite before publishing, which is the owner's decision |
| `5098efc` | `kill_inflight` (round-3 I-1) requires the victim's jobs to be still on the ring after the victim exited, then to complete with no reset; `reset_while_waiting` requires both jobs on the ring before the reset. Mutants that let the jobs drain before the kill, or bring the second job in after the reset, fail the new tests and pass the old ones |
| `2588def` | `check-all.sh` fails when the RTL guest suite or the RTL qtests ran on another backend |
| `c30becf` | the `job_timeout_ms` description names the drm_sched timeout and the probe again (RR-m33 had regressed), `docs/design.md` explains the two triggers, and `docs/review/refactor.md`'s RR-m33 row notes the regression |
| `63c7c08`, `67988ec` | doc corrections: out-of-range values from other runs collected in `docs/results/runs.md` with the A4 block; run dates and R1's provenance; `error_under_load`'s start point; the nine fault scripts and the missing hung-task detector in `faults.md`; what `gemm_extremes` cannot see; host RTL ranges, without a value whose log was not kept; `x-fault-stall` across reset and the RCiEP in `device.md`; H1 described in the README requirements and `docs/design.md` in its doc list; round labels, m-3's commit and RR-m3's restart half in this file |
| the commit that adds this table | from the review of the commits above: `kill_inflight` holds the bystander back and also requires the driver to still hold the victim's unfinished jobs (ring list, job objects, buffers) after the victim exited; the `job_timeout_ms` text and `design.md` say that a device error or used-up extensions reset without the probe, that the probe runs to its end, and when the watchdog clock starts; `test-no-host-paths.sh` also catches a user name at the end of a path and in files under hidden tool directories; the C qtest step pins `MXCORE_QTEST_BACKEND` empty; corrected numbers and round-3 citations |

The Minor findings the acceptance left open are listed in its report, which is `docs/review/recheck.md` once the
round is recorded (the round-3 report is kept as `docs/review/recheck-round3.md` then).
