/* SPDX-License-Identifier: MIT */
/*
 * mx_dot RTL backend: H1's rtl/mx_dot.sv (ARCH=1) compiled by Verilator, driven cycle by cycle through its
 * valid/ready handshake. C ABI so QEMU (C) can load it with g_module_open and the host tests with dlopen.
 * Operand layout as mxdot_ref: 32 E2M1 elements, element 2j in the low nibble of byte j; scales E8M0.
 * A context is single-threaded.
 */
#ifndef MXDOT_RTL_H
#define MXDOT_RTL_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MXDOT_RTL_ABI 1

/* ABI version of the loaded library; the caller checks it equals MXDOT_RTL_ABI. */
int mxdot_rtl_abi(void);
/* Build the model and hold it in reset for two cycles. NULL on allocation failure. */
void *mxdot_rtl_new(void);
void mxdot_rtl_free(void *ctx);
/* One block: present it, wait for in_ready, then for out_valid. */
uint32_t mxdot_rtl_dot(void *ctx, const uint8_t a[16], uint8_t a_scale, const uint8_t b[16], uint8_t b_scale);
/*
 * n blocks streamed back to back (one per cycle while the pipeline accepts): block i is a + i*a_stride with its
 * scale at byte 16 of the slot (the device's 32-byte operand slot), likewise b. Results in order into out[0..n).
 * Returns 0, or -1 if the model stopped making progress (then out is incomplete).
 */
int mxdot_rtl_dot_n(void *ctx, size_t n, const uint8_t *a, size_t a_stride, const uint8_t *b, size_t b_stride,
                    uint32_t *out);
/* Clock cycles simulated so far by this context. */
uint64_t mxdot_rtl_cycles(void *ctx);

#ifdef __cplusplus
}
#endif

#endif
