REVIEW: DONE
VERDICT: NOT-READY

# Recheck round 3: mxcore-accel (H3), HEAD d9dd2a0

Reviewer: a fresh independent reviewer, who wrote none of the code, the independent review, the round-1 and round-2
rechecks (`docs/review/recheck-round1.md`, `recheck-round2.md`) or the fixes (`docs/review/fix-notes.md`).
Date: 2026-11-25, host home-ubuntu, load average 14-36 during the run.

## Why NOT-READY

1. **At HEAD, the headline regression fails at step 3** (C-1). `scripts/check-all.sh --clean` from a clean worktree
   at d9dd2a0 stopped at `host-test`: `test-doc-links` fails because `docs/results/runs.md:14` names
   `docs/review/recheck.md`, which d9dd2a0 renamed to `recheck-round2.md`. So the README "Try it" claim is false at
   HEAD. The fix round's final run (R3, bf715ae) passed only because the file still had its old name then.
2. **A fault test can pass without testing what it claims** (I-1). `test_kill_inflight` claims to "SIGKILL a
   process with 8 jobs on the ring", and `faults.md` says 8. But 3 of the 9 recorded guest runs logged
   `killed with 0 jobs on the ring`, and nothing asserts the count.

With a scratch copy of the renamed file put in the worktree only (untracked, not committed), the whole regression
**passed**: `check-all: PASS`, 20/20 steps, about 10.4 min. Every claim in README and `docs/results` was reproduced,
apart from two values just outside the documented observed ranges (table below). The round-2 Important finding
(KCSAN filter) is fixed and reproduced.

Note: committing this file creates `docs/review/recheck.md` again, so `test-doc-links` will pass after this commit,
but only by accident. The citations at `runs.md:14` and `fix-notes.md:3` will then point at this round-3 document,
not at the round-2 reproduction table they mean. C-1 stays open until those citations are corrected.

## Open findings

### Critical

**C-1. `check-all.sh --clean` fails at HEAD d9dd2a0 (`host-test` / `test-doc-links`).**
`docs/results/runs.md:14` cites `` `docs/review/recheck.md`, "Reproduction table" `` for R1. Commit d9dd2a0
("review: keep recheck round 2") renamed that file to `docs/review/recheck-round2.md` and changed nothing else.
`scripts/test-doc-links.sh` checks backticked `.md` paths in `docs/results/*.md`, so `make host-test` exits 2 and
`check-all.sh` stops. `docs/review/fix-notes.md:3` has the same stale name, but test-doc-links does not scan that file.
The fix-notes premise "later commits change only README.md, docs/ and STATUS.md" is not enough on its own: a
docs-only commit can break `host-test`, so the regression has to be re-run after the last commit.
Repro: `git worktree add --detach build/x d9dd2a0 && env MXCORE_SOURCES=$PWD/third_party build/x/scripts/check-all.sh --clean`
→ `host-test FAIL (1s)`, `FAIL docs/results/runs.md: docs/review/recheck.md does not exist`, `test-doc-links: FAIL`,
`make: *** [Makefile:12: host-test] Error 1`. A second, independent run got the same result from `make host-test`
on the main checkout. Fix direction: point both citations at `recheck-round2.md`, then re-run the full regression.

### Important

**I-1. `test_kill_inflight` does not check that jobs were in flight, and `faults.md:57` overstates it.**
`tests/guest/mxgemm_test.c:755` reads debugfs `inflight` after the victim's pipe write and only prints it
(`:769-770`). The header comment (`:13`) says "SIGKILL a process with 8 jobs on the ring". `docs/results/faults.md:57`
says "victim killed with 8 jobs on the ring ... same | same" for all three suites of R2. But `docs/results/runs.md`
records `killed with 0 jobs on the ring` at `:283` (R2 RTL, the very run that table shows), `:357` (R3 C/KASAN) and
`:382` (R3 C/KCSAN). In those runs the jobs were not on the ring yet when the kill came (they were still queued in the
scheduler, or the device had already taken them), so the "kill with hardware in flight" path was not exercised and
the test still passed. This run had 8 in all three suites, so the problem is intermittent. Repro:
`grep -n 'kill_inflight: killed' docs/results/runs.md` → 6 lines with 8 and 3 with 0. Fix direction: wait until
`inflight` > 0 (or the expected 8) before the kill and assert it, then correct `faults.md:57`.

### Minor

