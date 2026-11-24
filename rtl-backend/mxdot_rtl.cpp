// SPDX-License-Identifier: MIT
// mx_dot RTL backend: drives the Verilated H1 mx_dot (ARCH=1) through its valid/ready handshake, cycle by cycle.
//
// One cycle = inputs set with clk low, eval (combinational settle; the outputs seen now are what the posedge will
// sample), then clk high and eval (the posedge). A transfer happens on a posedge where valid && ready were high.
// mx_dot keeps results in order, so the n-th out_valid transfer is the n-th accepted block.
#include <cstdint>
#include <cstring>
#include <memory>

#include "Vmx_dot.h"
#include "verilated.h"
#include "mxdot_rtl.h"

#define API extern "C" __attribute__((visibility("default")))

namespace {

struct Ctx {
    std::unique_ptr<VerilatedContext> vctx;
    std::unique_ptr<Vmx_dot> top;
    uint64_t cycles = 0;
};

// 16 bytes, element 2j in the low nibble of byte j -> a 128-bit vector whose bits 4i+3..4i are element i,
// i.e. little-endian bytes; Verilator stores it as 4 x 32-bit words, word 0 = bits 31..0.
void put128(VlWide<4> &w, const uint8_t *p)
{
    for (int k = 0; k < 4; k++)
        w[k] = (uint32_t)p[4 * k] | (uint32_t)p[4 * k + 1] << 8 | (uint32_t)p[4 * k + 2] << 16 |
               (uint32_t)p[4 * k + 3] << 24;
}

// Settle with the current inputs (clk low): outputs now show what the coming posedge will sample.
void settle(Ctx *c)
{
    c->top->clk = 0;
    c->top->eval();
}

void posedge(Ctx *c)
{
    c->top->clk = 1;
    c->top->eval();
    c->cycles++;
}

// Upper bound on cycles without a transfer before we call the model stuck (latency is 2, skid buffer 1).
constexpr int STUCK = 64;

}  // namespace

API int mxdot_rtl_abi(void) { return MXDOT_RTL_ABI; }

API void *mxdot_rtl_new(void)
{
    Ctx *c = new (std::nothrow) Ctx;
    if (!c)
        return nullptr;
    c->vctx = std::make_unique<VerilatedContext>();
    c->top = std::make_unique<Vmx_dot>(c->vctx.get(), "mx_dot");
    Vmx_dot *t = c->top.get();
    t->in_valid = 0;
    t->out_ready = 1;
    t->rst_n = 0;
    for (int i = 0; i < 2; i++) {      // synchronous reset: two posedges with rst_n low
        settle(c);
        posedge(c);
    }
    t->rst_n = 1;
    return c;
}

API void mxdot_rtl_free(void *ctx)
{
    Ctx *c = static_cast<Ctx *>(ctx);
    if (c) {
        c->top->final();
        delete c;
    }
}

API int mxdot_rtl_dot_n(void *ctx, size_t n, const uint8_t *a, size_t a_stride, const uint8_t *b, size_t b_stride,
                        uint32_t *out)
{
    Ctx *c = static_cast<Ctx *>(ctx);
    Vmx_dot *t = c->top.get();
    size_t sent = 0, got = 0;
    int idle = 0;

    t->out_ready = 1;
    while (got < n) {
        t->in_valid = sent < n;
        if (sent < n) {
            put128(t->a_elems, a + sent * a_stride);
            t->a_scale = a[sent * a_stride + 16];
            put128(t->b_elems, b + sent * b_stride);
            t->b_scale = b[sent * b_stride + 16];
        }
        settle(c);
        bool moved = false;
        if (t->out_valid) {             // consumed at this posedge (out_ready is high)
            out[got++] = t->out_fp32;
            moved = true;
        }
        if (t->in_valid && t->in_ready) {
            sent++;
            moved = true;
        }
        posedge(c);
        idle = moved ? 0 : idle + 1;
        if (idle > STUCK) {
            t->in_valid = 0;
            return -1;
        }
    }
    t->in_valid = 0;
    return 0;
}

API uint32_t mxdot_rtl_dot(void *ctx, const uint8_t a[16], uint8_t a_scale, const uint8_t b[16], uint8_t b_scale)
{
    uint8_t sa[32], sb[32];
    uint32_t r = 0x7FC00000u;   // returned only if the model hangs, which the host tests would flag

    std::memcpy(sa, a, 16);
    sa[16] = a_scale;
    std::memcpy(sb, b, 16);
    sb[16] = b_scale;
    mxdot_rtl_dot_n(ctx, 1, sa, 32, sb, 32, &r);
    return r;
}

API uint64_t mxdot_rtl_cycles(void *ctx) { return static_cast<Ctx *>(ctx)->cycles; }
