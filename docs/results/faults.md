# Fault handling results (Task 7)

Linux 7.3.6 guest, QEMU 10.2.4 with the `mxcore-accel` device, run on 2026-11-25 (local time, UTC-8; dates below
are local unless they say UTC). The guest test sets device fault hooks (`x-fault-stall`, `x-fault-drop-irq`,
`x-fault-delay-ms`, and since the fix run `x-fault-error`) through `tests/guest/hostctl`, which forwards to
`scripts/qmp.py serve` on the host over the second serial port. The job timeout is `job_timeout_ms=500` (the default).

## How recovery works

Submission goes through `drm_sched`. Each open file gets one entity, and there is one scheduler with credit limit 255.
`run_job` gives the job the next hardware seq and writes its descriptor to the ring. The IRQ thread retires every job up
to `COMPLETED_SEQ`. The full sequence is in the comment at the top of `driver/mxcore_reset.c`. In short, `timedout_job`
does this:

1. **Lost interrupt.** If `COMPLETED_SEQ` already covers the job and the device reports no error, the device did the
   work and only the MSI went missing. The handler retires the finished jobs, increments `lost_irqs` and returns
   `NO_HANG`. Nothing is reset.
   - *Slow, not hung* (added in Task 8 for the RTL backend). At the timeout the handler reads the `PROGRESS`
     register (blocks computed) and polls it every 10 ms for up to `MXCORE_PROGRESS_PROBE_MS` (200 ms). If it moved, the
     device is still working through the ring, so the handler returns `NO_HANG`. The job gets another period, at
     most `MXCORE_MAX_EXTENSIONS` (120) times, about 60 s, and debugfs counts these as `extensions`. Each poll
     also checks whether the job finished; if neither happens within the window, the handler resets. A job that
     made progress and then stalled is therefore reset at the first timeout after it stopped (`test_stall_inflight`).
     Until the review fix, the handler compared against a value saved in `run_job`, which gave such a job one extra
     period. The window was 50 ms until the round-1 recheck (m2): a backend thread the host deschedules for longer than that
     right at a timeout, or a job that finishes ~100 ms after it, was reset although healthy (`test_pause_at_timeout`
     failed: `out/serial-pause-at-timeout-prefix.log`, reset at 557 ms, `-ETIMEDOUT`). A real hang now costs up to
     200 ms more before the reset. debugfs also counts every handler entry (`timeout_calls`) and every job that
     finished during the probe (`probe_finished`); `test_pause_at_timeout` requires +1 of each, so it cannot pass
     because the timeout never fired (a 1000 ms timeout makes it fail: `out/serial-m3-mutant-timeout1000.log`).
2. **Hang or device error.** The IRQ thread calls `drm_sched_fault` when it sees ERROR, so this path starts right away
   in that case. The handler then:
   - pauses the scheduler work queue;
   - masks the IRQ and drains it;
   - resets the device with `CTRL.RESET`;
   - retires whatever finished before the reset (`COMPLETED_SEQ` survives the reset);
   - fails the job at the head of the ring with `-EIO` (after a hang as after a device error), unless the timed-out
     job finished between the last probe poll and the reset: then nobody is blamed and every job is replayed;
   - reprograms the ring and writes the remaining jobs back in order with their original seqs;
   - resumes the work queue.
3. **Process killed.** `drm_sched_entity_destroy` drops the jobs that have not started. Jobs already on the ring run to
   completion, then their buffers are released by `free_job`. Results nobody waits for are thrown away.

## Results

Source: run R2 in [runs.md](runs.md): `env MXCORE_SOURCES=<main checkout>/third_party scripts/check-all.sh --clean`
in a clean worktree at `4533804` on 2026-11-25 local time (summary `out/wt1-check.log`, serial logs `out/wt1/serial-c-kasan.log`,
`out/wt1/serial-c-kcsan.log`, `out/wt1/serial-rtl-kasan.log`; `out/` is git-ignored, runs.md keeps the result
lines). All 13 guest tests passed in all three suites: C backend on the KASAN and the KCSAN kernel, RTL backend on
the KASAN kernel. There were no KASAN, lockdep, kmemleak, WARN or RCU-stall reports and no KCSAN reports in driver,
DRM or dma-fence code (this run had no KCSAN reports at all; see the end of this section). The guest kernel has no
hung-task or soft-lockup detector (RR-m18, still open in `docs/review/fix-notes.md`), so `scripts/check-serial.sh`'s
hung-task pattern cannot fire there; a hang shows up as a test's own timeout or `alarm()` instead.

