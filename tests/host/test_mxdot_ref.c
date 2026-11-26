// Host tests for mxdot_ref / fp32_add_rne (contracts/mx_dot.md).
// Hand-computed cases first, then randomized comparison against host double/float arithmetic
// (used only here, as an independent oracle; the implementation is integer-only).
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "mxdot_ref.h"

static int failures, checks;

#define CHECK_EQ(name, got, want)                                                          \
    do {                                                                                   \
        uint32_t g_ = (got), w_ = (want);                                                  \
        checks++;                                                                          \
        if (g_ != w_) {                                                                    \
            failures++;                                                                    \
            printf("FAIL %s: got 0x%08x want 0x%08x\n", (name), g_, w_);                   \
        }                                                                                  \
    } while (0)

// Set element i (0..31) of a block to a 4-bit code.
static void set_el(uint8_t e[16], int i, uint8_t code)
{
    int sh = (i & 1) ? 4 : 0;
    e[i / 2] = (uint8_t)((e[i / 2] & ~(0xF << sh)) | ((code & 0xF) << sh));
}

static uint32_t f2u(float f) { uint32_t u; memcpy(&u, &f, 4); return u; }
static float u2f(uint32_t u) { float f; memcpy(&f, &u, 4); return f; }

static void test_hand_cases(void)
{
    uint8_t a[16], b[16];

    // S = 1*1 + 2*2 = 5 (0.5*0.5 + 1*1 = 1.25), scales 127/127 -> 1.25
    memset(a, 0, 16); memset(b, 0, 16);
    set_el(a, 0, 1); set_el(a, 1, 2); set_el(b, 0, 1); set_el(b, 1, 2);
    CHECK_EQ("S=5 scales 127/127", mxdot_ref(a, 127, b, 127), 0x3FA00000);
    // Element 0 of A is code 1 (q=1) and element 0 of B is code 2 (q=2).
    // S = 2; scales 127/127 -> V = 2 * 2^-2 = 0.5. Reversing element order, or
    // swapping nibble order, of only one operand separates the codes, so S = 0.
    memset(a, 0, 16); memset(b, 0, 16);
    set_el(a, 0, 1); set_el(b, 0, 2);
    CHECK_EQ("el0 one-sided order", mxdot_ref(a, 127, b, 127), 0x3F000000);

    // NaN scale on A, on B (even with all-zero elements)
    CHECK_EQ("NaN scale A", mxdot_ref(a, 0xFF, b, 127), 0x7FC00000);
    CHECK_EQ("NaN scale B", mxdot_ref(a, 127, b, 0xFF), 0x7FC00000);
    memset(a, 0, 16);
    CHECK_EQ("NaN scale A, zero block", mxdot_ref(a, 0xFF, b, 0xFF), 0x7FC00000);

    // Cancellation: (+1)(+1) + (+1)(-1) + (-0)(+1) = 0 -> +0
    memset(a, 0, 16); memset(b, 0, 16);
    set_el(a, 0, 2); set_el(b, 0, 2);
    set_el(a, 1, 2); set_el(b, 1, 0xA);
    set_el(a, 2, 8); set_el(b, 2, 2);
    CHECK_EQ("cancellation", mxdot_ref(a, 200, b, 200), 0x00000000);
    // Only negative-zero products -> +0
    memset(a, 0, 16); memset(b, 0, 16);
    set_el(a, 0, 8); set_el(b, 0, 7);
    CHECK_EQ("-0 product", mxdot_ref(a, 127, b, 127), 0x00000000);

    // All code 7 (6.0), scales 0xFE: S = 4608, V = 4608 * 2^252 -> +Inf; negated -> -Inf
    memset(a, 0x77, 16); memset(b, 0x77, 16);
    CHECK_EQ("max -> +Inf", mxdot_ref(a, 0xFE, b, 0xFE), 0x7F800000);
    memset(a, 0xFF, 16);
    CHECK_EQ("max negated -> -Inf", mxdot_ref(a, 0xFE, b, 0xFE), 0xFF800000);
    // Largest finite: S = 4608 at 2^0 -> 4608*2^-? ; all 7s with scales 127/127: 4608/4 = 1152
    memset(a, 0x77, 16);
    CHECK_EQ("all 6.0 scales 127", mxdot_ref(a, 127, b, 127), f2u(1152.0f));

    // Subnormal ties: V = S * 2^-150 (sa + sb = 106)
    // S = 3 -> 1.5 ulp of 2^-149 -> ties to even 2 (rounds up)
    memset(a, 0, 16); memset(b, 0, 16);
    set_el(a, 0, 1); set_el(b, 0, 3);
    CHECK_EQ("subnormal tie up (S=3)", mxdot_ref(a, 53, b, 53), 0x00000002);
    // S = 5 -> 2.5 ulp -> ties to even 2 (rounds down)
    memset(a, 0, 16); memset(b, 0, 16);
    set_el(a, 0, 1); set_el(b, 0, 1); set_el(a, 1, 2); set_el(b, 1, 2);
    CHECK_EQ("subnormal tie down (S=5)", mxdot_ref(a, 53, b, 53), 0x00000002);
    // S = 3 at 2^-149 -> exact subnormal 3
    memset(a, 0, 16); memset(b, 0, 16);
    set_el(a, 0, 1); set_el(b, 0, 3);
    CHECK_EQ("exact subnormal", mxdot_ref(a, 54, b, 53), 0x00000003);
    // Round to signed zero: S = -1 at 2^-150 (tie to even 0) -> -0; S = +1 -> +0
    memset(a, 0, 16); memset(b, 0, 16);
    set_el(a, 0, 9); set_el(b, 0, 1);
    CHECK_EQ("round to -0", mxdot_ref(a, 53, b, 53), 0x80000000);
    set_el(a, 0, 1);
    CHECK_EQ("round to +0", mxdot_ref(a, 53, b, 53), 0x00000000);
    // Smallest normal: S=1 at 2^-126 (sa+sb = 130)
    CHECK_EQ("min normal", mxdot_ref(a, 65, b, 65), 0x00800000);
    // Tiny: scales 0/0 -> 2^-256 * S -> +0
    CHECK_EQ("underflow to +0", mxdot_ref(a, 0, b, 0), 0x00000000);
    // Largest subnormal rounding up into the normal range:
    // S = 4095 at 2^-161: 4095*2^-161 = (2^23 - 2^11 ... ) check against oracle below instead.
}

