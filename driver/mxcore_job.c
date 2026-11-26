// SPDX-License-Identifier: GPL-2.0-only
/*
 * mxcore-accel jobs.
 *
 * SUBMIT validates a GEMM, pins its three buffers in a job and pushes it to the file's
 * drm_sched entity; the returned seq names the job's scheduler "finished" fence in a per-file
 * table that WAIT looks up. The scheduler calls run_job in order, which writes the descriptor
 * to the ring and returns a hardware fence. The device completes descriptors in ring order;
 * the IRQ thread signals the hardware fence of every job up to COMPLETED_SEQ, and the
 * scheduler propagates that to the finished fence and frees the job (dropping the buffer
 * references) in free_job. Timeouts and device errors: mxcore_reset.c.
 */
#include <linux/jiffies.h>
#include <linux/module.h>
#include <linux/overflow.h>
#include <linux/slab.h>
#include <linux/wait_bit.h>
#include <linux/xarray.h>

#include <drm/drm_drv.h>
#include <drm/drm_file.h>
#include <drm/drm_gem.h>
#include <drm/drm_managed.h>
#include <drm/drm_print.h>
#include <uapi/drm/mxcore_accel.h>

#include "mxcore_drv.h"

unsigned int job_timeout_ms = 500;
module_param(job_timeout_ms, uint, 0444);
MODULE_PARM_DESC(job_timeout_ms,
		 "Timeout, ms (default 500). The job at the ring head is checked when no job started or finished for this long (drm_sched), or when neither COMPLETED_SEQ nor PROGRESS changed for this long (watchdog; its clock starts when the ring becomes non-empty and a later push never restarts it). A latched device error resets at once; otherwise the job is reset if it neither finishes nor moves PROGRESS during a 200 ms probe, or has used up its extensions");

static const char *mxcore_fence_driver_name(struct dma_fence *f)
{
	return "mxcore_accel";
}

static const char *mxcore_fence_timeline_name(struct dma_fence *f)
{
	return "mxcore-ring";
}

/* No .release: the default frees the separately allocated fence after an RCU grace period. */
static const struct dma_fence_ops mxcore_hw_fence_ops = {
	.get_driver_name = mxcore_fence_driver_name,
	.get_timeline_name = mxcore_fence_timeline_name,
};

static void mxcore_job_free(struct mxcore_job *job)
{
	struct mxcore_dev *mx = job->mx;
	int i;

	for (i = 0; i < ARRAY_SIZE(job->bo); i++)
		if (job->bo[i])
			drm_gem_object_put(job->bo[i]);
	if (job->hw_fence_live)
		dma_fence_put(job->hw_fence);
	else
		kfree(job->hw_fence);
	kfree(job);
	if (atomic_dec_and_test(&mx->job_count))
		wake_up_var(&mx->job_count);
}

/*
 * Signal (with @error if non-zero) the hardware fences of jobs already unlinked from mx->inflight.
 * Signalling lets the scheduler free the job, so the fence is pinned across the call and the job is
 * not touched afterwards.
 */
void mxcore_signal_jobs(struct list_head *list, int error)
{
	struct mxcore_job *job, *tmp;

	list_for_each_entry_safe(job, tmp, list, node) {
		struct dma_fence *f = dma_fence_get(job->hw_fence);

		list_del_init(&job->node);
		if (error)
			dma_fence_set_error(f, error);
		dma_fence_signal(f);
		dma_fence_put(f);
	}
}

/* Copy a job's descriptor to the ring and ring the doorbell. Caller holds ring_lock. */
void mxcore_ring_push(struct mxcore_dev *mx, struct mxcore_job *job)
{
	mx->ring[mx->tail] = job->desc;
	mx->tail = (mx->tail + 1) % MXCORE_RING_ENTRIES;
	/* writel orders the descriptor stores before the doorbell. */
	mx_wr(mx, MXCORE_RING_TAIL, mx->tail);
}

u64 mxcore_read_done_seq(struct mxcore_dev *mx)
{
	u32 hi, lo, hi2;

	do {
		hi = mx_rd(mx, MXCORE_DONE_SEQ_HI);
		lo = mx_rd(mx, MXCORE_DONE_SEQ_LO);
		hi2 = mx_rd(mx, MXCORE_DONE_SEQ_HI);
	} while (hi != hi2);
	return ((u64)hi << 32) | lo;
}

/*
 * Signal every job the device has finished; returns how many. Safe against itself (IRQ thread vs.
 * timeout handler).
 */
