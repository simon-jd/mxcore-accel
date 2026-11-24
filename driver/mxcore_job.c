// SPDX-License-Identifier: GPL-2.0-only
/*
 * mxcore-accel jobs: SUBMIT validates a GEMM, pins its three buffers in a job, writes a descriptor to the
 * ring and rings the doorbell. The device completes descriptors in ring order; the IRQ thread retires every
 * job up to COMPLETED_SEQ, signals its fence and drops the buffer references. WAIT sleeps on the fence.
 */
#include <linux/jiffies.h>
#include <linux/overflow.h>
#include <linux/slab.h>
#include <linux/xarray.h>

#include <drm/drm_drv.h>
#include <drm/drm_file.h>
#include <drm/drm_gem.h>
#include <drm/drm_print.h>
#include <uapi/drm/mxcore_accel.h>

#include "mxcore_drv.h"

struct mxcore_job {
	struct dma_fence fence;		/* its refcount is the job's lifetime */
	struct mxcore_dev *mx;
	struct drm_gem_object *bo[3];	/* A, B, C; dropped when the job retires */
	struct list_head node;		/* mx->inflight, under job_lock */
};

static inline struct mxcore_job *to_job(struct dma_fence *f)
{
	return container_of(f, struct mxcore_job, fence);
}

static const char *mxcore_fence_driver_name(struct dma_fence *f)
{
	return "mxcore_accel";
}

static const char *mxcore_fence_timeline_name(struct dma_fence *f)
{
	return "mxcore-ring";
}

static void mxcore_fence_release(struct dma_fence *f)
{
	struct mxcore_job *job = to_job(f);

	atomic_dec(&job->mx->job_count);
	dma_fence_free(f);
}

static const struct dma_fence_ops mxcore_fence_ops = {
	.get_driver_name = mxcore_fence_driver_name,
	.get_timeline_name = mxcore_fence_timeline_name,
	.release = mxcore_fence_release,
};

static void mxcore_job_put_bos(struct mxcore_job *job)
{
	int i;

	for (i = 0; i < ARRAY_SIZE(job->bo); i++) {
		if (job->bo[i])
			drm_gem_object_put(job->bo[i]);
		job->bo[i] = NULL;
	}
}

/* Signal (with @error if non-zero) and release jobs already unlinked from mx->inflight. */
static void mxcore_retire(struct list_head *list, int error)
{
	struct mxcore_job *job, *tmp;

	list_for_each_entry_safe(job, tmp, list, node) {
		list_del(&job->node);
		if (error)
			dma_fence_set_error(&job->fence, error);
		dma_fence_signal(&job->fence);
		mxcore_job_put_bos(job);
		dma_fence_put(&job->fence);	/* the ring's reference */
	}
}

void mxcore_job_init(struct mxcore_dev *mx)
{
	mutex_init(&mx->submit_lock);
	spin_lock_init(&mx->job_lock);
	INIT_LIST_HEAD(&mx->inflight);
	init_waitqueue_head(&mx->ring_wq);
	mx->fence_context = dma_fence_context_alloc(1);
}

/* (Re)program the ring after a device reset. Caller holds submit_lock or has exclusive access. */
void mxcore_job_hw_start(struct mxcore_dev *mx)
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

static u64 mxcore_read_done_seq(struct mxcore_dev *mx)
{
	u32 hi, lo, hi2;

	do {
		hi = mx_rd(mx, MXCORE_DONE_SEQ_HI);
		lo = mx_rd(mx, MXCORE_DONE_SEQ_LO);
		hi2 = mx_rd(mx, MXCORE_DONE_SEQ_HI);
	} while (hi != hi2);
	return ((u64)hi << 32) | lo;
}

/* Retire every in-flight job the device has finished. */
static void mxcore_retire_done(struct mxcore_dev *mx)
{
	struct mxcore_job *job, *tmp;
	u64 done = mxcore_read_done_seq(mx);
	LIST_HEAD(done_list);
	unsigned long flags;

	spin_lock_irqsave(&mx->job_lock, flags);
	list_for_each_entry_safe(job, tmp, &mx->inflight, node) {
		if (job->fence.seqno > done)
			break;
		list_move_tail(&job->node, &done_list);
		mx->inflight_cnt--;
	}
	spin_unlock_irqrestore(&mx->job_lock, flags);

	if (!list_empty(&done_list)) {
		mxcore_retire(&done_list, 0);
		wake_up_all(&mx->ring_wq);
	}
}

/* Fail every in-flight job with @error. Caller holds submit_lock and has stopped the device. */
static void mxcore_fail_inflight(struct mxcore_dev *mx, int error)
{
	LIST_HEAD(list);
	unsigned long flags;

	spin_lock_irqsave(&mx->job_lock, flags);
	list_splice_init(&mx->inflight, &list);
	mx->inflight_cnt = 0;
	spin_unlock_irqrestore(&mx->job_lock, flags);
	mxcore_retire(&list, error);
	wake_up_all(&mx->ring_wq);
}

/* Called from the IRQ thread with the IRQ_STATUS bits it just acknowledged. */
void mxcore_job_irq(struct mxcore_dev *mx, u32 st)
{
	if (st & MXCORE_IRQ_DONE)
		mxcore_retire_done(mx);
	if (st & MXCORE_IRQ_ERROR) {
		mutex_lock(&mx->submit_lock);
		mxcore_retire_done(mx);		/* whatever finished before the error */
		drm_err(&mx->drm, "device error %u at ring head %u; failing %u queued jobs and resetting\n",
			mx_rd(mx, MXCORE_ERROR_CODE), mx_rd(mx, MXCORE_RING_HEAD), mx->inflight_cnt);
		mx_wr(mx, MXCORE_CTRL, MXCORE_CTRL_RESET);
		mxcore_fail_inflight(mx, -EIO);
		mxcore_job_hw_start(mx);
		mutex_unlock(&mx->submit_lock);
	}
}

