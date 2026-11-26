// SPDX-License-Identifier: GPL-2.0-only
/*
 * mxcore-accel recovery.
 *
 * drm_sched calls mxcore_timedout_job when the oldest job on the ring has run longer than
 * job_timeout_ms, and right away when the IRQ thread reports a device error
 * (drm_sched_fault). Recovery:
 *
 *  1. Lost interrupt: if the device did finish the job (COMPLETED_SEQ moved, but no MSI
 *     arrived), retire what it finished and report "no hang". The results are valid; nothing
 *     is reset.
 *  1b. Slow device: if PROGRESS (blocks computed) moves during a short probe
 *     (MXCORE_PROGRESS_PROBE_MS), report "no hang" so the job gets another period (at most
 *     MXCORE_MAX_EXTENSIONS times).
 *  2. Otherwise pause the scheduler's work queue, mask and drain the IRQ, CTRL.RESET the
 *     device, retire whatever had finished before the reset (COMPLETED_SEQ survives it), and
 *     fail the job at the ring head (the guilty one) with -EIO, after a hang as after a device
 *     error. WAIT then reports -EIO for it; -ETIMEDOUT is left to mean "not finished within
 *     timeout_ns" (uapi). The kernel log and the debugfs counters tell a hang from an error.
 *  3. Rebuild the ring: re-program it and write the descriptors of the remaining (innocent)
 *     jobs again, in order and with their original seqs. Their hardware fences are untouched,
 *     so nothing violates the dma_fence rules the deprecated drm_sched_resubmit_jobs()
 *     breaks. Resume the work queue.
 */
#include <linux/delay.h>
#include <linux/interrupt.h>

#include <drm/drm_drv.h>
#include <drm/drm_print.h>

#include "mxcore_drv.h"

/* (Re)program the ring after CTRL.RESET. Caller holds ring_lock or has exclusive access. */
void mxcore_hw_start(struct mxcore_dev *mx)
{
	mx->tail = 0;
	mx_wr(mx, MXCORE_IRQ_MASK, 0);
	mx_wr(mx, MXCORE_CTRL, MXCORE_CTRL_RESET);
	mx_wr(mx, MXCORE_RING_BASE_LO, lower_32_bits(mx->ring_dma));
	mx_wr(mx, MXCORE_RING_BASE_HI, upper_32_bits(mx->ring_dma));
	mx_wr(mx, MXCORE_RING_SIZE, MXCORE_RING_ENTRIES);
	mx_wr(mx, MXCORE_IRQ_STATUS, MXCORE_IRQ_ALL);
	mx_wr(mx, MXCORE_IRQ_MASK, MXCORE_IRQ_ALL);
	mx_wr(mx, MXCORE_CTRL, MXCORE_CTRL_ENABLE);
}

/* Re-program the ring and write the innocent jobs back to it. Caller holds ring_lock. */
static u32 mxcore_replay(struct mxcore_dev *mx)
{
	struct mxcore_job *job;
	u32 n = 0;

	mxcore_hw_start(mx);
	/*
	 * job_lock: the IRQ thread may retire the first replayed jobs while later ones are still
	 * being written.
	 */
	spin_lock_irq(&mx->job_lock);
	list_for_each_entry(job, &mx->inflight, node) {
		mxcore_ring_push(mx, job);
		n++;
	}
	spin_unlock_irq(&mx->job_lock);
	return n;
}

/*
 * Retire whatever the device finished; true if that includes @job (and the device reported
 * no error). Retiring something here means its interrupt never arrived: count it as a lost
 * IRQ.
 */
static bool mxcore_job_finished(struct mxcore_job *job)
{
	struct mxcore_dev *mx = job->mx;
	u32 retired = mxcore_retire_done(mx);

	if (READ_ONCE(mx->hw_err) || !dma_fence_is_signaled(job->hw_fence))
		return false;
	/* retired == 0: it finished normally and just has not been freed yet */
	if (retired) {
		atomic_inc(&mx->lost_irqs);
		drm_warn(&mx->drm, "job seq %llu finished without an interrupt\n",
			 job->hw_fence->seqno);
	}
	return true;
}

/* What the progress probe saw at a timeout. */
enum mxcore_probe {
	MXCORE_PROBE_HUNG,	/* no progress, not finished: reset */
	MXCORE_PROBE_SLOW,	/* PROGRESS moved: give the job another period */
	MXCORE_PROBE_FINISHED,	/* the job finished during the probe */
};

/*
 * Slow, not hung: a slow backend (backend=rtl, a cycle-level model of the RTL) can take
 * seconds for a large GEMM. If PROGRESS moves now, within a probe window, the device is still
 * working through the ring; the job gets another timeout period, up to MXCORE_MAX_EXTENSIONS.
 * Sampling now rather than comparing with a value from run_job matters: a job that made
 * progress and then stalled must be reset at this timeout, not get one more period first. The
 * window is polled and long enough (MXCORE_PROGRESS_PROBE_MS) that a backend thread the host
 * deschedules for a while, or a job that finishes shortly after its timeout, is not taken for
 * a hang.
 */
static enum mxcore_probe mxcore_probe_progress(struct mxcore_job *job)
{
	struct mxcore_dev *mx = job->mx;
	u32 progress;
	unsigned int waited;

	if (READ_ONCE(mx->hw_err) || job->extensions >= MXCORE_MAX_EXTENSIONS)
		return MXCORE_PROBE_HUNG;