u32 mxcore_retire_done(struct mxcore_dev *mx)
{
	struct mxcore_job *job, *tmp;
	u64 done = mxcore_read_done_seq(mx);
	LIST_HEAD(list);
	unsigned long flags;
	u32 n = 0;

	spin_lock_irqsave(&mx->job_lock, flags);
	list_for_each_entry_safe(job, tmp, &mx->inflight, node) {
		if (job->hw_fence->seqno > done)
			break;
		list_move_tail(&job->node, &list);
		mx->inflight_cnt--;
		n++;
	}
	spin_unlock_irqrestore(&mx->job_lock, flags);
	mxcore_signal_jobs(&list, 0);
	return n;
}

/* Fail every job on the ring with @error. The caller has stopped the device. */
void mxcore_fail_inflight(struct mxcore_dev *mx, int error)
{
	LIST_HEAD(list);
	unsigned long flags;

	spin_lock_irqsave(&mx->job_lock, flags);
	list_splice_init(&mx->inflight, &list);
	mx->inflight_cnt = 0;
	spin_unlock_irqrestore(&mx->job_lock, flags);
	mxcore_signal_jobs(&list, error);
}

/* Called from the IRQ thread with the IRQ_STATUS bits it just acknowledged. */
void mxcore_job_irq(struct mxcore_dev *mx, u32 st)
{
	mxcore_retire_done(mx);		/* on ERROR too: whatever finished before it */
	if (st & MXCORE_IRQ_ERROR) {
		u32 code = mx_rd(mx, MXCORE_ERROR_CODE) ?: U32_MAX;

		/*
		 * Snapshot timeout_calls before publishing hw_err. The watchdog
		 * treats the error as still pending while that snapshot matches,
		 * i.e. while mxcore_timedout_job has not entered since the latch.
		 * A later run_job may postpone drm_sched's timer; the kick makes
		 * the watchdog request the fault again. work_tdr cannot run twice
		 * at once, so if the handler took a count in this window, record
		 * that count: a handler that already missed hw_err is not one that
		 * has run for this error.
		 */
		if (!READ_ONCE(mx->hw_err)) {
			int calls = atomic_read(&mx->timeout_calls);

			atomic_set(&mx->wd_err_calls, calls);
			smp_wmb(); /* pairs with the watchdog: snapshot before hw_err */
			WRITE_ONCE(mx->hw_err, code);
			if (atomic_read(&mx->timeout_calls) != calls)
				atomic_set(&mx->wd_err_calls, atomic_read(&mx->timeout_calls));
		} else {
			WRITE_ONCE(mx->hw_err, code);
		}
		drm_sched_fault(&mx->sched);
		mxcore_watchdog_kick(mx);
	}
}

static struct dma_fence *mxcore_run_job(struct drm_sched_job *sched_job)
{
	struct mxcore_job *job = to_mxcore_job(sched_job);
	struct mxcore_dev *mx = job->mx;
	bool first;
	int idx;

	if (!drm_dev_enter(&mx->drm, &idx))
		return ERR_PTR(-ENODEV);

	mutex_lock(&mx->ring_lock);
	mx->hw_seq++;
	dma_fence_init(job->hw_fence, &mxcore_hw_fence_ops, &mx->job_lock, mx->fence_context,
		       mx->hw_seq);
	job->hw_fence_live = true;
	job->desc.seq = cpu_to_le64(mx->hw_seq);

	spin_lock_irq(&mx->job_lock);
	first = !mx->inflight_cnt;
	list_add_tail(&job->node, &mx->inflight);
	mx->inflight_cnt++;
	spin_unlock_irq(&mx->job_lock);

	mxcore_ring_push(mx, job);
	/* The first job on the ring starts the hang clock; a later push never does. */
	mxcore_watchdog_note_push(mx, first);
	mutex_unlock(&mx->ring_lock);
	drm_dev_exit(idx);

	return dma_fence_get(job->hw_fence);	/* the scheduler's reference */
}

static void mxcore_free_job(struct drm_sched_job *sched_job)
{
	drm_sched_job_cleanup(sched_job);
	mxcore_job_free(to_mxcore_job(sched_job));
}

static const struct drm_sched_backend_ops mxcore_sched_ops = {
	.run_job = mxcore_run_job,
	.timedout_job = mxcore_timedout_job,
	.free_job = mxcore_free_job,
	.cancel_job = mxcore_cancel_job,
};