static void test_add_cases(void)
{
    CHECK_EQ("1+1", fp32_add_rne(0x3F800000, 0x3F800000), 0x40000000);
    CHECK_EQ("1+2^-24 tie to even", fp32_add_rne(0x3F800000, 0x33800000), 0x3F800000);
    CHECK_EQ("1+(2^-24+) up", fp32_add_rne(0x3F800000, 0x33800001), 0x3F800001);
    CHECK_EQ("(1+ulp)+2^-24 tie to even up", fp32_add_rne(0x3F800001, 0x33800000), 0x3F800002);
    CHECK_EQ("1.5 + -1.5 = +0", fp32_add_rne(0x3FC00000, 0xBFC00000), 0x00000000);
    CHECK_EQ("-0 + -0 = -0", fp32_add_rne(0x80000000, 0x80000000), 0x80000000);
    CHECK_EQ("+0 + -0 = +0", fp32_add_rne(0x00000000, 0x80000000), 0x00000000);
    CHECK_EQ("x + -0 = x", fp32_add_rne(0xC0400000, 0x80000000), 0xC0400000);
    CHECK_EQ("sub+sub", fp32_add_rne(0x00000001, 0x00000001), 0x00000002);
    CHECK_EQ("minnormal - minsub", fp32_add_rne(0x00800000, 0x80000001), 0x007FFFFF);
    CHECK_EQ("maxsub + minsub", fp32_add_rne(0x007FFFFF, 0x00000001), 0x00800000);
    CHECK_EQ("Inf + 1", fp32_add_rne(0x7F800000, 0x3F800000), 0x7F800000);
    CHECK_EQ("-Inf + 1", fp32_add_rne(0xFF800000, 0x3F800000), 0xFF800000);
    CHECK_EQ("Inf + -Inf", fp32_add_rne(0x7F800000, 0xFF800000), 0x7FC00000);
    CHECK_EQ("NaN + 1", fp32_add_rne(0x7FC00000, 0x3F800000), 0x7FC00000);
    CHECK_EQ("1 + NaN", fp32_add_rne(0x3F800000, 0x7FC00000), 0x7FC00000);
    CHECK_EQ("max + max = Inf", fp32_add_rne(0x7F7FFFFF, 0x7F7FFFFF), 0x7F800000);
    CHECK_EQ("big + tiny", fp32_add_rne(0x7F000000, 0x00000001), 0x7F000000);
    CHECK_EQ("1 - (1-2^-24)", fp32_add_rne(0x3F800000, 0xBF7FFFFF), 0x33800000);
}

