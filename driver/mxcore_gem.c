// SPDX-License-Identifier: GPL-2.0-only
/* mxcore-accel buffers: DMA-contiguous GEM objects from the GEM DMA helpers. */
#include <linux/slab.h>

#include <drm/drm_file.h>
#include <drm/drm_gem.h>
#include <drm/drm_vma_manager.h>
#include <uapi/drm/mxcore_accel.h>

#include "mxcore_drv.h"

static void mxcore_bo_free(struct drm_gem_object *obj)
{
	struct mxcore_dev *mx = to_mxcore(obj->dev);

	drm_gem_dma_free(to_drm_gem_dma_obj(obj));
	atomic_dec(&mx->bo_count);
}

static const struct drm_gem_object_funcs mxcore_bo_funcs = {
	.free = mxcore_bo_free,
	.print_info = drm_gem_dma_object_print_info,
	.get_sg_table = drm_gem_dma_object_get_sg_table,
	.vmap = drm_gem_dma_object_vmap,
	.mmap = drm_gem_dma_object_mmap,
	.vm_ops = &drm_gem_dma_vm_ops,
};

struct drm_gem_object *mxcore_gem_create_object(struct drm_device *drm, size_t size)
{
	struct mxcore_bo *bo = kzalloc_obj(*bo);

	if (!bo)
		return ERR_PTR(-ENOMEM);
	bo->dma.base.funcs = &mxcore_bo_funcs;
	/*
	 * Debug counter only: if drm_gem_object_init() then fails, the helper kfree()s the
	 * object without calling ->free.
	 */
	atomic_inc(&to_mxcore(drm)->bo_count);
	return &bo->dma.base;
}

int mxcore_bo_create_ioctl(struct drm_device *drm, void *data, struct drm_file *file)
{
	struct drm_mxcore_bo_create *args = data;
	struct drm_gem_dma_object *dma;
	int ret;

	if (args->pad || !args->size || args->size > MXCORE_MAX_BO_SIZE)
		return -EINVAL;
	dma = drm_gem_dma_create(drm, PAGE_ALIGN(args->size));
	if (IS_ERR(dma))
		return PTR_ERR(dma);
	ret = drm_gem_handle_create(file, &dma->base, &args->handle);
	drm_gem_object_put(&dma->base);		/* the handle holds the reference now */
	return ret;
}

int mxcore_bo_mmap_offset_ioctl(struct drm_device *drm, void *data, struct drm_file *file)
{
	struct drm_mxcore_bo_mmap_offset *args = data;
	struct drm_gem_object *obj;
	int ret;

	if (args->pad)
		return -EINVAL;
	obj = drm_gem_object_lookup(file, args->handle);
	if (!obj)
		return -ENOENT;
	ret = drm_gem_create_mmap_offset(obj);
	if (!ret)
		args->offset = drm_vma_node_offset_addr(&obj->vma_node);
	drm_gem_object_put(obj);
	return ret;
}