static void mxcore_sched_fini(struct drm_device *drm, void *arg)
{
	struct mxcore_dev *mx = to_mxcore(drm);

	/* Before drm_sched_fini: the watchdog calls into the scheduler. */
	mxcore_watchdog_shutdown(mx);
	drm_sched_fini(&mx->sched);
	/*
	 * Jobs of a killed process that were still queued in its entity are freed later, from
	 * system_wq, through our free_job (drm_sched_entity_kill). They use mx, mx->sched and
	 * this module's code, so neither may go away before the last of them is freed.
	 */
	wait_var_event(&mx->job_count, !atomic_read(&mx->job_count));
}

int mxcore_job_init(struct mxcore_dev *mx)
{
	const struct drm_sched_init_args args = {
		.ops = &mxcore_sched_ops,
		.num_rqs = DRM_SCHED_PRIORITY_COUNT,
		/* One slot stays empty: HEAD == TAIL means "empty". */
		.credit_limit = MXCORE_RING_ENTRIES - 1,
		.timeout = msecs_to_jiffies(job_timeout_ms),
		.name = "mxcore",
		.dev = mx->drm.dev,
	};
	int ret;

	mutex_init(&mx->submit_lock);
	mutex_init(&mx->ring_lock);
	spin_lock_init(&mx->job_lock);
	INIT_LIST_HEAD(&mx->inflight);
	mxcore_watchdog_init(mx);
	mx->fence_context = dma_fence_context_alloc(1);
	mx->scheds[0] = &mx->sched;

	ret = drm_sched_init(&mx->sched, &args);
	if (ret)
		return ret;
	/*
	 * Finalise only when the drm_device is released, i.e. after the last file (and so the
	 * last entity) is gone; until then run_job and the timeout handler bail out once the
	 * device is unplugged.
	 */
	return drmm_add_action_or_reset(&mx->drm, mxcore_sched_fini, NULL);
}

int mxcore_file_init(struct mxcore_dev *mx, struct mxcore_file *mf)
{
	xa_init(&mf->fences);
	return drm_sched_entity_init(&mf->entity, DRM_SCHED_PRIORITY_NORMAL, mx->scheds, 1, NULL);
}

void mxcore_file_fini(struct mxcore_file *mf)
{
	struct dma_fence *f;
	unsigned long seq;

	/*
	 * Waits (bounded) for this file's queued jobs to reach the ring, or drops them at once if
	 * the process was killed. Jobs already on the ring run to completion with their own BO
	 * references.
	 */
	drm_sched_entity_destroy(&mf->entity);
	xa_for_each(&mf->fences, seq, f)
		dma_fence_put(f);
	xa_destroy(&mf->fences);
}

/*
 * Drop fences of this file's jobs that finished successfully; WAIT on a missing seq reports
 * success.
 */
static void mxcore_file_prune(struct mxcore_file *mf)
{
	struct dma_fence *f;
	unsigned long seq;

	/*
	 * Under the xarray lock: another thread of this file may prune (or WAIT) at the same
	 * time, and the table's reference is all that keeps @f alive. xa_for_each() alone
	 * returns @f after dropping the RCU read lock, so @f could be freed under us.
	 * dma_fence_put() only schedules an RCU free here, which is fine under a spinlock.
	 */
	xa_lock(&mf->fences);
	xa_for_each(&mf->fences, seq, f) {
		if (dma_fence_is_signaled(f) && !f->error) {
			__xa_erase(&mf->fences, seq);
			dma_fence_put(f);
		}
	}
	xa_unlock(&mf->fences);
}

/* Look up @handle and check that [off, off + len) lies inside it. */
static int mxcore_get_operand(struct drm_file *file, u32 handle, u64 off, u64 len, u64 align,
			      struct drm_gem_object **out)
{
	struct drm_gem_object *obj = drm_gem_object_lookup(file, handle);
	u64 end;

	if (!obj)
		return -ENOENT;
	if (!IS_ALIGNED(off, align) || check_add_overflow(off, len, &end) || end > obj->size) {
		drm_gem_object_put(obj);
		return -EINVAL;
	}
	*out = obj;
	return 0;
}

static u64 mxcore_bo_addr(struct drm_gem_object *obj, u64 off)
{
	return to_drm_gem_dma_obj(obj)->dma_addr + off;
}

