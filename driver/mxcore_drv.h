/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef MXCORE_DRV_H
#define MXCORE_DRV_H

#include <linux/dma-fence.h>
#include <linux/io.h>
#include <linux/list.h>
#include <linux/mutex.h>
#include <linux/spinlock.h>
#include <linux/wait.h>
#include <linux/xarray.h>

#include <drm/drm_device.h>
#include <drm/drm_gem_dma_helper.h>

#include "mxcore_hw.h"

#define MXCORE_MAX_BO_SIZE	(64ULL << 20)

struct mxcore_dev {
	struct drm_device drm;
	struct pci_dev *pdev;
	void __iomem *mmio;

	/* Descriptor ring (coherent DMA) and submission state, under submit_lock. */
	struct mxcore_desc *ring;
	dma_addr_t ring_dma;
	struct mutex submit_lock;
	u32 tail;
	u64 seq;			/* last seq handed out; READ_ONCE outside submit_lock */
	u64 fence_context;

	/* Jobs the device owns, oldest first; job_lock is also the fence lock. */
	spinlock_t job_lock;
	struct list_head inflight;
	u32 inflight_cnt;
	wait_queue_head_t ring_wq;	/* ring space freed */

	struct dentry *debugfs;
	atomic_t irq_count;
	atomic_t bo_count;
	atomic_t job_count;		/* job objects alive (fence not yet released) */
};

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
	struct xarray fences;		/* seq -> struct dma_fence * of this file's jobs */
};

struct mxcore_bo {
	struct drm_gem_dma_object dma;	/* must stay first: the DMA helper kfree()s it */
};

/* mxcore_gem.c */
struct drm_gem_object *mxcore_gem_create_object(struct drm_device *drm, size_t size);
int mxcore_bo_create_ioctl(struct drm_device *drm, void *data, struct drm_file *file);
int mxcore_bo_mmap_offset_ioctl(struct drm_device *drm, void *data, struct drm_file *file);

/* mxcore_job.c */
void mxcore_job_init(struct mxcore_dev *mx);
void mxcore_job_hw_start(struct mxcore_dev *mx);
void mxcore_job_irq(struct mxcore_dev *mx, u32 irq_status);
void mxcore_job_cancel_all(struct mxcore_dev *mx, int error);
void mxcore_file_fini(struct mxcore_file *mf);
int mxcore_submit_ioctl(struct drm_device *drm, void *data, struct drm_file *file);
int mxcore_wait_ioctl(struct drm_device *drm, void *data, struct drm_file *file);

#endif