/* Device going away: stop it and fail everything still queued. */
void mxcore_job_cancel_all(struct mxcore_dev *mx, int error)
{
	mutex_lock(&mx->submit_lock);
	mx_wr(mx, MXCORE_IRQ_MASK, 0);
	mx_wr(mx, MXCORE_CTRL, MXCORE_CTRL_RESET);
	mxcore_fail_inflight(mx, error);
	mutex_unlock(&mx->submit_lock);
}

void mxcore_file_fini(struct mxcore_file *mf)
{
	struct dma_fence *f;
	unsigned long seq;

	xa_for_each(&mf->fences, seq, f)
		dma_fence_put(f);
	xa_destroy(&mf->fences);
}

/* Drop fences of this file's jobs that finished successfully; WAIT on a missing seq reports success. */
static void mxcore_file_prune(struct mxcore_file *mf)
{
	struct dma_fence *f;
	unsigned long seq;

	xa_for_each(&mf->fences, seq, f) {
		/* cmpxchg: a concurrent prune from another thread of this file may have taken it already */
		if (dma_fence_is_signaled(f) && !f->error && xa_cmpxchg(&mf->fences, seq, f, NULL, 0) == f)
			dma_fence_put(f);
	}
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

int mxcore_submit_ioctl(struct drm_device *drm, void *data, struct drm_file *file)
{
	struct mxcore_dev *mx = to_mxcore(drm);
	struct mxcore_file *mf = file->driver_priv;
	struct drm_mxcore_submit *args = data;
	struct mxcore_desc *d;
	struct mxcore_job *job;
	u64 kb, seq;
	int ret, idx;

	if (args->pad || args->flags ||
	    args->m < 1 || args->m > MXCORE_MAX_MN || args->n < 1 || args->n > MXCORE_MAX_MN ||
	    args->k < MXCORE_MIN_K || args->k > MXCORE_MAX_K || args->k % 32)
		return -EINVAL;
	kb = args->k / 32;

	job = kzalloc(sizeof(*job), GFP_KERNEL);
	if (!job)
		return -ENOMEM;
	job->mx = mx;

	ret = mxcore_get_operand(file, args->a_handle, args->a_offset, (u64)args->m * kb * MXCORE_BLOCK_SLOT,
				 MXCORE_BLOCK_SLOT, &job->bo[0]);
	if (!ret)
		ret = mxcore_get_operand(file, args->b_handle, args->b_offset,
					 (u64)args->n * kb * MXCORE_BLOCK_SLOT, MXCORE_BLOCK_SLOT, &job->bo[1]);
	if (!ret)
		ret = mxcore_get_operand(file, args->c_handle, args->c_offset, (u64)args->m * args->n * 4, 4,
					 &job->bo[2]);
	if (ret)
		goto err_bos;

	mutex_lock(&mx->submit_lock);
	/* One slot stays empty so that HEAD == TAIL always means "ring empty". */
	while (mx->inflight_cnt >= MXCORE_RING_ENTRIES - 1) {
		mutex_unlock(&mx->submit_lock);
		ret = wait_event_interruptible(mx->ring_wq,
					       READ_ONCE(mx->inflight_cnt) < MXCORE_RING_ENTRIES - 1);
		if (ret)
			goto err_bos;
		mutex_lock(&mx->submit_lock);
	}
	if (!drm_dev_enter(drm, &idx)) {
		mutex_unlock(&mx->submit_lock);
		ret = -ENODEV;
		goto err_bos;
	}

	seq = mx->seq + 1;
	dma_fence_init(&job->fence, &mxcore_fence_ops, &mx->job_lock, mx->fence_context, seq);
	atomic_inc(&mx->job_count);
	ret = xa_err(xa_store(&mf->fences, seq, dma_fence_get(&job->fence), GFP_KERNEL));
	if (ret) {
		drm_dev_exit(idx);
		mutex_unlock(&mx->submit_lock);
		dma_fence_put(&job->fence);	/* the xarray's reference */
		mxcore_job_put_bos(job);
		dma_fence_put(&job->fence);	/* frees the job */
		return ret;
	}
	WRITE_ONCE(mx->seq, seq);

	d = &mx->ring[mx->tail];
	d->a_addr = cpu_to_le64(to_drm_gem_dma_obj(job->bo[0])->dma_addr + args->a_offset);
	d->b_addr = cpu_to_le64(to_drm_gem_dma_obj(job->bo[1])->dma_addr + args->b_offset);
	d->c_addr = cpu_to_le64(to_drm_gem_dma_obj(job->bo[2])->dma_addr + args->c_offset);
	d->m = cpu_to_le32(args->m);
	d->n = cpu_to_le32(args->n);
	d->k = cpu_to_le32(args->k);
	d->flags = 0;
	d->seq = cpu_to_le64(seq);
	memset(d->rsvd, 0, sizeof(d->rsvd));

	spin_lock_irq(&mx->job_lock);
	list_add_tail(&job->node, &mx->inflight);	/* the ring's reference: the initial one */
	mx->inflight_cnt++;
	spin_unlock_irq(&mx->job_lock);

	mx->tail = (mx->tail + 1) % MXCORE_RING_ENTRIES;
	mx_wr(mx, MXCORE_RING_TAIL, mx->tail);		/* writel orders the descriptor stores before it */
	drm_dev_exit(idx);
	mutex_unlock(&mx->submit_lock);

	args->seq = seq;
	mxcore_file_prune(mf);
	return 0;

err_bos:
	mxcore_job_put_bos(job);
	kfree(job);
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
		if (args->seq > READ_ONCE(mx->seq))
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