- **m-1. Run provenance is worded wrongly.** `README.md:23-25` says the R0-R3 runs are "each `env MXCORE_SOURCES=...`,
  plus the recheck's run at `ebfb339`". But R1 *is* the recheck's run at ebfb339, so it is counted twice, and it used
  network sources (`runs.md:14`, `recheck-round2.md:12`). That contradicts `runs.md:8-9`. `faults.md:61` repeats the
  double count.
- **m-2. Small factual slips in faults.md / backends.md.** `faults.md:69`: "R0 and R1 used 800 ms (7 long stalls per
  run)", but R0 C/KCSAN had 8 (`runs.md:131`, `22 stalls (8 >= 800 ms)`). `faults.md:109-110`: "five test scripts", but
  six fault scripts exist (`test_pause_at_timeout.sh` is missing from that list, though it has its own row at `:56`).
  `backends.md:50` credits `1,234 / 2,676 ns` to "the recheck". That value is from round 1. R1's own value,
  1,180 / 2,591 ns, is missing from the list.
- **m-3. Two documented observed ranges were exceeded in this run.** RTL stress gave 2,842 jobs ok (README:20 says
  2,434-2,704), and the RTL replayed job finished 3 ms after the guilty one (731 → 734 ms; README:21 says 4-26 ms). The
  docs say these are observed ranges, not bounds, and both values are benign (more throughput, faster replay). Widen
  the ranges or say "e.g.".
- **m-4. `pause_at_timeout`'s new assert adds a small timing-dependent failure mode.** `mxgemm_test.c:694` needs
  `timeout handler +1` and `finished during probe +1`. If the scheduler's timeout work runs more than about 100 ms late
  on a loaded host, the job is already signalled (calls 1, probe 0) or the timeout is cancelled (calls 0). The test
  then dies with "nothing tested", which is a false failure, not a false pass. It did not happen here (600 ms ×3), or in
  R2/R3. This is the price of closing round-2 m-3. A clearer message would help.
- **m-5. The KCSAN classifier drops a truncated report when another report follows it.** `scripts/check-serial.sh:15`
  resets the state on each `BUG: KCSAN:` line without printing an open report, and the `END` rule (`:20`) covers only
  the last one. So the `:14` comment "still classified at the end of the log" is true only for the final report. The
  case is hard to reach: KCSAN prints each report atomically, so this needs a corrupted serial log. A second reviewer
  built 13 adversarial report shapes (CRLF, unknown origin, `<IRQ>` markers, `asm_sysvec_*`, driver frame in the IRQ
  handler, driver frame in the other task, a header naming mxcore) and found no other false negative.
- **m-6. Weak host tests (not introduced by round 3).** `scripts/test-guest-kmemleak.sh:16-18` has no leak-present
  case, and `tests/guest/kmemleak.sh:10-11` truncates the fake file with `echo scan`, so a leak grep that can never
  match would still pass `host-test`. The guest runs do exercise the real file. The stress check
  (`mxgemm_test.c:911-913`) still needs only "some reset" when long stalls happened, not a reset for each stall of
  1000 ms or more. The comment at `:871` reads stronger than that. `scripts/summarize-run.sh:15,24` drops per-case
  `FAIL` lines and file names, so the qtest blocks in runs.md are unlabeled. The overall `check-all:` line is kept,
  so a failed run cannot pass as a passing one.
## Earlier findings: status