int mxcore_submit_ioctl(struct drm_device *drm, void *data, struct drm_file *file)
{
	struct mxcore_dev *mx = to_mxcore(drm);
	struct mxcore_file *mf = file->driver_priv;
	struct drm_mxcore_submit *args = data;
	struct mxcore_job *job;
	bool sched_init = false;
	u64 kb, a_len, b_len, c_len, seq;
	int ret, idx;

	if (args->pad || args->flags ||
	    args->m < 1 || args->m > MXCORE_MAX_MN || args->n < 1 || args->n > MXCORE_MAX_MN ||
	    args->k < MXCORE_MIN_K || args->k > MXCORE_MAX_K || args->k % MXCORE_BLOCK_ELEMS)
		return -EINVAL;
	kb = args->k / MXCORE_BLOCK_ELEMS;
	a_len = (u64)args->m * kb * MXCORE_BLOCK_SLOT;
	b_len = (u64)args->n * kb * MXCORE_BLOCK_SLOT;
	c_len = (u64)args->m * args->n * sizeof(u32);

	job = kzalloc_obj(*job);
	if (!job)
		return -ENOMEM;
	job->mx = mx;
	INIT_LIST_HEAD(&job->node);
	atomic_inc(&mx->job_count);

	ret = mxcore_get_operand(file, args->a_handle, args->a_offset, a_len, MXCORE_BLOCK_SLOT,
				 &job->bo[0]);
	if (!ret)
		ret = mxcore_get_operand(file, args->b_handle, args->b_offset, b_len,
					 MXCORE_BLOCK_SLOT, &job->bo[1]);
	if (!ret)
		ret = mxcore_get_operand(file, args->c_handle, args->c_offset, c_len, sizeof(u32),
					 &job->bo[2]);
	if (ret)
		goto err_free;

	job->hw_fence = kzalloc_obj(*job->hw_fence);
	if (!job->hw_fence) {
		ret = -ENOMEM;
		goto err_free;
	}
	job->desc.a_addr = cpu_to_le64(mxcore_bo_addr(job->bo[0], args->a_offset));
	job->desc.b_addr = cpu_to_le64(mxcore_bo_addr(job->bo[1], args->b_offset));
	job->desc.c_addr = cpu_to_le64(mxcore_bo_addr(job->bo[2], args->c_offset));
	job->desc.m = cpu_to_le32(args->m);
	job->desc.n = cpu_to_le32(args->n);
	job->desc.k = cpu_to_le32(args->k);

	ret = drm_sched_job_init(&job->base, &mf->entity, 1, mf, file->client_id);
	if (ret)
		goto err_free;
	sched_init = true;

	mutex_lock(&mx->submit_lock);
	if (!drm_dev_enter(drm, &idx)) {
		ret = -ENODEV;
		goto err_unlock;
	}
	seq = mx->user_seq + 1;
	/* Reserve now: nothing may allocate (and fail) once the job is armed. */
	ret = xa_reserve(&mf->fences, seq, GFP_KERNEL);
	if (ret) {
		drm_dev_exit(idx);
		goto err_unlock;
	}
	drm_sched_job_arm(&job->base);
	xa_store(&mf->fences, seq, dma_fence_get(&job->base.s_fence->finished), GFP_NOWAIT);
	WRITE_ONCE(mx->user_seq, seq);
	drm_sched_entity_push_job(&job->base);	/* the scheduler owns the job from here */
	drm_dev_exit(idx);
	mutex_unlock(&mx->submit_lock);

	args->seq = seq;
	mxcore_file_prune(mf);
	return 0;

err_unlock:
	mutex_unlock(&mx->submit_lock);
err_free:
	if (sched_init)
		drm_sched_job_cleanup(&job->base);
	mxcore_job_free(job);
	return ret;
}

int mxcore_wait_ioctl(struct drm_device *drm, void *data, struct drm_file *file)
{
	struct mxcore_dev *mx = to_mxcore(drm);
	struct mxcore_file *mf = file->driver_priv;
	struct drm_mxcore_wait *args = data;
	struct dma_fence *f;
	long timeout, ret;

	if (args->pad || !args->seq)
		return -EINVAL;

	xa_lock(&mf->fences);
	f = xa_load(&mf->fences, args->seq);
	if (f)
		dma_fence_get(f);
	xa_unlock(&mf->fences);

	if (!f) {
		if (args->seq > READ_ONCE(mx->user_seq))
			return -EINVAL;
		args->status = 0;	/* finished earlier and pruned (or another file's job) */
		return 0;
	}

	if (args->timeout_ns < 0)
		timeout = MAX_SCHEDULE_TIMEOUT;
	else if (args->timeout_ns == 0)
		timeout = 0;
	else
		timeout = max_t(long, 1, nsecs_to_jiffies(args->timeout_ns));

	ret = dma_fence_wait_timeout(f, true, timeout);
	if (ret < 0) {
		dma_fence_put(f);
		return ret;
	}
	args->status = dma_fence_is_signaled(f) ? f->error : -ETIMEDOUT;
	dma_fence_put(f);
	return 0;
}
