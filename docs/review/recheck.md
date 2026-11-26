REVIEW: DONE
VERDICT: NOT-READY

# Recheck of the independent-review fixes: mxcore-accel (H3), HEAD 8429710

Reviewer: a fresh independent reviewer, who wrote neither the code, the earlier review (`docs/review/independent-review.md`,
at 664d20a) nor the fixes (`docs/review/fix-notes.md`, 13 `h3: fix ...` commits). Date: 2026-11-25, host home-ubuntu.

## Why NOT-READY

READY requires every claim to be reproduced. **The guest-side and qtest claims were not reproduced in this round.**
The repo scripts (`scripts/check-all.sh`, `scripts/run-vm.sh`, `scripts/run-qtests.sh`) were not run directly in this
round; only `make`, `git` and read-only commands were. The earlier review had the same limit. The scripts were not run
any other way either, for example inside `docker run`. What was reproduced, from a clean worktree `build/recheck-wt` at 8429710, is
`make host-test rtl-test`. That covers every host-side number. Every guest/qtest number in README.md and docs/results
matches the serial logs of the fix round's final `check-all.sh --clean` run (`out/fix-wt-check.log`, `out/serial-*.log`).
That checks consistency, not reproduction.

**No Critical or Important finding is open.** Code review found every earlier Important finding fixed (table below).
To reach READY, a later round should run, from a clean worktree:
`env MXCORE_SOURCES=<main>/third_party scripts/check-all.sh --clean`. It takes about 10 minutes. It should pass, and its
numbers should fall within normal run-to-run variance of the README numbers.

## Open findings

### Critical

None.

### Important

None in the code or the docs. The only blocker is the reproduction gap described above.

### Minor

- **m1. `tests/guest/test_probe.sh:36` still skips its kmemleak check silently** when `/sys/kernel/debug/kmemleak` is
  not writable (`if [ -w ... ]; then ... fi`, no else). The M2 fix covered `check_kmemleak` in `tests/guest/lib.sh:8`
  only. Both kernels do have kmemleak, so today's runs are unaffected.
  Repro: `grep -n kmemleak tests/guest/test_probe.sh`.
- **m2. A loaded host could reset a healthy RTL job.** `driver/mxcore_reset.c:106` extends a slow job only if PROGRESS
  moves during a 50 ms `msleep`. The RTL backend steps in a QEMU worker thread. If the host deschedules that thread
  for 50 ms or more right at a timeout, the driver resets a job that is still making progress. `mxgemm_test.c:216`
  (new) would then fail `max`. This is fail-loud, not silent, and it did not happen at load average ~35 (17/16
  extensions, 0 resets). Possible flakiness, not a wrong result. Repro: none observed. Seen only by reading the code.
- **m3. "H1's final" in `docs/versions.md:14` is out of date.** H1 has moved on since then: H1 HEAD is now `0236f6b`
  (h1p3). `rtl/mx_dot.sv` is identical between `3e73790` and H1 HEAD, and the MXFP4 vectors H3 uses
  (`directed.vec`, `random_s1.vec`) are unchanged. H1's newer vector files are other formats (e4m3/e5m2/fp32_add/tile).
  So the pin stays valid, but "final" no longer is. Repro: `git -C ../mxcore diff --stat 3e73790 HEAD -- rtl/mx_dot.sv vectors`.
- **m4. Re-measured host RTL timing differs from the docs.** `docs/results/backends.md:43-44` quotes 1,181 ns streamed
  and 2,355 ns isolated (from the loaded-host run). This recheck measured 1,234 / 2,676 ns. The number depends on the
  host, and the docs say so. Quote it as host-dependent or as a range.
- **m5. The final regression used `MXCORE_SOURCES`.** That copies the Linux tree from the main checkout without
  re-checking `sha256sums.asc` (`scripts/fetch-sources.sh:273-277`). fix-notes says so openly. A regression that
  backs a resume claim would be cleaner without this shortcut, or with the checksum re-verified on the copied tarball.
- **m6. `README.md:7` links `../contracts/mx_dot.md`, a file outside this repository.** It exists in the portfolio
  directory, but the link breaks if the repo is published on its own. This was already there before the fixes.

### Tests that cannot fail: checked

- `test_stall_inflight` (new) **can fail, and did fail before the fix**: `out/serial-stall-inflight-prefix.log:459-462`
  shows `reset at 1312 ms: 992 ms after the device stopped, extensions +1` → `FAIL: timeout extension granted 488 ms
  after the device stopped`. With the fix: 543 ms, +0 (`out/serial-stall-inflight-fixed.log:459`). Its bound
  (`mxgemm_test.c:649`, lag ≤ 800 ms) separates one period (~530 ms) from two (~990 ms) by about 200 ms on either
  side. That is enough.
