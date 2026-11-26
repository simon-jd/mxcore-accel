REVIEW: DONE
VERDICT: READY

# Final review round 4: mxcore-accel (H3), main 84f06e6863ec

This acceptance was done independently on branch accept/round4 (reading the code, writing and running new tests, fixing what was found); the project's completion checks were then re-run on that branch (passed), and it was merged only after they passed. Date 2026-11-26T19:18:57Z.

## Verdict: READY

I checked the project against its completion standard myself. It meets it.

**The gate passes from a clean worktree.** `scripts/check-all.sh --clean` passed three times, each with 20/20 steps:

| Run | Commit | Time |
|---|---|---|
| A4 | `c3ccf15` (starting commit) | 18:09–18:21Z |
| A4b | `63c7c08` | 18:35–18:47Z |
| A4c | `f6eee82` (this branch's final commit) | 18:55:16Z–19:06:32Z |

Each run covers the host tests, the C and RTL backends against H1's vectors, the qtests, and the guest suites under KASAN (C and RTL) and KCSAN (C).

**Every number traces to a log.** Each README and `docs/results` number traces to a log or to a result line kept in `docs/results/runs.md`. One number whose log was not kept has been removed.

**The docs match the code.** I fixed every mismatch I found, including two that my own first fixes introduced.

**No Critical or Important finding is open.** The one Critical in the tree was an absolute path into the build host's home directory, including its login name, in six doc lines. It is fixed at HEAD and guarded by a new test. Its copies in git history are listed under publication notes.

**Round-3 C-1 and I-1 are closed and verified.**
- C-1: the round-2 citations name `recheck-round2.md`, and `test-doc-links` passes.
- I-1: `kill_inflight` now proves that after the killed process exits, its unfinished jobs are still on the ring and still held by the driver: on its ring list, as job objects, with their buffers. They then complete with no reset. Mutants show the old test could detect neither. In A4c, all three suites logged 8 jobs still held after the victim exited.

## What was checked, and how

**1. Full regressions.** Each used `env MXCORE_SOURCES=<main checkout>/third_party scripts/check-all.sh --clean` in a fresh detached worktree.

A4 reproduced the headline results:
- `PASS: 6000036 checks, 0 failures`
- `checked 101276 mismatches 0` for the C reference against H1 `3e73790`
- `checked 101283 mismatches 0` for the RTL backend
- qtests 13/13 with C and 12/12 with RTL
- 21/21 guest tests in each suite, with no splat, no KCSAN report and no leak

A4's timing values fall inside the published R0–R5 ranges:
- C first max GEMM 357.3 / 349.7 ms
- RTL/C 23×
- C stress 7,335 / 7,429 jobs
- resets 9 / 8 / 9, lost IRQs 38 / 37 / 34
- guilty job 725 ms, replay gap 13–14 ms, mid-flight reset 712–715 ms

A few benign values fell just outside those ranges: RTL first max 8,240.3 ms, RTL stress 2,990 jobs, RTL `error_under_load` 3 ms, `hang_after_nohang` 527 / 528 / 667 ms, and host RTL 893 / 1,636 ns. These are now listed in `docs/results/runs.md` under "Values outside the R0–R5 ranges", together with the A4 result block. A4c's RTL first max was 8,189.5 ms with 15 timeout extensions, the same kind of host-load spread.

**2. Eight review lenses**, each read independently, with two refutation checks for every Critical or Important finding. The lenses: driver concurrency and object lifetime, QEMU device, uapi, test adequacy, number traceability, docs vs code, publication and history, and arithmetic contract.
- Driver: nothing Critical or Important. The refactor's Critical fixes are present and correct.
- QEMU: the patches are byte-identical to the built tree, and the interfaces are consistent.
- Arithmetic: exhaustive probes against exact oracles found 0 mismatches. They covered 4,690,944 rounding cases, 65,536 lane cases and 2,540,676 additions. All guest case files were also recomputed independently in pure Python.

**3. An independent review of this round's own commits.** It found that:
- `kill_inflight` checked only the device;
- my new `job_timeout_ms` text was inaccurate;
- one number was wrong;
- there were several Minor slips.

All are fixed in `033030f` and `f6eee82`, and A4c tested that final code.

**4. My own reading** of the driver, the uapi header, the verdict plumbing, the QEMU reset and worker path, the tests behind each README claim, and the original H3 specification.

## Tests added and fixes made (branch accept/round4)

| Commit | Change | Evidence |
|---|---|---|
| `aebd477` | Home-directory paths replaced with `<portfolio>/...`. New `scripts/test-no-host-paths.sh` in `make host-test`. | Fails on `c3ccf15` (six lines), passes after. |
| `5098efc`, `033030f` | `kill_inflight`: after the victim exits, its unfinished jobs must still be on the ring and held by the driver, then complete with no reset. `reset_while_waiting`: both jobs must be on the ring before the reset. | Passes on all three suites. Three mutants fail the new tests but pass the old assertions: sleep before the kill, a second waiter that arrives after the reset, and a driver that drops ring jobs at file close. |
| `2588def`, `033030f` | `check-all.sh` fails when the RTL guest suite or the RTL qtests ran on another backend. The C qtests run with `MXCORE_QTEST_BACKEND` empty. | New `test-check-all` cases. The old gate passed an RTL suite that ran on C. |
| `c30becf`, `f6eee82` | The `job_timeout_ms` text and `design.md` describe both triggers, the probe, and the cases that reset without a probe. RR-m33 had regressed. | Text only; `checkpatch` clean. |
| `63c7c08`, `67988ec`, `f6eee82` | Doc corrections: out-of-range values, dates and provenance, `error_under_load` timing, fault scripts, hung-task detector, `gemm_extremes` limits, host RTL ranges, an unbacked value removed, `device.md` details, round labels, and citations pinned to `ff8c7e6`. | `test-doc-links` and `test-no-host-paths` pass. |

Round-3 values are no longer cited as `docs/review/recheck.md`. That file becomes this report when the round is recorded, and round 3 is kept as `recheck-round3.md`.

## Open findings (all Minor)

- WAIT can time out up to a jiffy early.
- The uapi header does not list ENODEV and ENOMEM as ioctl errnos.
- Two theoretical races: a stale watchdog fault, and module text running after the last `free_job`.
- The Verilated model is not reset after error 5. This is latent.
- The QEMU patch series cannot be bisected at 0004/0005.
- `hang_after_nohang` has a loose time limit.
- The gate always skips `rtl-test-no-h1`.
- The known-open items in `docs/review/fix-notes.md` remain.

## Notes on publication

**HEAD is clean.** A full-history scan found no secrets. Tracked files contain no home paths or login name, and a test now enforces that. Every commit has one public identity. No binaries were ever committed. The README says what the project is, what was measured and how to reproduce it.

**History was not rewritten.** These are owner decisions before the first push:
- Commits `b394f8b` and `cd9053b` contain absolute paths with the build host's login name. Squashing or re-cutting history before the push would remove them.
- Push only `main`. `--tags` or `--all` would also publish local tags and work branches.

**Other owner calls:**
- There is no LICENSE file.
- H1 (`mxcore`) must be published too.
- `STATUS.md` reads `STATE: RUNNING`.
- There is no hosted CI (RR-m39).

