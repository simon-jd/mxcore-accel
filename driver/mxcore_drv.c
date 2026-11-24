// SPDX-License-Identifier: GPL-2.0-only
/*
 * mxcore-accel: DRM accel driver for the mxcore-accel MXFP4 GEMM device (QEMU model, docs/device.md).
 */
#include <linux/debugfs.h>
#include <linux/dma-mapping.h>
#include <linux/interrupt.h>
#include <linux/io.h>
#include <linux/module.h>
#include <linux/pci.h>
#include <linux/seq_file.h>

#include <drm/drm_accel.h>
#include <drm/drm_drv.h>
#include <drm/drm_file.h>
#include <drm/drm_gem.h>
#include <drm/drm_ioctl.h>
#include <drm/drm_print.h>

#include "mxcore_hw.h"

#define DRIVER_NAME	"mxcore_accel"

struct mxcore_dev {
	struct drm_device drm;
	struct pci_dev *pdev;
	void __iomem *mmio;

	struct mxcore_desc *ring;
	dma_addr_t ring_dma;

	struct dentry *debugfs;
	atomic_t irq_count;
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
	mx_wr(mx, MXCORE_IRQ_STATUS, st);
	atomic_inc(&mx->irq_count);
	if (st & MXCORE_IRQ_ERROR)
		drm_err(&mx->drm, "device error, code %u\n", mx_rd(mx, MXCORE_ERROR_CODE));
	return IRQ_HANDLED;
}

static void mxcore_hw_init(struct mxcore_dev *mx)
{
	mx_wr(mx, MXCORE_IRQ_MASK, 0);
	mx_wr(mx, MXCORE_CTRL, MXCORE_CTRL_RESET);
	mx_wr(mx, MXCORE_RING_BASE_LO, lower_32_bits(mx->ring_dma));
	mx_wr(mx, MXCORE_RING_BASE_HI, upper_32_bits(mx->ring_dma));
	mx_wr(mx, MXCORE_RING_SIZE, MXCORE_RING_ENTRIES);
	mx_wr(mx, MXCORE_IRQ_STATUS, MXCORE_IRQ_ALL);
	mx_wr(mx, MXCORE_IRQ_MASK, MXCORE_IRQ_ALL);
	mx_wr(mx, MXCORE_CTRL, MXCORE_CTRL_ENABLE);
}

static void mxcore_hw_fini(struct mxcore_dev *mx)
{
	mx_wr(mx, MXCORE_IRQ_MASK, 0);
	mx_wr(mx, MXCORE_CTRL, MXCORE_CTRL_RESET);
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
	return 0;
}
DEFINE_SHOW_ATTRIBUTE(mxcore_regs);

DEFINE_DRM_ACCEL_FOPS(mxcore_fops);

static const struct drm_driver mxcore_drm_driver = {
	.driver_features = DRIVER_COMPUTE_ACCEL,
	.fops = &mxcore_fops,
	.name = DRIVER_NAME,
	.desc = "MXCore MXFP4 GEMM accelerator",
	.major = 0,
	.minor = 1,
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

	ret = pcim_enable_device(pdev);
	if (ret)
		return ret;
	mx->mmio = pcim_iomap_region(pdev, 0, DRIVER_NAME);
	if (IS_ERR(mx->mmio))
		return PTR_ERR(mx->mmio);

	hwid = mx_rd(mx, MXCORE_ID);
	if (hwid != MXCORE_ID_VALUE) {
		dev_err(dev, "unexpected ID 0x%08x\n", hwid);
		return -ENODEV;
	}

	ret = dma_set_mask_and_coherent(dev, DMA_BIT_MASK(64));
	if (ret)
		return ret;
	pci_set_master(pdev);

	mx->ring = dmam_alloc_coherent(dev, MXCORE_RING_ENTRIES * sizeof(struct mxcore_desc),
				       &mx->ring_dma, GFP_KERNEL);
	if (!mx->ring)
		return -ENOMEM;

	ret = pci_alloc_irq_vectors(pdev, 1, 1, PCI_IRQ_MSIX);
	if (ret < 0)
		return ret;
	irq = pci_irq_vector(pdev, 0);
	ret = devm_request_threaded_irq(dev, irq, mxcore_irq, mxcore_irq_thread, IRQF_ONESHOT,
					DRIVER_NAME, mx);
	if (ret)
		return ret;

	mxcore_hw_init(mx);

	ret = drm_dev_register(&mx->drm, 0);
	if (ret) {
		mxcore_hw_fini(mx);
		return ret;
	}

	mx->debugfs = debugfs_create_dir("mxcore", NULL);
	debugfs_create_file("regs", 0444, mx->debugfs, mx, &mxcore_regs_fops);

	drm_info(&mx->drm, "mxcore-accel v%08x backend %u, ring %u entries\n",
		 mx_rd(mx, MXCORE_VERSION), mx_rd(mx, MXCORE_BACKEND), MXCORE_RING_ENTRIES);
	return 0;
}

static void mxcore_remove(struct pci_dev *pdev)
{
	struct mxcore_dev *mx = pci_get_drvdata(pdev);

	debugfs_remove_recursive(mx->debugfs);
	drm_dev_unplug(&mx->drm);
	mxcore_hw_fini(mx);
	/* devres frees the IRQ (synchronizing the thread), the ring and the BAR mapping after this */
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