- Stress (`mxgemm_test.c:867`) now requires `resets > 0` and `-ETIMEDOUT > 0` when there was a stall of at least
  800 ms, and `lost irqs > 0` when there was an IRQ-drop window. The pre-fix RTL log (`resets +0, 0 -ETIMEDOUT` with 25
  stalls) would fail the first check. The current runs pass with 13 resets each.
- `run_one` (`mxgemm_test.c:216`) now fails if any reset happens during `small`/`max`.
- `scripts/test-check-serial.sh` (part of `make host-test`) reproduced here: 14/14 ok. It includes the 5 patterns M3
  added, plus a KCSAN-in-other-code case that must pass.
- `check_kmemleak` now `exit 1`s when kmemleak is missing. All callers call it at script top level, so the exit
  reaches the test verdict. See m1 for the one place that was missed.

### Problems the fixes introduced: checked

- The driver change (`mxcore_reset.c`) removes `job->progress` and the `run_job` baseline. It probes PROGRESS over
  `msleep(50)` inside `timedout_job` while holding `drm_dev_enter`, then re-checks completion. Sleeping is allowed in
  the scheduler's timeout worker. `drm_dev_unplug` waits at most 50 ms longer. The job is off the pending list for the
  whole handler, so `free_job` cannot race it. No new defect found beyond m2.
- I4 relocation: `make host-test rtl-test` from `build/recheck-wt` worked. It found H1 through `scripts/h1-path.sh`
  (`--git-common-dir`). Afterwards there were no files owned by another user under `build/`
  (`find build -maxdepth 2 -not -user $USER` was empty). Worktree removed and pruned.

## Earlier findings: status

| Finding | Status | Evidence |
|---|---|---|
| I1 stall in flight reset after 2 periods | **Fixed** (code read; guest run NR) | `run_job` baseline removed (`mxcore_job.c`); a 50 ms probe at the timeout (`mxcore_reset.c:104-118`). The new test failed before the fix (992 ms, +1 ext) and passes after (528-543 ms, 0 ext) in fix-wt logs for C/KASAN, C/KCSAN and RTL/KASAN |
| I2 faults.md stale | **Fixed** | `docs/results/faults.md:39-50` matches `out/serial-{c-kasan,c-kcsan,rtl-kasan}.log` line for line (stress 5897/10/13/36, 5353/12/13/35, 2545/10/13/32; reset_waiting 554/611, 556/576, 553/567; lost_irq 502/504/504) |
| I3 stress cannot fail | **Fixed** | see "Tests that cannot fail" |
| I4 checkout location | **Fixed, reproduced** | `make host-test rtl-test` from `build/recheck-wt`: PASS, `checked 101283 mismatches 0` |
| I5 numbers without artifacts | **Fixed** | README/backends cite `out/serial-*.log`. Every number checked against them (table below) |
| M1 vector naming | Fixed | `README.md:13`, `backends.md:16` |
| M2 kmemleak skip | Partly fixed | `lib.sh:8` fixed. `test_probe.sh:36` not (m1) |
| M3 splat grep | Fixed, reproduced | `test-check-serial: PASS` (14 cases) |
| M4 C backend plumbing | Fixed (doc) | `backends.md` "Bit-exactness" paragraph |
| M5 old H1 pin | Fixed, reproduced | rtl-backend built from H1 `3e73790` (`rtl-backend: ... (H1 3e73790, ARCH=1, Verilator 5.020)`), 0 mismatches. See m3 |
| M6 `~/Desktop` paths | Fixed | no `~/Desktop`, `hw-portfolio` or `/home/` in tracked files outside the review docs |
| M7 lost IRQ count | Reasoning accepted | fix-notes' argument (one count per timeout over a drop window, up to two per window of 200-800 ms) agrees with the device/driver code. `test_lost_irq` asserts exactly +1 and passes |
| extensions not visible | Fixed | `small`/`max` print `timeout extensions +N, resets +N` (RTL max: +17 / +16, resets +0) |

## Hygiene

- Commit trailers: all 25 commits checked (`git log --format=%B`). No `Co-Authored-By`,
  "Generated with" or `Signed-off-by` lines. The author is `simon-jd` with a GitHub noreply address on every commit.
- Secrets: the tracked tree (fresh worktree, excluding `build/`) was grepped for api key / secret / password /
  private-key / `ghp_` / `sk-` / `AKIA` / bearer / token patterns, `/home/`, user names and e-mail addresses. No
  hits apart from the review documents' own descriptions of earlier greps.

