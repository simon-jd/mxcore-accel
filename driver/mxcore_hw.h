/* SPDX-License-Identifier: GPL-2.0-only */
/* mxcore-accel hardware interface (docs/device.md). */
#ifndef MXCORE_HW_H
#define MXCORE_HW_H

#include <linux/bits.h>
#include <linux/types.h>

#define MXCORE_PCI_VENDOR	0x1234
#define MXCORE_PCI_DEVICE	0x11f7

#define MXCORE_ID_VALUE		0x4D584331u	/* "MXC1" */

#define MXCORE_ID		0x000
#define MXCORE_VERSION		0x004
#define MXCORE_CTRL		0x008
#define MXCORE_STATUS		0x00C
#define MXCORE_IRQ_STATUS	0x010
#define MXCORE_IRQ_MASK		0x014
#define MXCORE_RING_BASE_LO	0x018
#define MXCORE_RING_BASE_HI	0x01C
#define MXCORE_RING_SIZE	0x020
#define MXCORE_RING_TAIL	0x024
#define MXCORE_RING_HEAD	0x028
#define MXCORE_DONE_SEQ_LO	0x02C
#define MXCORE_DONE_SEQ_HI	0x030
#define MXCORE_ERROR_CODE	0x034
#define MXCORE_BACKEND		0x038
#define MXCORE_PROGRESS		0x03C	/* free-running count of block dot products */

#define MXCORE_CTRL_ENABLE	BIT(0)
#define MXCORE_CTRL_RESET	BIT(1)
#define MXCORE_STATUS_BUSY	BIT(0)
#define MXCORE_STATUS_ERROR	BIT(1)
#define MXCORE_IRQ_DONE		BIT(0)
#define MXCORE_IRQ_ERROR	BIT(1)
#define MXCORE_IRQ_ALL		(MXCORE_IRQ_DONE | MXCORE_IRQ_ERROR)

#define MXCORE_ERR_NONE		0
#define MXCORE_ERR_BAD_SIZE	1
#define MXCORE_ERR_DMA		2
#define MXCORE_ERR_RING		4
#define MXCORE_ERR_BACKEND	5

#define MXCORE_RING_ENTRIES	256
#define MXCORE_MAX_MN		256
#define MXCORE_MIN_K		32
#define MXCORE_MAX_K		4096
#define MXCORE_BLOCK_ELEMS	32	/* E2M1 elements per MXFP4 block, so K % 32 == 0 */
#define MXCORE_BLOCK_SLOT	32	/* bytes per MXFP4 block in A/B */

struct mxcore_desc {
	__le64 a_addr;
	__le64 b_addr;
	__le64 c_addr;
	__le32 m;
	__le32 n;
	__le32 k;
	__le32 flags;
	__le64 seq;
	u8 rsvd[16];
};

static_assert(sizeof(struct mxcore_desc) == 64);

#endif
