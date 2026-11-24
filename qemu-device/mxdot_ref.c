/* SPDX-License-Identifier: MIT */
/*
 * C reference for the mx_dot contract (contracts/mx_dot.md). Integer arithmetic only.
 */
#include "mxdot_ref.h"

#define FP32_QNAN 0x7FC00000u
#define FP32_INF  0x7F800000u

/* q(x) = 2*|value| for E2M1 magnitude codes 0..7 */
static const int8_t q_tab[8] = {0, 1, 2, 3, 4, 6, 8, 12};

static int msb64(uint64_t v)
{
    int p = 0;
    while (v >>= 1)
        p++;
    return p;
}

/*
 * Round (m + f) * 2^e to binary32 with round-to-nearest-even, where 0 <= f < 1 and
 * f > 0 iff sticky. Returns the bit pattern with the given sign (0 or 0x80000000).
 * The sticky fraction only matters when bits are shifted out (shift > 0), which is
 * the case for every caller that sets it.
 */
static uint32_t pack_rne(uint32_t sign, uint64_t m, int e, int sticky)
{
    if (m == 0)
        return sign;

    int p = msb64(m);
    /* Result unit (ulp) exponent: 2^(p+e-23) for normals, never below 2^-149. */
    int shift = p - 23;
    if (e + shift < -149)
        shift = -149 - e;

    uint64_t mant;
    if (shift <= 0) {
        mant = m << -shift;            /* exact; p - shift <= 23, so no overflow */
    } else if (shift > 64) {
        mant = 0;                      /* m < 2^64 <= half ulp: rounds to zero */
    } else {
        uint64_t rem, half;
        if (shift == 64) {
            mant = 0;
            rem = m;
        } else {
            mant = m >> shift;
            rem = m & ((1ull << shift) - 1);
        }
        half = 1ull << (shift - 1);
        if (rem > half || (rem == half && (sticky || (mant & 1))))
            mant++;
    }
    int ue = e + shift;                /* value = mant * 2^ue */
    if (mant == (1ull << 24)) {
        mant >>= 1;
        ue++;
    }
    if (mant == 0)
        return sign;
    if (mant < (1ull << 23))           /* subnormal: ue == -149 */
        return sign | (uint32_t)mant;
    int be = ue + 150;                 /* biased exponent of a normal with 24-bit mant */
    if (be >= 255)
        return sign | FP32_INF;
    return sign | ((uint32_t)be << 23) | ((uint32_t)mant & 0x7FFFFF);
}

uint32_t mxdot_ref(const uint8_t a[16], uint8_t a_scale, const uint8_t b[16], uint8_t b_scale)
{
    if (a_scale == 0xFF || b_scale == 0xFF)
        return FP32_QNAN;

    int32_t s = 0;
    for (int i = 0; i < 32; i++) {
        int sh = (i & 1) * 4;
        int ca = (a[i / 2] >> sh) & 0xF;
        int cb = (b[i / 2] >> sh) & 0xF;
        int32_t prod = q_tab[ca & 7] * q_tab[cb & 7];
        s += ((ca ^ cb) & 8) ? -prod : prod;
    }
    if (s == 0)
        return 0;

    uint32_t sign = s < 0 ? 0x80000000u : 0;
    uint64_t mag = (uint64_t)(s < 0 ? -s : s);
    return pack_rne(sign, mag, (int)a_scale + (int)b_scale - 256, 0);
}

uint32_t fp32_add_rne(uint32_t x, uint32_t y)
{
    uint32_t ex = (x >> 23) & 0xFF, ey = (y >> 23) & 0xFF;
    uint32_t fx = x & 0x7FFFFF, fy = y & 0x7FFFFF;
    uint32_t sx = x & 0x80000000u, sy = y & 0x80000000u;

    if ((ex == 0xFF && fx) || (ey == 0xFF && fy))
        return FP32_QNAN;
    if (ex == 0xFF || ey == 0xFF) {
        if (ex == 0xFF && ey == 0xFF && sx != sy)
            return FP32_QNAN;
        return ex == 0xFF ? x : y;
    }
    if ((x & 0x7FFFFFFF) == 0 && (y & 0x7FFFFFFF) == 0)
        return sx & sy;                /* -0 only if both are -0 */
    if ((x & 0x7FFFFFFF) == 0)
        return y;
    if ((y & 0x7FFFFFFF) == 0)
        return x;

    /* value = m * 2^(E - 150), E >= 1 (subnormals use E = 1 without the hidden bit) */
    uint64_t mx = ex ? (fx | 0x800000u) : fx;
    uint64_t my = ey ? (fy | 0x800000u) : fy;
    int Ex = ex ? (int)ex : 1, Ey = ey ? (int)ey : 1;

    /* Order so that |x| >= |y|. */
    if (Ey > Ex || (Ey == Ex && my > mx)) {
        uint64_t tm = mx; mx = my; my = tm;
        int te = Ex; Ex = Ey; Ey = te;
        uint32_t ts = sx; sx = sy; sy = ts;
    }

    const int G = 39;                  /* guard bits: mantissas < 2^24, so < 2^63 after shift */
    uint64_t X = mx << G, Y;
    int d = Ex - Ey, sticky = 0;
    if (d >= 63) {
        Y = 0;
        sticky = my != 0;
    } else {
        uint64_t Ys = my << G;
        Y = Ys >> d;
        sticky = (Y << d) != Ys;
    }

    uint64_t m;
    if (sx == sy) {
        m = X + Y;
    } else {
        /* true difference lies in (X - Y - 1, X - Y) when sticky */
        m = X - Y - (uint64_t)sticky;
        if (m == 0 && !sticky)
            return 0;                  /* exact cancellation: +0 under RNE */
    }
    return pack_rne(sx, m, Ex - 150 - G, sticky);
}
