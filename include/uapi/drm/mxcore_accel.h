/* SPDX-License-Identifier: GPL-2.0-only WITH Linux-syscall-note */
/*
 * mxcore-accel DRM accel uapi (device node /dev/accel/accelN).
 *
 * Buffers are DMA-contiguous GEM objects. A/B hold MXFP4 blocks in 32-byte slots (16 bytes of
 * E2M1 elements, 1 byte E8M0 scale, 15 bytes zero): A is M rows x K/32 blocks, B is N columns x
 * K/32 blocks. C receives the row-major M x N binary32 result, little-endian. See
 * docs/device.md.
 *
 * Synchronisation is explicit: a job's completion is reported only by MXCORE_WAIT on the file
 * that submitted it. Buffers carry no implicit fences (nothing is added to their reservation
 * object), so a buffer exported with PRIME looks idle to dma-buf poll/sync while a job that
 * writes it is still queued or running.
 */
#ifndef _UAPI_DRM_MXCORE_ACCEL_H
#define _UAPI_DRM_MXCORE_ACCEL_H

#include "drm.h"

#if defined(__cplusplus)
extern "C" {
#endif

#define DRM_MXCORE_BO_CREATE		0x00
#define DRM_MXCORE_BO_MMAP_OFFSET	0x01
#define DRM_MXCORE_SUBMIT		0x02
#define DRM_MXCORE_WAIT			0x03

/*
 * Allocate a buffer of at least @size bytes (max 64 MiB); returns a per-file handle. A size of 0
 * or above 64 MiB, or a non-zero pad, is -EINVAL. The buffer is physically contiguous: without
 * CMA or an IOMMU (as on the reference guest) a size above 4 MiB, up to 64 MiB, fails with
 * -ENOMEM. One operand never needs more than 1 MiB.
 */
struct drm_mxcore_bo_create {
	__u64 size;
	__u32 handle;		/* out */
	__u32 pad;		/* must be 0 */
};

/*
 * Fake offset to pass to mmap() on the device node. An unknown handle is -ENOENT; a non-zero
 * pad is -EINVAL.
 */
struct drm_mxcore_bo_mmap_offset {
	__u32 handle;
	__u32 pad;		/* must be 0 */
	__u64 offset;		/* out */
};

/*
 * Queue C = A x B. Limits: 1 <= m, n <= 256; 32 <= k <= 4096, k % 32 == 0; a/b offsets 32-byte
 * aligned, c offset 4-byte aligned; every operand must lie inside its buffer. An unknown handle
 * is -ENOENT; anything else is -EINVAL before the device is touched. The buffers stay alive
 * until the job finishes, even if their handles are closed.
 */
struct drm_mxcore_submit {
	__u32 a_handle;
	__u32 b_handle;
	__u32 c_handle;
	__u32 pad;		/* must be 0 */
	__u64 a_offset;
	__u64 b_offset;
	__u64 c_offset;
	__u32 m;
	__u32 n;
	__u32 k;
	__u32 flags;		/* must be 0 */
	__u64 seq;		/* out: job sequence number, > 0 */
};

/*
 * Wait for job @seq. timeout_ns < 0 waits forever, 0 polls. The ioctl returns 0 and reports the
 * job in @status:
 *   0          done, C is valid;
 *   -ETIMEDOUT not finished within timeout_ns (never returned when timeout_ns < 0);
 *   -EIO       the job failed: it hung and the device was reset, or the device reported an
 *              error; C is not valid;
 *   -ENODEV    the device was removed while the job was queued or running.
 * An interrupted wait returns -EINTR/-ERESTARTSYS; a non-zero pad, or a seq never handed out
 * (seq 0 never is), returns -EINVAL.
 * A seq handed out to another open file reports 0 at once.
 */
struct drm_mxcore_wait {
	__u64 seq;
	__s64 timeout_ns;
	__s32 status;		/* out */
	__u32 pad;		/* must be 0 */
};

#define DRM_IOCTL_MXCORE_BO_CREATE \
	DRM_IOWR(DRM_COMMAND_BASE + DRM_MXCORE_BO_CREATE, struct drm_mxcore_bo_create)
#define DRM_IOCTL_MXCORE_BO_MMAP_OFFSET \
	DRM_IOWR(DRM_COMMAND_BASE + DRM_MXCORE_BO_MMAP_OFFSET, struct drm_mxcore_bo_mmap_offset)
#define DRM_IOCTL_MXCORE_SUBMIT \
	DRM_IOWR(DRM_COMMAND_BASE + DRM_MXCORE_SUBMIT, struct drm_mxcore_submit)
#define DRM_IOCTL_MXCORE_WAIT \
	DRM_IOWR(DRM_COMMAND_BASE + DRM_MXCORE_WAIT, struct drm_mxcore_wait)

#if defined(__cplusplus)
}
#endif

#endif