| Test | C, KASAN + lockdep + kmemleak | C, KCSAN | RTL, KASAN |
|---|---|---|---|
| `test_lost_irq` | recovered after 507 ms without a reset, next 4 jobs in 1 ms | 503 ms, next 4 in 2 ms | 504 ms, next 4 in 2 ms |
| `test_reset_while_waiting` | guilty `-ETIMEDOUT` 725 ms after its submit, replayed job ok 737 ms after its own submit | 763 ms / 781 ms | 725 ms / 751 ms |
| `test_stall_inflight` | reset 710 ms after the device stopped, 0 extensions | 731 ms, 0 | 701 ms, 0 |
| `test_pause_at_timeout` | job without progress for 100 ms at its timeout finished at 600 ms, status 0, 0 resets; timeout handler +1, finished during the probe +1 | same (601 ms) | same (601 ms) |
| `test_kill_inflight` | victim killed with 8 jobs on the ring, bystander ok, kmemleak clean | same | killed with 0 jobs on the ring (this run's RTL log in [runs.md](runs.md)), bystander ok, kmemleak clean |
| `test_stress_mixed` (60 s) | 6951 ok, 8 `-ETIMEDOUT`, 0 `-EIO`, 1133 abandoned; 45 kills, 21 stalls (5 of them >= 1000 ms), 36 IRQ-drop windows; 8 resets, 38 lost IRQs recovered; kmemleak clean | 6250 ok, 7 `-ETIMEDOUT`, 1032 abandoned; 21 stalls (5 >= 1000 ms); 8 resets, 38 lost IRQs | 2434 ok, 8 `-ETIMEDOUT`, 448 abandoned; 21 stalls (5 >= 1000 ms); 9 resets, 32 lost IRQs |
| the 7 phase-1 tests | pass | pass | pass |

That table is one run. Over the six full regressions R0-R5 in [runs.md](runs.md) (all on 2026-11-26 UTC, R0-R4 still
on 2026-11-25 in the host's local time; R1 is the round-2 recheck's run) the values ranged: `test_lost_irq`
500-509 ms (R5 sets 500, R3 sets 509); guilty job 720-763 ms (R5 sets 720, R2 sets 763); replayed job's time 4-26 ms longer than the guilty job's
(R0 sets 4, R2 sets 26); `test_stall_inflight` 690-734 ms (R0 sets 690, R1 sets 734); stress 8-10 resets and 32-39
lost IRQs per run (R2 sets 32 lost IRQs, R0 and R4 set 39; 10 resets in R1 and R4). R4's guilty jobs were `-EIO` at
723, 726 and 729 ms. R5's were `-EIO` at 720, 724 and 722 ms. These are observed ranges, not bounds; the tests' own
limits are 950 ms for `test_stall_inflight` and the stress assertions described below. Other full runs have a few
values outside these ranges (a 3 ms replay gap in the round-3 recheck's run, a 3 ms `error_under_load` in the round-4
acceptance run); [runs.md](runs.md) lists them under "Values outside the R0–R5 ranges". R4 and R5 each logged 8 jobs
on the ring in all three suites; the RTL cell above is what R2 logged, before the test waited for jobs on the ring.
Since the round-4 acceptance `test_kill_inflight` also requires the victim's unfinished jobs to be still on the ring
and still held by the driver (ring list, job objects, buffers) after the victim has exited, then to complete with no
reset, and `test_reset_while_waiting` requires both jobs on the ring
before the reset.

Those recovery times still hold while another process keeps submitting. In R5, `hang_under_load` failed the guilty
job with `-EIO` at 722 ms (C/KASAN), 728 ms (C/KCSAN) and 722 ms (RTL), with 15 jobs pushed in the meantime, inside
the test's 2000 ms limit (measured from the guilty job's submit). `error_under_load` holds the guilty job with
`x-fault-stall`, arms `x-fault-error` and releases the stall; the guilty job failed with `-EIO` 9 ms, 4 ms and 12 ms
after the test asked the host for the release (so the time includes the `hostctl` round trip), and `error_resets` rose by 1, inside the test's 500 ms limit. `hang_after_nohang` (a
lost-interrupt no-hang, then a stall, while submits continued) failed it at 534 ms, 535 ms and 660 ms with 5 jobs
pushed.