## Reproduction table

R = reproduced here from the clean worktree `build/recheck-wt` (8429710). NR = not reproduced (scripts not
permitted, see top). Logs = matches the fix round's final regression logs (`out/fix-wt-check.log`, `out/serial-*.log`,
built 2026-11-25).

| Claim (source) | Command | Result |
|---|---|---|
| `check-all.sh --clean` passes from a clean worktree, ~10 min (README:41, STATUS.md, fix-notes) | `scripts/check-all.sh --clean` in `build/recheck-wt` | **NR** (not run in this round). Logs: every step ok, `check-all: PASS`; step times add up to about 12 min |
| C ref vs host-double oracle, 6,000,036 checks, 0 failures (README:14) | `make host-test` | **R**: `PASS: 6000036 checks, 0 failures`; sample.vec `checked 7 mismatches 0` |
| Splat detector flags every class (fix-notes M3) | `make host-test` → `scripts/test-check-serial.sh` | **R**: 14/14 ok, `test-check-serial: PASS` |
| C ref vs H1 vectors 101,276/101,276, H1 3e73790 (README:13, backends:16) | `make rtl-test` (`mxdot_tool` checks `mxdot_ref` against each line's expected value, `mxdot_tool.c:121`) | **R**: 101,283 lines = 101,276 H1 + 7 sample, 0 mismatches. `scripts/check-ref-vs-h1.sh` itself NR |
| RTL backend 101,283/101,283, one-at-a-time and streamed, H1 3e73790 (README:15) | `make rtl-test` (fresh Verilator build) | **R**: `checked 101283 mismatches 0 parse-errors 0`, 405,185 cycles |
| Host RTL 1,181 ns streamed / 2,355 ns isolated (backends:43-44) | same | **R (approx.)**: 1,234 / 2,676 ns. Host-dependent (m4) |
| Works from any checkout location (README:40) | `make -C build/recheck-wt host-test rtl-test` | **R** for the make/devbox path, with no stray root-owned files. `check-all` from a worktree NR (logs: the fix round's run was from `build/fix-wt`) |
| qtests 6/6 C, 5/5 RTL (README:16) | `scripts/run-qtests.sh` (±`MXCORE_QTEST_BACKEND=rtl`) | **NR**. Logs: qtest-c ok, qtest-rtl ok |
| Guest 12/12 KASAN C and RTL, 12/12 KCSAN, no splats, no leaks, no KCSAN reports (README:17-18) | `scripts/run-vm.sh` ×3 | **NR**. Logs: 12 `MXCORE-RUN ... ok` and `MXCORE-TEST: PASS` in each. "kmemleak clean" ×3 per run. No `BUG: KCSAN` line in the KCSAN log |
| Max GEMM 605 ms C / 9.8 s RTL (16×), bit-exact (README:19, backends:38-39) | `mxgemm_test max` | **NR**. Logs: 604.7 / 9,813.2 ms (+17 ext, 0 resets). After stress: 989.6 / 9,160.2 ms (+16). KCSAN C 910.3 ms |
| 4×4×64: 0.5 ms C / 0.9 ms RTL (backends:37) | `mxgemm_test small` | **NR**. Logs match |
| Stress 5,897 C / 2,545 RTL ok, 13 resets, 32-36 lost IRQs (README:20, backends:47-48, faults:50) | `mxgemm_test stress 60` | **NR**. Logs match exactly (KCSAN 5,353 ok, 13 resets, 35 lost) |
| Hang recovery: guilty `-ETIMEDOUT` ~555 ms, innocent replayed 14-57 ms later (README:21, faults:47) | `test_reset_while_waiting` | **NR**. Logs: 554→611, 556→576, 553→567 ms (gaps 57/20/14) |
| Mid-flight stall reset ~530 ms after it stopped (README:21, faults:48) | `test_stall_inflight` | **NR**. Logs: 530 / 528 / 531 ms, 0 extensions. Pre-fix failure in `out/serial-stall-inflight-prefix.log` |
| lost_irq recovered at ~502-504 ms without reset (faults:46) | `test_lost_irq` | **NR**. Logs match |
| Pinned versions (docs/versions.md) | rebuild output; `git -C ../mxcore` | **R** for H1 `3e73790` and Verilator 5.020 (build banner). Guest kernel 7.3.6 / gcc 13.3.0: from log banners only |

Scratch files (git-ignored): `build/recheck-make.log`, `build/recheck-gitlog.txt`, `build/recheck-code.diff`.
The worktree `build/recheck-wt` was removed.