| Finding | Status | Evidence (this recheck) |
|---|---|---|
| I1 stalled in-flight job reset after 2 periods | Fixed, reproduced | `stall_inflight`: 724 / 709 / 725 ms after the device stopped, `extensions +0` (C/KASAN, C/KCSAN, RTL) |
| I2 faults.md stale | Fixed, with I-1 and m-2 | table names run R2. Its `kill_inflight` RTL cell is wrong (I-1) |
| I3 stress cannot fail | Fixed, reproduced (assert still coarse, m-6) | 21-22 stalls (5 ≥ 1000 ms), resets +8 / +9 / +9, all asserts passed |
| I4 checkout location | Fixed, reproduced | whole regression from `build/recheck-wt` |
| I5 numbers without artifacts | Fixed | runs.md holds result lines. This run's values were compared with them |
| M1 vector naming | Fixed | README:13 |
| M2 kmemleak skip | Fixed, reproduced | `test-guest-kmemleak: PASS`; `kmemleak clean` ×4 per guest run (host test weak, m-6) |
| M3 splat grep | Fixed, reproduced | `test-check-serial: PASS` (19 cases) |
| M4 C backend tests plumbing | Fixed (doc) | `backends.md` "Bit-exactness" |
| M5 old H1 pin | Fixed, reproduced | `rtl-backend: ... (H1 3e73790, ARCH=1, Verilator 5.020)`, 0 mismatches |
| M6 `~/Desktop` paths | Fixed | `git grep -nE '/home/\|Desktop\|hw-portfolio' -- . ':!docs/review'`: none (older commits in history still have them, which is harmless) |
| M7 lost IRQ > windows | Reasoning accepted | 37 / 36 / 36 lost for 36 / 35 / 36 windows. `test_lost_irq` resets +0 |
| r1-m1 test_probe kmemleak | Fixed, reproduced | `probe: kmemleak clean` in every serial log |
| r1-m2 brief pause resets healthy job | Fixed, reproduced | `pause_at_timeout ... 600 ms, status 0, timeout handler +1, finished during probe +1, resets +0` ×3 |
| r1-m3 "H1's final" | Fixed | `docs/versions.md` |
| r1-m4 host RTL timing | Fixed, reproduced | 1,081 ns streamed / 2,057 ns isolated, inside 0.9-1.2 / 1.7-2.7 µs |
| r1-m5 `MXCORE_SOURCES` skipped Linux hash | Fixed, reproduced | `test-fetch-sources: PASS` |
| r1-m6 links outside repo | Fixed, **regressed** | the link checker works, and it is what catches C-1 |
| r2 I-1 KCSAN filter blames driver | **Fixed, reproduced** | the round-2 failing log `build/recheck-logs/serial-c-kcsan-run1.log` now gives `other ... __synchronize_hardirq / handle_irq_event`. Emulating the old awk shows the new test cases fail on it (`kcsan_irq_interrupted`/`kcsan_sysvec_interrupted` OURS, `kcsan_driver_header` unclassified). This C/KCSAN run had 0 KCSAN reports |
| r2 m-1 one-run ranges | Fixed, with m-3 | ranges are min-max over the runs; 2 values here fell outside them |
| r2 m-2 cited logs ignored | Fixed | `docs/results/runs.md` + `scripts/summarize-run.sh` |
| r2 m-3 pause_at_timeout vacuous | Fixed, reproduced | counter asserts present and +1/+1. The fix round's mutant (timeout 1000 ms) fails per runs.md. Side effect: m-4 |
| r2 m-4 stress slack | Fixed | `ST_LONG_STALL_US` 1000000; the branch is still exercised (5 long stalls per run, fixed seed) |

## Problems the fixes introduced: checked

- `timeout_calls` / `probe_finished` (`driver/mxcore_reset.c:87,121`): placement is correct. The entry count includes
  the unplugged path, and probe_finished is counted only on the NO_HANG return. The 4×4×64 job never gets an extension,
  so `calls == 1` cannot fail on one. The only side effect is m-4.
- New KCSAN awk: no realistic false negative (m-5 is the one corner). The skip state resets at each access header and
  each new report.
- d9dd2a0 (the round-2 file rename) broke the regression (C-1). This is the one regression introduced since the fixes.

## Hygiene

- Commit trailers: all 47 commits (one ref, no stashes, no remote) checked with `git log --all --format=%B`. No
  `Co-Authored-By`, "Generated with" or `Signed-off-by` lines. Author and
  committer are always `simon-jd` with a GitHub noreply address.
- Secrets: `git grep -I -i` of HEAD and `git log -p --all` for private keys, `ghp_`, `github_pat_`, `sk-`, `AKIA`,
  `xox`, bearer, api key, password, secret, token, credential, `.env`: only hits are the earlier reviews describing
  their own greps. No `/home/`, local user name, real hostname or personal e-mail in HEAD or history. The largest tracked
  file (and largest blob ever) is a 40 KB QEMU patch. Nothing ignored is tracked, and `out/`, `build/`, `third_party/`
  and `core*` were never committed. The untracked core dump `core.18` in the main checkout is still covered by `.gitignore`.

## Reproduction table

Run from a clean detached worktree `build/recheck-wt` at d9dd2a0:
`env MXCORE_SOURCES=<main checkout>/third_party scripts/check-all.sh --clean`. Run 1 as-is: FAIL at host-test (C-1).
Run 2 with a scratch untracked `docs/review/recheck.md` (copy of recheck-round2.md) in the worktree: `check-all: PASS`.
R = reproduced; R~ = reproduced, value outside the documented observed range; X = contradicted.

