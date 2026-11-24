# Fault handling results (Task 7)

Linux 7.3.6 guest, QEMU 10.2.4 with the `mxcore-accel` device, run on 2026-11-24. The guest test sets device fault
hooks (`x-fault-stall`, `x-fault-drop-irq`, `x-fault-delay-ms`) through `tests/guest/hostctl`, which forwards to
`scripts/qmp.py serve` on the host over the second serial port. The job timeout is `job_timeout_ms=500` (the default).

## How recovery works

Submission goes through `drm_sched`. Each open file gets one entity, and there is one scheduler with credit limit 255.
`run_job` gives the job the next hardware seq and writes its descriptor to the ring. The IRQ thread retires every job up
to `COMPLETED_SEQ`. The full sequence is in the comment at the top of `driver/mxcore_reset.c`. In short, `timedout_job`
does this:

1. **Lost interrupt.** If `COMPLETED_SEQ` already covers the job and the device reports no error, the device did the
   work and only the MSI went missing. The handler retires the finished jobs, increments `lost_irqs` and returns
   `NO_HANG`. Nothing is reset.
   - *Slow, not hung* (added in Task 8 for the RTL backend). If the `PROGRESS` register (blocks computed) moved
     since `run_job`, or since the last extension, the handler returns `NO_HANG`. The job gets another period,
     at most `MXCORE_MAX_EXTENSIONS` (120) times, about 60 s, and debugfs counts these as `extensions`.
     PROGRESS is device-wide, so a job queued behind others can get one extension for its predecessors' work.
     A truly hung job is still reset one period later.
2. **Hang or device error.** The IRQ thread calls `drm_sched_fault` when it sees ERROR, so this path starts right away
   in that case. The handler then:
   - pauses the scheduler work queue;
   - masks the IRQ and drains it;
   - resets the device with `CTRL.RESET`;
   - retires whatever finished before the reset (`COMPLETED_SEQ` survives the reset);
   - fails the job at the head of the ring with `-ETIMEDOUT` (`-EIO` after a device error);
   - reprograms the ring and writes the remaining jobs back in order with their original seqs;
   - resumes the work queue.
3. **Process killed.** `drm_sched_entity_destroy` drops the jobs that have not started. Jobs already on the ring run to
   completion, then their buffers are released by `free_job`. Results nobody waits for are thrown away.

## Results

All 11 guest tests passed on both kernels. There were no KASAN, lockdep, kmemleak or WARN reports, and no KCSAN
report touched the driver, DRM, dma-fence or `drm_sched`. Serial logs: `build/serial-kasan.log` and
`build/serial-kcsan.log`.

| Test | KASAN + lockdep + kmemleak | KCSAN |
|---|---|---|
| `test_lost_irq` | recovered after 503 ms without a reset, next 4 jobs in 0 ms | 503 ms, next 4 in 1 ms |
| `test_reset_while_waiting` | guilty `-ETIMEDOUT` at 501 ms, replayed job ok at 513 ms | 502 ms / 518 ms |
| `test_kill_inflight` | victim killed with 8 jobs on the ring, bystander ok, kmemleak clean | same |
| `test_stress_mixed` (60 s) | 8037 ok, 5 `-ETIMEDOUT`, 0 `-EIO`, 1239 abandoned; 49 kills, 24 stalls, 39 IRQ drops; 5 resets, 41 lost IRQs recovered; kmemleak clean | 7814 ok, 5 `-ETIMEDOUT`, 1211 abandoned; 6 resets, 41 lost IRQs |
| the 7 phase-1 tests | pass | pass |

The stress test checks every job that returns status 0 against the C reference, bit for bit. At the end it requires
that no jobs are in flight, the BO count is back to its starting value, `STATUS` and `ERROR_CODE` are 0, and a
maximum-size GEMM still comes out right.

The first KCSAN run had one report, a data race in the tty layer (`copy_from_read_buf` / `n_tty_receive_buf_common`)
from the guest console reading stdin. It did not involve the driver. `scripts/run-vm.sh` now sorts KCSAN reports and
fails only on those whose stacks touch our code or the DRM/fence code it uses; it lists the others in its output. The
second KCSAN run had no reports at all.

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
- **`-ETIMEDOUT` rather than `-EIO` for a stalled job.** The plan allowed `-EIO` or completion. The driver uses
  `-ETIMEDOUT` for a hang and keeps `-EIO` for errors the device reports, so user space can tell the two apart.
- **Separate test scripts.** There are four test scripts (`test_lost_irq.sh`, `test_reset_while_waiting.sh`,
  `test_kill_inflight.sh`, `test_stress_mixed.sh`) instead of one `test_faults.sh`, so each one passes or fails on its
  own in `tests/guest/list`.

## Limits

- There is one hardware queue and the guilty job is always the one at the head of the ring. A device that runs several
  jobs at once would need to report which job failed.
- After a stall the replayed jobs run again from the start. That is safe because a GEMM only writes C, but it costs
  time.
