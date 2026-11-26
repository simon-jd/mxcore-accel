# Fixes for the independent review

Review: `docs/review/independent-review.md` (HEAD 664d20a). There is no `docs/review/recheck.md`. Fixes made on
2026-11-25, one commit per finding (`h3: fix ...`), plus `h3: fix stall_inflight test missing the C backend's short
in-flight window` (the I1 test rework). Each testable finding got a test that failed before the fix.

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

## Final regression

Run on 2026-11-25 at commit `cf65431` (the last code commit) in a clean detached worktree. Command, from the
worktree root:

```
git worktree add --detach build/fix-wt HEAD
cd build/fix-wt
env MXCORE_SOURCES=<main checkout>/third_party scripts/check-all.sh --clean > ../fix-wt-check.log 2>&1
```

`MXCORE_SOURCES` only makes `fetch-sources.sh` copy QEMU v10.2.4 and Linux 7.3.6 from the main checkout instead of
downloading them again. QEMU is cloned from the main checkout's repository at tag `v10.2.4`. The extracted Linux tree
is copied as is, so it is not re-checked against `sha256sums.asc` in this run; the main checkout's download was
checked when it was fetched. The worktree was removed
afterwards. Its summary is in `out/fix-wt-check.log`, and its serial logs were copied to `out/serial-c-kasan.log`,
`out/serial-c-kcsan.log`, `out/serial-rtl-kasan.log` and `out/rtl-test-fix-wt.log`.

**Result: `check-all: PASS`, every step ok:** fetch-sources, devbox, host-test (including `test-check-serial.sh`),
ref-vs-h1, rtl-backend, rtl-test, qemu, qtest-c, qtest-rtl, both kernels, both driver builds, guest-tests, and the three
VM suites vm-c-kasan, vm-c-kcsan and vm-rtl-kasan.

| Check | Result |
|---|---|
| host-test | `PASS: 6000036 checks, 0 failures`; `test-check-serial` PASS |
| ref-vs-h1 (H1 `3e73790`) | `checked 101276 mismatches 0` |
| rtl-test | `checked 101283 mismatches 0`; 2,355 ns isolated / 1,181 ns streamed |
| qtests | 6/6 C, 5/5 RTL |
| guest suites | 12/12 tests ok in each of C/KASAN, C/KCSAN, RTL/KASAN; no splats; no KCSAN reports |
| `test_stall_inflight` | reset 530 / 528 / 531 ms after the device stopped, 0 extensions |
| `test_stress_mixed` | C/KASAN: 5,897 ok, 7 stalls >= 800 ms, 13 resets, 10 `-ETIMEDOUT`, 36 lost IRQs; RTL: 2,545 ok, 13 resets, 10 `-ETIMEDOUT`, 32 lost IRQs (the new assertions hold) |
| max GEMM | bit-exact, 0 resets; C 604.7 / 989.6 ms, RTL 9,813 / 9,160 ms with 17 / 16 timeout extensions |

The host's load average was about 35 during the run (other work on the machine), so the wall times are slower than
on an idle host. README and `docs/results/` now quote this run and say so. The commits after `cf65431` change only
documentation (`README.md`, `docs/`, `STATUS.md`).
