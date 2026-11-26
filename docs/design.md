# H3 timeout

Hang rule: there are jobs on the ring, and neither COMPLETED_SEQ nor PROGRESS has changed for
job_timeout_ms. The clock starts when the ring goes from empty to non-empty and restarts on every
observed change of COMPLETED_SEQ or PROGRESS, and after each reset/replay. Pushing a job never
restarts it.

`job_timeout_ms` is a module parameter (default 500, milliseconds, mode 0444). A driver watchdog
samples that clock. When the rule holds, or a device error is latched in `hw_err` and
`mxcore_timedout_job` has not yet run for it, the watchdog calls `drm_sched_fault()`. Recovery
stays in `mxcore_timedout_job` (lost-interrupt check, progress probe, then reset and replay). The
watchdog does not reset the device itself.

`drm_sched` re-arms its own timeout from every `run_job`, which can postpone a fault that was
requested with delay 0. While the hang rule holds, or a device error is still pending and the
handler has not run for it, the watchdog requests the fault again within `job_timeout_ms/4`. It
requests a fault only when the condition holds at that moment. A request that races with real
progress is harmless: the handler's lost-interrupt check and progress probe return `NO_HANG` and
blame nobody.

The drm_sched timeout stays `job_timeout_ms`. On a quiet ring the handler still runs one period
after `run_job`, which is what `reset_while_waiting`, `stall_inflight` and `pause_at_timeout`
measure. The watchdog is what keeps a stream of pushes from postponing that recovery.

Either trigger only starts a check. A latched device error is reset at once, without a probe.
Otherwise the handler resets the job if it neither finishes nor moves PROGRESS during its
200 ms probe (`MXCORE_PROGRESS_PROBE_MS`), which runs to its end before any reset, or if the job
has used up its `MXCORE_MAX_EXTENSIONS`. So a hang is reset about 200 ms (plus scheduling)
after the trigger, and a job whose PROGRESS stops shortly before a drm_sched timeout can be
reset after about 200 ms without progress, whatever `job_timeout_ms` is.

Device-error resets are counted in debugfs as `error_resets`, next to `timeout_calls` and
`probe_finished`. Debugfs is not uapi.

The watchdog is armed when the ring goes from empty to non-empty, re-armed when the sample sees
COMPLETED_SEQ or PROGRESS change and after each reset/replay, and kicked (delay 0) from `run_job`
when a fault is already due and from the error IRQ. A lost-interrupt no-hang refreshes the
handler snapshot and does not move the stamp: the poll has usually already restarted the clock
on that COMPLETED_SEQ and stored `timeout_calls` from before the handler. A slow or
finished-during-probe verdict does not refresh it; the register change is after the increment,
and the next sample records both. The watchdog is cancelled with
`disable_delayed_work_sync` before `drm_sched_fini`, on every probe-failure path after the
watchdog is initialised, and on remove after unplug, `mxcore_job_cancel_all` and
`synchronize_irq`. Ring state is sampled under `ring_lock` (then `job_lock` for the inflight
count), the same order `run_job` and the reset path use. The IRQ thread does not take
`ring_lock`.
