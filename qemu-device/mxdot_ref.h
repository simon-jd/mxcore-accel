/* SPDX-License-Identifier: MIT */
/*
 * C reference for the mx_dot contract (contracts/mx_dot.md): one MXFP4 block dot product,
 * rounded once to binary32 (RNE), and the binary32 RNE addition used for the K-order sum.
 * Integer arithmetic only.
 */
#ifndef MXDOT_REF_H
#define MXDOT_REF_H

#include <stdint.h>

/* a/b: 32 E2M1 elements, element 2j in the low nibble of byte j; scales are E8M0. */
uint32_t mxdot_ref(const uint8_t a[16], uint8_t a_scale, const uint8_t b[16], uint8_t b_scale);

/* x + y in binary32, round to nearest even. Any NaN result is the canonical 0x7FC00000. */
uint32_t fp32_add_rne(uint32_t x, uint32_t y);

#endif