	progress = mx_rd(mx, MXCORE_PROGRESS);
	for (waited = 0; waited < MXCORE_PROGRESS_PROBE_MS; waited += MXCORE_PROGRESS_POLL_MS) {
		msleep(MXCORE_PROGRESS_POLL_MS);
		if (mx_rd(mx, MXCORE_PROGRESS) != progress)
			return MXCORE_PROBE_SLOW;
		/* It may finish during the probe (PROGRESS stops moving then, too). */
		if (mxcore_job_finished(job))
			return MXCORE_PROBE_FINISHED;
	}
	return MXCORE_PROBE_HUNG;
}

/*
 * Reset the device, fail the job at the ring head and replay the others (steps 2 and 3 above).
 *
 * Not drm_sched_stop()/drm_sched_start(): stop removes the callbacks from every unsignalled
 * hardware fence and start then finishes those jobs with -ECANCELED, while we still have them
 * on the ring and replay them. Only pausing the submit/free work keeps run_job and free_job
 * out; every job keeps its hardware fence callback and finishes through it.
 */
static void mxcore_reset_and_replay(struct mxcore_dev *mx, struct mxcore_job *bad)
{
	struct mxcore_job *guilty;
	LIST_HEAD(list);
	u64 guilty_seq = 0;
	u32 hw_err, replayed;
	bool bad_done;

	drm_sched_wqueue_stop(&mx->sched);

	mutex_lock(&mx->ring_lock);
	mx_wr(mx, MXCORE_IRQ_MASK, 0);
	/* The IRQ thread is idle and stays so until mxcore_hw_start. */
	synchronize_irq(mx->irq);
	mx_wr(mx, MXCORE_CTRL, MXCORE_CTRL_RESET);
	mxcore_retire_done(mx);
	hw_err = xchg(&mx->hw_err, 0);

	/*
	 * @bad may have finished between the last probe poll and the reset (its completion is
	 * retired just above). Then nothing is hung and nobody is guilty: the next job may not
	 * even have started. Replay everything.
	 */
	bad_done = !hw_err && dma_fence_is_signaled(bad->hw_fence);
	spin_lock_irq(&mx->job_lock);
	guilty = NULL;
	if (!bad_done)
		guilty = list_first_entry_or_null(&mx->inflight, struct mxcore_job, node);
	if (guilty) {
		guilty_seq = guilty->hw_fence->seqno;
		list_move(&guilty->node, &list);
		mx->inflight_cnt--;
	}
	spin_unlock_irq(&mx->job_lock);
	mxcore_signal_jobs(&list, -EIO);

	replayed = mxcore_replay(mx);
	mutex_unlock(&mx->ring_lock);

	atomic_inc(&mx->resets);
	if (!hw_err)
		atomic_inc(&mx->timeouts);
	if (hw_err)
		drm_err(&mx->drm, "device error %u on seq %llu: reset, %u jobs replayed\n",
			hw_err, guilty_seq, replayed);
	else if (bad_done)
		drm_warn(&mx->drm, "seq %llu finished during the reset: %u jobs replayed\n",
			 bad->hw_fence->seqno, replayed);
	else
		drm_err(&mx->drm, "seq %llu timed out: reset, %u jobs replayed\n", guilty_seq,
			replayed);

	drm_sched_wqueue_start(&mx->sched);
}

enum drm_gpu_sched_stat mxcore_timedout_job(struct drm_sched_job *bad)
{
	struct mxcore_job *job = to_mxcore_job(bad);
	struct mxcore_dev *mx = job->mx;
	int idx;

	atomic_inc(&mx->timeout_calls);

	/*
	 * Unplugged: mxcore_remove() already failed every hardware fence, so the job is about to
	 * finish.
	 */
	if (!drm_dev_enter(&mx->drm, &idx))
		return DRM_GPU_SCHED_STAT_NO_HANG;

	if (!mxcore_job_finished(job)) {
		switch (mxcore_probe_progress(job)) {
		case MXCORE_PROBE_SLOW:
			job->extensions++;
			atomic_inc(&mx->extensions);
			break;
		case MXCORE_PROBE_FINISHED:
			atomic_inc(&mx->probe_finished);
			break;
		case MXCORE_PROBE_HUNG:
			mxcore_reset_and_replay(mx, job);
			break;
		}
	}

	drm_dev_exit(idx);
	/*
	 * Always NO_HANG: it makes drm_sched put @bad back on its pending list. If @bad finished
	 * or was the guilty job, its hardware fence is signalled already and free_job runs for
	 * it; if it is still running, or was innocent and replayed, it finishes like any other
	 * job. Either way drm_sched restarts the timeout.
	 */
	return DRM_GPU_SCHED_STAT_NO_HANG;
}

/* drm_sched_fini(): jobs still on the ring get their hardware fence signalled, -ECANCELED. */
void mxcore_cancel_job(struct drm_sched_job *sched_job)
{
	struct mxcore_job *job = to_mxcore_job(sched_job);
	struct mxcore_dev *mx = job->mx;
	LIST_HEAD(list);

	spin_lock_irq(&mx->job_lock);
	if (!list_empty(&job->node)) {
		list_move(&job->node, &list);
		mx->inflight_cnt--;
	}
	spin_unlock_irq(&mx->job_lock);
	mxcore_signal_jobs(&list, -ECANCELED);
}

/* Device going away: stop it and fail everything on the ring. */
void mxcore_job_cancel_all(struct mxcore_dev *mx, int error)
{
	mutex_lock(&mx->ring_lock);
	mx_wr(mx, MXCORE_IRQ_MASK, 0);
	mx_wr(mx, MXCORE_CTRL, MXCORE_CTRL_RESET);
	mutex_unlock(&mx->ring_lock);
	mxcore_fail_inflight(mx, error);
}