The guilty job's time is the 500 ms timeout plus the 200 ms progress probe plus scheduling slack. Each
`test_reset_while_waiting` time is one waiter process's own submit-to-done time; the two waiters submit at slightly
different moments, so the 4-26 ms is the difference of two durations with different start times, not a replay
latency. It also includes the test's own un-stall round trip: `x-fault-stall` stays set across the reset, so the
replayed job can finish only after the parent has seen the reset (it polls debugfs `resets` every 10 ms) and cleared
the stall through `hostctl` and QMP on the host. The host was shared with other work (load average 14-39 on R0-R3; R4's 1-minute load average was 2.32-39.40 and
R5's was 2.84-37.78, [runs.md](runs.md)), which widens these times. Since the round-2 recheck
(m-4) the stress test counts stalls >= 1000 ms as long (500 ms timeout + 200 ms probe + 300 ms host slack) and
requires a reset and a failed job when there was one (`-ETIMEDOUT` in R0-R3, `-EIO` since the refactor, see the
status note below); R0 and R1 used 800 ms (7 or 8 long stalls per run).

The stress test checks every job that returns status 0 against the C reference, bit for bit. At the end it requires
that no jobs are in flight, the BO count is back to its starting value, `STATUS` and `ERROR_CODE` are 0, and a
maximum-size GEMM still comes out right.

The first KCSAN run had one report, a data race in the tty layer (`copy_from_read_buf` / `n_tty_receive_buf_common`)
from the guest console reading stdin. It did not involve the driver. `scripts/run-vm.sh` now sorts KCSAN reports and
fails only on those whose stacks touch our code or the DRM/fence code it uses; it lists the others in its output. The
second KCSAN run had no reports at all.

The round-2 recheck's first C/KCSAN run had one report, `data-race in __synchronize_hardirq / handle_irq_event`:
the 8250 UART's `synchronize_irq` (a guest `stty` closing the serial port) racing that same IRQ's handler. Both
accesses are in core IRQ/serial code. The driver appeared only below `asm_common_interrupt`, as the task the UART
interrupt happened to land on (`mxcore_wait_ioctl` sleeping in `dma_fence_wait_timeout`), and the old filter wrongly
counted that as ours. `scripts/check-serial.sh` now ignores frames below an interrupt-entry frame
(`asm_common_interrupt`, `asm_sysvec_*`); `scripts/test-check-serial.sh` covers this report and the cases that
must still fail. So the claim is "no KCSAN reports in driver, DRM or dma-fence code", not "no KCSAN reports". The same core race
showed up again in the final round-3 run (R3 in runs.md), that time interrupting the idle task; the filter listed it
as `other` and the run passed.

## Where this differs from the plan

- **A lost IRQ does not reset the device.** The plan said "device reset". But by the time the timeout fires the device
  has already finished the job, and its result is valid, so a reset would throw away good work and fail innocent jobs.
  The handler retires the job with status 0 and the run continues. `test_lost_irq` checks that `resets` did not change
  and `lost_irqs` went up by one.
- **Innocent jobs are replayed, not resubmitted.** `drm_sched_resubmit_jobs()` is deprecated: it re-runs `run_job` and
  re-arms fences that were already published. Instead the driver writes the descriptors of the jobs it still holds back
  to the ring. Their hardware fences and their seqs do not change.
- **`drm_sched_stop()`/`drm_sched_start()` are not used, and `timedout_job` returns `NO_HANG` after a reset.**
  `drm_sched_stop` removes the callbacks from every unsignaled hardware fence. `drm_sched_start` then finishes those
  jobs with `-ECANCELED` and frees them, even though the driver still holds them for replay. The first version did
  this, and KASAN caught a use-after-free in `mxcore_retire_done`. The driver now pauses only the work queue
  (`drm_sched_wqueue_stop`/`start`) and returns `NO_HANG`, so the scheduler puts the timed-out job back on its pending
  list:
  - If that job was the guilty one, its hardware fence is already signaled and `free_job` releases it.
  - If it was innocent, it was replayed and finishes normally.
- **`-EIO` for a job lost to a reset, hang or device error.** Until the refactor (2026-11-25) the driver gave the
  guilty job of a hang `-ETIMEDOUT`, to tell a hang from a device error. But WAIT also reports `-ETIMEDOUT` for "not
  finished within `timeout_ns`", so a dead job looked like a live one on every later WAIT, and the uapi header (and
  the plan's review focus 2) said a reset job gets `-EIO`. Now it does (`docs/review/refactor-review.md`, RR-I1):
  `-ETIMEDOUT` only ever means "not finished yet". The kernel log (`timed out: reset` vs `device error`) and the
  debugfs counters (`timeouts`, `resets`) still tell a hang from a device error. The R0-R3 rows above predate this
  and show `-ETIMEDOUT` for the guilty job. R4 and R5 show `-EIO` and 0 `-ETIMEDOUT` in each suite ([runs.md](runs.md)).
- **Separate test scripts.** There are nine fault test scripts (`test_lost_irq.sh`, `test_reset_while_waiting.sh`,
  `test_stall_inflight.sh`, `test_pause_at_timeout.sh`, `test_hang_under_load.sh`, `test_error_under_load.sh`,
  `test_hang_after_nohang.sh`, `test_kill_inflight.sh`, `test_stress_mixed.sh`) instead of one `test_faults.sh`, so
  each one passes or fails on its own in `tests/guest/list`.

## Limits

- There is one hardware queue and the guilty job is always the one at the head of the ring. A device that runs several
  jobs at once would need to report which job failed.
- After a stall the replayed jobs run again from the start. That is safe because a GEMM only writes C, but it costs
  time.
