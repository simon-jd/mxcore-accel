// SPDX-License-Identifier: GPL-2.0-only
/*
 * mxcore-accel: DRM accel driver for the mxcore-accel MXFP4 GEMM device
 * (QEMU model, docs/device.md).
 */
#include <linux/debugfs.h>
#include <linux/dma-mapping.h>
#include <linux/interrupt.h>
#include <linux/module.h>
#include <linux/pci.h>
#include <linux/seq_file.h>
#include <linux/slab.h>

#include <drm/drm_accel.h>
#include <drm/drm_drv.h>
#include <drm/drm_file.h>
#include <drm/drm_gem.h>
#include <drm/drm_ioctl.h>
#include <drm/drm_print.h>
#include <uapi/drm/mxcore_accel.h>

#include "mxcore_drv.h"

#define DRIVER_NAME	"mxcore_accel"

static irqreturn_t mxcore_irq(int irq, void *arg)
{
	return IRQ_WAKE_THREAD;
}

static irqreturn_t mxcore_irq_thread(int irq, void *arg)
{
	struct mxcore_dev *mx = arg;
	u32 st = mx_rd(mx, MXCORE_IRQ_STATUS) & MXCORE_IRQ_ALL;

	if (!st)
		return IRQ_NONE;
	/* Ack first: a completion after this raises a new MSI. */
	mx_wr(mx, MXCORE_IRQ_STATUS, st);
	atomic_inc(&mx->irq_count);
	mxcore_job_irq(mx, st);
	return IRQ_HANDLED;
}

/* debugfs: mxcore/regs */
static const struct {
	const char *name;
	u32 off;
} mxcore_regs[] = {
	{ "ID", MXCORE_ID },
	{ "VERSION", MXCORE_VERSION },
	{ "CTRL", MXCORE_CTRL },
	{ "STATUS", MXCORE_STATUS },
	{ "IRQ_STATUS", MXCORE_IRQ_STATUS },
	{ "IRQ_MASK", MXCORE_IRQ_MASK },
	{ "RING_BASE_LO", MXCORE_RING_BASE_LO },
	{ "RING_BASE_HI", MXCORE_RING_BASE_HI },
	{ "RING_SIZE", MXCORE_RING_SIZE },
	{ "RING_TAIL", MXCORE_RING_TAIL },
	{ "RING_HEAD", MXCORE_RING_HEAD },
	{ "DONE_SEQ_LO", MXCORE_DONE_SEQ_LO },
	{ "DONE_SEQ_HI", MXCORE_DONE_SEQ_HI },
	{ "ERROR_CODE", MXCORE_ERROR_CODE },
	{ "BACKEND", MXCORE_BACKEND },
	{ "PROGRESS", MXCORE_PROGRESS },
};

static int mxcore_regs_show(struct seq_file *m, void *unused)
{
	struct mxcore_dev *mx = m->private;
	int i, idx;

	if (!drm_dev_enter(&mx->drm, &idx))
		return -ENODEV;
	for (i = 0; i < ARRAY_SIZE(mxcore_regs); i++)
		seq_printf(m, "%-16s 0x%08x\n", mxcore_regs[i].name, mx_rd(mx, mxcore_regs[i].off));
	drm_dev_exit(idx);
	seq_printf(m, "%-16s %d\n", "irqs", atomic_read(&mx->irq_count));
	seq_printf(m, "%-16s %d\n", "bos", atomic_read(&mx->bo_count));
	seq_printf(m, "%-16s %d\n", "jobs", atomic_read(&mx->job_count));
	seq_printf(m, "%-16s %u\n", "inflight", READ_ONCE(mx->inflight_cnt));
	seq_printf(m, "%-16s %llu\n", "seq", READ_ONCE(mx->user_seq));
	seq_printf(m, "%-16s %llu\n", "hw_seq", READ_ONCE(mx->hw_seq));
	seq_printf(m, "%-16s %d\n", "resets", atomic_read(&mx->resets));
	seq_printf(m, "%-16s %d\n", "timeouts", atomic_read(&mx->timeouts));
	seq_printf(m, "%-16s %d\n", "lost_irqs", atomic_read(&mx->lost_irqs));
	seq_printf(m, "%-16s %d\n", "extensions", atomic_read(&mx->extensions));
	seq_printf(m, "%-16s %d\n", "timeout_calls", atomic_read(&mx->timeout_calls));
	seq_printf(m, "%-16s %d\n", "probe_finished", atomic_read(&mx->probe_finished));
	seq_printf(m, "%-16s %d\n", "error_resets", atomic_read(&mx->error_resets));
	return 0;
}
DEFINE_SHOW_ATTRIBUTE(mxcore_regs);

static int mxcore_open(struct drm_device *drm, struct drm_file *file)
{
	struct mxcore_file *mf = kzalloc_obj(*mf);
	int ret;

	if (!mf)
		return -ENOMEM;
	ret = mxcore_file_init(to_mxcore(drm), mf);
	if (ret) {
		kfree(mf);
		return ret;
	}
	file->driver_priv = mf;
	return 0;
}

static void mxcore_postclose(struct drm_device *drm, struct drm_file *file)
{
	struct mxcore_file *mf = file->driver_priv;

	/* Jobs on the ring keep their own buffer references; the entity and fences go. */
	mxcore_file_fini(mf);
	kfree(mf);
}

static const struct drm_ioctl_desc mxcore_ioctls[] = {
	DRM_IOCTL_DEF_DRV(MXCORE_BO_CREATE, mxcore_bo_create_ioctl, 0),
	DRM_IOCTL_DEF_DRV(MXCORE_BO_MMAP_OFFSET, mxcore_bo_mmap_offset_ioctl, 0),
	DRM_IOCTL_DEF_DRV(MXCORE_SUBMIT, mxcore_submit_ioctl, 0),
	DRM_IOCTL_DEF_DRV(MXCORE_WAIT, mxcore_wait_ioctl, 0),
};

