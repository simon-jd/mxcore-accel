/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef MXCORE_DRV_H
#define MXCORE_DRV_H

#include <linux/dma-fence.h>
#include <linux/io.h>
#include <linux/list.h>
#include <linux/mutex.h>
#include <linux/spinlock.h>
#include <linux/workqueue.h>
#include <linux/xarray.h>

#include <drm/drm_device.h>
#include <drm/drm_gem_dma_helper.h>
#include <drm/gpu_scheduler.h>

#include "mxcore_hw.h"

#define MXCORE_MAX_BO_SIZE	(64ULL << 20)

struct mxcore_dev {
	struct drm_device drm;
	struct pci_dev *pdev;
	void __iomem *mmio;
	int irq;

	/*
	 * One drm_sched instance feeds the single hardware ring; each open file is an entity.
	 * Its credit limit is RING_ENTRIES - 1 (one job = one descriptor), so run_job never
	 * finds the ring full.
	 */
	struct drm_gpu_scheduler sched;
	struct drm_gpu_scheduler *scheds[1];
	/* Serialises job arm + push + user seq, so seqs follow push order. */
	struct mutex submit_lock;
	u64 user_seq;			/* last seq SUBMIT returned; READ_ONCE when unlocked */

	/* Descriptor ring (coherent DMA), written by run_job and by the reset replay. */
	struct mxcore_desc *ring;
	dma_addr_t ring_dma;
	struct mutex ring_lock;		/* ring, tail, hw_seq */
	u32 tail;
	u64 hw_seq;			/* last seq written to a descriptor */
	u64 fence_context;

	/* Jobs on the ring, oldest first. job_lock is also the hardware fences' lock. */
	spinlock_t job_lock;
	struct list_head inflight;
	u32 inflight_cnt;
	u32 hw_err;			/* ERROR_CODE latched by the IRQ thread for the reset */

	struct dentry *debugfs;
	atomic_t irq_count;
	atomic_t bo_count;
	atomic_t job_count;		/* job objects alive (submitted, not yet freed) */
	atomic_t resets;
	atomic_t timeouts;
	atomic_t lost_irqs;
	atomic_t extensions;		/* timeouts let run on because PROGRESS moved */
	atomic_t timeout_calls;		/* mxcore_timedout_job entries, any outcome */
	atomic_t probe_finished;	/* timeouts whose job finished during the progress probe */
	atomic_t error_resets;		/* resets caused by a latched device error */

	/*
	 * Ring-head watchdog. wd_stamp, wd_seq, wd_progress and wd_calls are
	 * only touched under ring_lock. The IRQ thread publishes wd_err_calls
	 * with a barrier before hw_err.
	 */
	struct delayed_work wd_work;
	unsigned long wd_stamp;		/* jiffies when the hang clock last started */
	u64 wd_seq;			/* COMPLETED_SEQ at wd_stamp */
	u32 wd_progress;		/* PROGRESS at wd_stamp */
	int wd_calls;			/* timeout_calls at wd_stamp */
	atomic_t wd_err_calls;		/* timeout_calls when the pending hw_err was latched */
};

/* Milliseconds: drm_sched's job timeout and the watchdog's hang window (top of mxcore_reset.c). */
extern unsigned int job_timeout_ms;

/* A job whose timeout fires while the device still makes progress gets at most this many more. */
#define MXCORE_MAX_EXTENSIONS	120
/*
 * "Still making progress" means PROGRESS moves (or the job finishes) within this window at
 * the timeout, polled every MXCORE_PROGRESS_POLL_MS. The slowest legitimate rate is
 * backend=rtl on the largest K (4096): one output element, +128 to PROGRESS, about every
 * 0.13 ms. The window is much longer than that so that a backend thread the host deschedules
 * for up to ~200 ms (a loaded host) is not reset; a hung job pays for it with a reset up to
 * 200 ms later.
 */
#define MXCORE_PROGRESS_PROBE_MS	200
#define MXCORE_PROGRESS_POLL_MS		10

static inline struct mxcore_dev *to_mxcore(struct drm_device *drm)
{
	return container_of(drm, struct mxcore_dev, drm);
}

static inline u32 mx_rd(struct mxcore_dev *mx, u32 reg)
{
	return readl(mx->mmio + reg);
}

static inline void mx_wr(struct mxcore_dev *mx, u32 reg, u32 val)
{
	writel(val, mx->mmio + reg);
}

/* Per open file. */
struct mxcore_file {
	struct drm_sched_entity entity;
	struct xarray fences;		/* user seq -> scheduler "finished" fence */
};

struct mxcore_bo {
	struct drm_gem_dma_object dma;	/* must stay first: the DMA helper kfree()s it */
};

struct mxcore_job {
	struct drm_sched_job base;
	struct mxcore_dev *mx;
	struct drm_gem_object *bo[3];	/* A, B, C; held until free_job */
	struct mxcore_desc desc;	/* built at submit; run_job sets seq; replay reuses it */
	struct dma_fence *hw_fence;	/* allocated at submit, initialised by run_job */
	bool hw_fence_live;		/* dma_fence_init() done: release with put, else kfree */
	u32 extensions;			/* timeouts extended so far (timeout handler only) */
	struct list_head node;		/* mx->inflight, under job_lock */
};

static inline struct mxcore_job *to_mxcore_job(struct drm_sched_job *j)
{
	return container_of(j, struct mxcore_job, base);
}

/* mxcore_gem.c */
struct drm_gem_object *mxcore_gem_create_object(struct drm_device *drm, size_t size);
int mxcore_bo_create_ioctl(struct drm_device *drm, void *data, struct drm_file *file);
int mxcore_bo_mmap_offset_ioctl(struct drm_device *drm, void *data, struct drm_file *file);

/* mxcore_job.c */
int mxcore_job_init(struct mxcore_dev *mx);
void mxcore_ring_push(struct mxcore_dev *mx, struct mxcore_job *job);
u64 mxcore_read_done_seq(struct mxcore_dev *mx);
void mxcore_signal_jobs(struct list_head *list, int error);
u32 mxcore_retire_done(struct mxcore_dev *mx);
void mxcore_fail_inflight(struct mxcore_dev *mx, int error);
void mxcore_job_irq(struct mxcore_dev *mx, u32 irq_status);
int mxcore_file_init(struct mxcore_dev *mx, struct mxcore_file *mf);
void mxcore_file_fini(struct mxcore_file *mf);
int mxcore_submit_ioctl(struct drm_device *drm, void *data, struct drm_file *file);
int mxcore_wait_ioctl(struct drm_device *drm, void *data, struct drm_file *file);

/* mxcore_reset.c */
enum drm_gpu_sched_stat mxcore_timedout_job(struct drm_sched_job *sched_job);
void mxcore_cancel_job(struct drm_sched_job *sched_job);
void mxcore_hw_start(struct mxcore_dev *mx);
void mxcore_job_cancel_all(struct mxcore_dev *mx, int error);
void mxcore_watchdog_init(struct mxcore_dev *mx);
void mxcore_watchdog_shutdown(struct mxcore_dev *mx);
void mxcore_watchdog_note_push(struct mxcore_dev *mx, bool first_on_ring);
void mxcore_watchdog_kick(struct mxcore_dev *mx);
void mxcore_watchdog_restart(struct mxcore_dev *mx);

#endif