| Claim (source) | Command | Result |
|---|---|---|
| `check-all.sh --clean` passes from a clean checkout (README "Try it") | as above | **X** at HEAD (C-1). R with the scratch file: 20/20 steps ok |
| ~10 min on a 32-thread host (README:44) | step times summed | **R**: about 621 s (kernels 143 + 111 s, guest 95 / 97 / 113 s) |
| Pinned sources / H1 pin (docs/versions.md) | `fetch-sources`, `rtl-backend` | **R**: hash checks pass, `H1 3e73790, ARCH=1, Verilator 5.020` |
| C ref vs H1 vectors 101,276 / 101,276 (README:13) | `scripts/check-ref-vs-h1.sh` | **R**: `checked 101276 mismatches 0 parse-errors 0` |
| C ref vs host-double oracle 6,000,036 / 0 (README:14) | `make host-test` | **R**: `PASS: 6000036 checks, 0 failures`; sample 7/0; test-check-serial, test-guest-kmemleak, test-doc-links (run 2 only), test-fetch-sources PASS |
| RTL 101,283 / 101,283 (README:15) | `rtl-backend/build.sh && make rtl-test` | **R**: `checked 101283 mismatches 0`, 405,185 cycles |
| Host RTL 0.9-1.2 µs streamed / 1.7-2.7 µs isolated (backends.md) | same | **R**: 1,081 / 2,057 ns |
| qtests 6/6 C, 5/5 RTL (README:16) | `scripts/run-qtests.sh` (± `MXCORE_QTEST_BACKEND=rtl`) | **R**: 6 / 5 `ok` |
| KASAN 13/13 C and RTL, no splats, no leaks (README:17) | `scripts/run-vm.sh --kernel kasan` | **R**: 13 `MXCORE-RUN ... ok`, `MXCORE-TEST: PASS`, `kmemleak clean` ×4, each |
| KCSAN 13/13, no reports in driver/DRM/dma-fence (README:18) | `scripts/run-vm.sh --kernel kcsan` | **R**: 13/13, 0 KCSAN reports at all |
| Max GEMM first run 337-870 ms C / 9.0-10.5 s RTL, 13-24×, bit-exact (README:19) | `mxgemm_test max` | **R**: C 433.0 (KASAN) / 423.2 ms (KCSAN); RTL 9,084.7 ms, 17 extensions, 0 resets (21×); all bit-exact. After stress: C 458.6 / 775.9, RTL 8,796.9 ms |
| `small` 0.4-1.8 ms C / 0.4-2.8 ms RTL (backends.md:42) | `mxgemm_test small` | **R**: 0.4 ms C/KASAN, 1.3 ms C/KCSAN, 0.7 ms RTL |
| Stress 5,247-7,938 ok C / 2,434-2,704 RTL; 8-10 resets, 32-39 lost IRQs (README:20) | `mxgemm_test stress 60` | **R** C: 6,766 / 8 / 37 (KASAN), 6,186 / 9 / 36 (KCSAN). **R~** RTL: 2,842 ok (above range, m-3), 9 resets, 36 lost. All asserts passed, kmemleak clean |
| Guilty `-ETIMEDOUT` 723-763 ms, innocent replayed 4-26 ms later (README:21) | `test_reset_while_waiting` | **R** guilty 728 / 729 / 731 ms. Replay gap 15 / 16 ms **R**, RTL 3 ms **R~** (m-3) |
| Mid-flight stall reset 690-734 ms after it stopped (README:21) | `test_stall_inflight` | **R**: 724 / 709 / 725 ms, 0 extensions |
| Healthy job pausing 100 ms at its timeout is not reset (README:21) | `test_pause_at_timeout` | **R**: 600 ms ×3, status 0, handler +1, probe +1, resets +0 |
| lost_irq recovered 501-509 ms without reset (faults.md:62) | `test_lost_irq` | **R**: 501 / 501 / 502 ms |
| kill_inflight: victim killed with 8 jobs on the ring, bystander ok, kmemleak clean (faults.md:57) | `test_kill_inflight` | **R** in this run (8 ×3). **X** in the recorded runs: 0 jobs in 3 of 9 (I-1) |
| R3 numbers in fix-notes "Final regression (round 3)" | cross-check with `docs/results/runs.md` R3 | **R**: match (second reviewer) |

Scratch files (git-ignored) are in `build/recheck3-logs/`: `check-all-run1-headfail.log`, `check-all.log`, and
`wt-out/` (the worktree's `out/`, with serial logs and `check/*.log`). The worktree `build/recheck-wt` was removed and
pruned after this report was written.