static uint64_t rng = 0x9E3779B97F4A7C15ull;
static uint64_t next(void)
{
    rng ^= rng << 13; rng ^= rng >> 7; rng ^= rng << 17;
    return rng;
}

// Oracle: exact S via the q() table, V = S*2^(sa+sb-256) exactly in double, one rounding to float.
static uint32_t oracle_dot(const uint8_t a[16], uint8_t sa, const uint8_t b[16], uint8_t sb)
{
    static const int q[8] = {0, 1, 2, 3, 4, 6, 8, 12};
    if (sa == 0xFF || sb == 0xFF) return 0x7FC00000;
    long s = 0;
    for (int i = 0; i < 32; i++) {
        int ca = (a[i / 2] >> ((i & 1) * 4)) & 0xF, cb = (b[i / 2] >> ((i & 1) * 4)) & 0xF;
        int qa = q[ca & 7] * ((ca & 8) ? -1 : 1), qb = q[cb & 7] * ((cb & 8) ? -1 : 1);
        s += qa * qb;
    }
    if (s == 0) return 0;
    double v = ldexp((double)s, (int)sa + (int)sb - 256);
    return f2u((float)v);
}

static void test_random(void)
{
    uint8_t a[16], b[16];
    int bad = 0;
    for (int it = 0; it < 2000000; it++) {
        uint64_t r1 = next(), r2 = next(), r3 = next(), r4 = next(), r5 = next();
        memcpy(a, &r1, 8); memcpy(a + 8, &r2, 8); memcpy(b, &r3, 8); memcpy(b + 8, &r4, 8);
        // Sparse blocks too, so small S and exact ties are exercised.
        if (r5 & 1) for (int j = 0; j < 16; j++) if ((next() & 7) != 0) a[j] = 0;
        uint8_t sa = (uint8_t)(r5 >> 8), sb = (uint8_t)(r5 >> 16);
        if (r5 & 2) { sa = 40 + (r5 >> 24) % 40; sb = 40 + (r5 >> 32) % 40; } // subnormal region
        uint32_t g = mxdot_ref(a, sa, b, sb), w = oracle_dot(a, sa, b, sb);
        checks++;
        if (g != w && bad++ < 5) { failures++; printf("FAIL random dot it=%d sa=%u sb=%u got %08x want %08x\n", it, sa, sb, g, w); }
    }
    bad = 0;
    for (int it = 0; it < 4000000; it++) {
        uint32_t x = (uint32_t)next(), y = (uint32_t)next();
        if (it & 1) y = (y & 0x807FFFFF) | ((((x >> 23) & 0xFF) + (y >> 28) - 8) & 0xFF) << 23; // near exponents
        if ((it & 7) == 2) { x &= 0x80FFFFFF; y &= 0x80FFFFFF; }                               // subnormals
        float fx = u2f(x), fy = u2f(y);
        uint32_t w = f2u(fx + fy);
        if (isnan(fx) || isnan(fy) || isnan(fx + fy)) w = 0x7FC00000;
        uint32_t g = fp32_add_rne(x, y);
        checks++;
        if (g != w && bad++ < 5) { failures++; printf("FAIL random add %08x + %08x got %08x want %08x\n", x, y, g, w); }
    }
}

int main(void)
{
    test_hand_cases();
    test_add_cases();
    test_random();
    printf("%s: %d checks, %d failures\n", failures ? "FAIL" : "PASS", checks, failures);
    return failures ? 1 : 0;
}