DEFINE_DRM_ACCEL_FOPS(mxcore_fops);

static const struct drm_driver mxcore_drm_driver = {
	.driver_features = DRIVER_GEM | DRIVER_COMPUTE_ACCEL,
	.open = mxcore_open,
	.postclose = mxcore_postclose,
	.gem_create_object = mxcore_gem_create_object,
	.ioctls = mxcore_ioctls,
	.num_ioctls = ARRAY_SIZE(mxcore_ioctls),
	.fops = &mxcore_fops,
	.name = DRIVER_NAME,
	.desc = "MXCore MXFP4 GEMM accelerator",
	.major = 0,
	.minor = 2,
};

static int mxcore_probe(struct pci_dev *pdev, const struct pci_device_id *id)
{
	struct device *dev = &pdev->dev;
	struct mxcore_dev *mx;
	u32 hwid;
	int irq, ret;

	mx = devm_drm_dev_alloc(dev, &mxcore_drm_driver, struct mxcore_dev, drm);
	if (IS_ERR(mx))
		return PTR_ERR(mx);
	mx->pdev = pdev;
	pci_set_drvdata(pdev, mx);
	ret = mxcore_job_init(mx);
	if (ret)
		return ret;

	ret = pcim_enable_device(pdev);
	if (ret)
		goto err_wd;
	mx->mmio = pcim_iomap_region(pdev, 0, DRIVER_NAME);
	if (IS_ERR(mx->mmio)) {
		ret = PTR_ERR(mx->mmio);
		goto err_wd;
	}

	hwid = mx_rd(mx, MXCORE_ID);
	if (hwid != MXCORE_ID_VALUE) {
		dev_err(dev, "unexpected ID 0x%08x\n", hwid);
		ret = -ENODEV;
		goto err_wd;
	}

	ret = dma_set_mask_and_coherent(dev, DMA_BIT_MASK(64));
	if (ret)
		goto err_wd;
	pci_set_master(pdev);

	mx->ring = dmam_alloc_coherent(dev, MXCORE_RING_ENTRIES * sizeof(struct mxcore_desc),
				       &mx->ring_dma, GFP_KERNEL);
	if (!mx->ring) {
		ret = -ENOMEM;
		goto err_wd;
	}

	ret = pci_alloc_irq_vectors(pdev, 1, 1, PCI_IRQ_MSIX);
	if (ret < 0)
		goto err_wd;
	irq = pci_irq_vector(pdev, 0);
	ret = devm_request_threaded_irq(dev, irq, mxcore_irq, mxcore_irq_thread, IRQF_ONESHOT,
					DRIVER_NAME, mx);
	if (ret)
		goto err_wd;
	mx->irq = irq;

	mxcore_hw_start(mx);
	/*
	 * CTRL.RESET keeps COMPLETED_SEQ, and nothing resets the function between two driver
	 * instances (no FLR), so an earlier instance may have left it anywhere. Number this
	 * instance's jobs after it: mxcore_retire_done() must never take a new job for finished.
	 */
	mx->hw_seq = mxcore_read_done_seq(mx);

	ret = drm_dev_register(&mx->drm, 0);
	if (ret) {
		mxcore_job_cancel_all(mx, -ENODEV);
		synchronize_irq(mx->irq);
		goto err_wd;
	}

	mx->debugfs = debugfs_create_dir("mxcore", NULL);
	debugfs_create_file("regs", 0444, mx->debugfs, mx, &mxcore_regs_fops);

	drm_info(&mx->drm, "mxcore-accel v%08x backend %u, ring %u entries\n",
		 mx_rd(mx, MXCORE_VERSION), mx_rd(mx, MXCORE_BACKEND), MXCORE_RING_ENTRIES);
	return 0;

err_wd:
	/*
	 * devres frees the drm device last, so sched_fini runs after the BAR is unmapped.
	 * Cancel the watchdog first; it must not read MMIO after that.
	 */
	mxcore_watchdog_shutdown(mx);
	return ret;
}

static void mxcore_remove(struct pci_dev *pdev)
{
	struct mxcore_dev *mx = pci_get_drvdata(pdev);

	debugfs_remove_recursive(mx->debugfs);
	/* New ioctls fail with -ENODEV from here on; run_job and the timeout handler bail out. */
	drm_dev_unplug(&mx->drm);
	/* Stop the device and fail the jobs on the ring. */
	mxcore_job_cancel_all(mx, -ENODEV);
	/*
	 * The IRQ thread may have kicked the watchdog. Wait for that kick, then cancel the
	 * watchdog before devres drops the IRQ and the BAR. sched_fini disables it again when
	 * the drm_device is released; that second disable is harmless.
	 */
	synchronize_irq(mx->irq);
	mxcore_watchdog_shutdown(mx);
}

static const struct pci_device_id mxcore_pci_ids[] = {
	{ PCI_DEVICE(MXCORE_PCI_VENDOR, MXCORE_PCI_DEVICE) },
	{ }
};
MODULE_DEVICE_TABLE(pci, mxcore_pci_ids);

static struct pci_driver mxcore_pci_driver = {
	.name = DRIVER_NAME,
	.id_table = mxcore_pci_ids,
	.probe = mxcore_probe,
	.remove = mxcore_remove,
};
module_pci_driver(mxcore_pci_driver);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("MXCore MXFP4 GEMM accelerator (DRM accel)");
