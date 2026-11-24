/*
 * Whole-GEMM reference on top of mxdot_ref/fp32_add_rne, for scripts/gen-gemm-case.py (ctypes).
 * Layout as in docs/device.md: A is m rows x k/32 blocks, B is n columns x k/32 blocks, 32-byte slots
 * (16 element bytes, scale in byte 16); C is row-major m x n binary32 bit patterns (host order).
 */
#include <stdint.h>
#include "../../qemu-device/mxdot_ref.h"

void mxgemm_ref(const uint8_t *a, const uint8_t *b, uint32_t *c, uint32_t m, uint32_t n, uint32_t k);

void mxgemm_ref(const uint8_t *a, const uint8_t *b, uint32_t *c, uint32_t m, uint32_t n, uint32_t k)
{
    uint32_t kb = k / 32;
    for (uint32_t i = 0; i < m; i++) {
        for (uint32_t j = 0; j < n; j++) {
            const uint8_t *ab = a + (uint64_t)i * kb * 32, *bb = b + (uint64_t)j * kb * 32;
            uint32_t acc = 0;
            for (uint32_t q = 0; q < kb; q++, ab += 32, bb += 32)
                acc = fp32_add_rne(acc, mxdot_ref(ab, ab[16], bb, bb[16]));
            c[(uint64_t)i * n + j] = acc;
        }
    }
}
