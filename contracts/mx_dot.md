# Contract: `mx_dot` (shared by H1 `mxcore` and H3 `mxcore-accel`)

Fixed on 2026-11-24. H1 implements it in RTL and in the Python reference model; H3 implements it in C (`mxdot_ref`) and
later drives the H1 RTL through it. Changing anything here needs both plans updated in the same commit.

## Numbers (OCP Microscaling Formats v1.0)

- **Element E2M1** (4 bits): bit 3 sign, bits 2:1 exponent (bias 1), bit 0 mantissa. Magnitudes by code[2:0]:
  0→0, 1→0.5, 2→1.0, 3→1.5, 4→2.0, 5→3.0, 6→4.0, 7→6.0. No NaN, no Inf. Code 8 is −0.
- **Scale E8M0** (8 bits): value 2^(e−127); e = 0xFF is NaN.
- Let q(x) = 2·|value| ∈ {0,1,2,3,4,6,8,12}, signed by the sign bit. Then a product a·b = q(a)·q(b)/4 exactly.

## Result (the arithmetic definition)

For blocks A (32 elements, scale sa) and B (32 elements, scale sb):
1. If sa == 0xFF or sb == 0xFF: result is `0x7FC00000`.
2. S = Σ_{i=0..31} q(a_i)·q(b_i), an exact integer, |S| ≤ 4608.
3. If S == 0: result is `0x00000000` (+0.0, also when some products were −0 or cancelled).
4. Otherwise V = S · 2^(sa + sb − 256) exactly (the −256 is −127 −127 −2), and the result is V rounded **once** to
   IEEE-754 binary32 with round-to-nearest, ties-to-even: overflow gives ±Inf (`0x7F800000` / `0xFF800000`); results
   below the normal range become subnormals; a value that rounds to zero gives a zero with the sign of S.
5. Because |S| < 2^13, rounding (and ties) can only happen when the result is subnormal or overflows.

## Bit layout

- A block's 32 elements are one 128-bit vector; element i is bits [4i+3:4i] (element 0 in the least significant
  nibble).
- In C, `uint8_t e[16]` holds element 2j in the low nibble and element 2j+1 in the high nibble of `e[j]`.

## RTL ports

```systemverilog
module mx_dot #(parameter int ARCH = 1) (   // ARCH 1: one block per cycle; ARCH 0: 8 elements per cycle, 4 cycles per block
  input  logic         clk,
  input  logic         rst_n,                // synchronous, active low
  input  logic         in_valid,
  output logic         in_ready,
  input  logic [127:0] a_elems,
  input  logic [7:0]   a_scale,
  input  logic [127:0] b_elems,
  input  logic [7:0]   b_scale,
  output logic         out_valid,
  input  logic         out_ready,
  output logic [31:0]  out_fp32
);
```

- A transaction is accepted on a rising edge with `in_valid && in_ready`; inputs need to be stable only in that cycle.
- Results leave in acceptance order, one per accepted transaction.
- While `out_valid && !out_ready`, `out_valid` stays high and `out_fp32` does not change.
- During reset and on the cycle after it: `out_valid` is low; transactions in flight are dropped and produce no result.
- Latency is whatever the RTL needs; consumers use the handshake only. The RTL documents its latency per `ARCH`.

## C reference (H3)

```c
uint32_t mxdot_ref(const uint8_t a[16], uint8_t a_scale, const uint8_t b[16], uint8_t b_scale);
```

## Vector files (`mxcore/vectors/*.vec`)

ASCII, one transaction per line, lowercase hex, fields separated by one space, `#` starts a comment:

```
<a_elems: 32 hex digits> <a_scale: 2> <b_elems: 32> <b_scale: 2> <expected: 8>
```

The 128-bit element vectors are written most significant digit first (element 31's nibble is the first digit).
