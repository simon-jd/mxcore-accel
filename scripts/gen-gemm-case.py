#!/usr/bin/env python3
"""Generate an mxcore GEMM test case with host-computed expected C.

Usage:
  scripts/gen-gemm-case.py NAME M N K [--seed S]  ->  out/cases/NAME.bin
  scripts/gen-gemm-case.py --extremes NAME        ->  out/cases/NAME.bin

File format (little endian): b"MXGC", u32 m, u32 n, u32 k, then A (m*k/32 slots of 32 bytes),
B (n*k/32 slots), C (m*n u32 binary32 bit patterns). Expected C comes from mxgemm_ref
(mxdot_ref + fp32_add_rne in build/host/libmxdot_ref.so). load_case reads exactly those bytes
and ignores anything after C.

--extremes builds one k>=64 case whose C contains NaN (E8M0 scale 0xFF on A and on B, and
+Inf + -Inf in the K-sum), +/-Inf, FP32 subnormals, and at least one element whose every block
is a round-to-minus-zero result. It appends b"MXZ0" and u32 e, the count of C elements whose
word is +0 because every block pair was 0x80000000. The K-sum starts at +0, so those elements
are 0x00000000 and C holds no 0x80000000.
"""
import argparse
import ctypes
import os
import random
import struct
import subprocess
import sys
import zlib

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
LIB = os.path.join(ROOT, "build", "host", "libmxdot_ref.so")

# Hand patterns from tests/host/test_mxdot_ref.c. Element 0 is the low nibble of byte 0.
NEGZERO_A = (9, 53)    # code 9 x code 1 at scales 53/53 rounds to -0 (0x80000000)
NEGZERO_B = (1, 53)
SUB_A = (1, 54)        # S=3 at 2^-149 is the exact subnormal 0x00000003
SUB_B = (3, 53)
POS_FILL = (0x77, 0xFE)  # every element code 7, scale 0xFE -> +Inf
NEG_FILL = (0xFF, 0xFE)  # negated, same B -> -Inf


def blocks(rng, count):
    out = bytearray(count * 32)
    for s in range(count):
        base = s * 32
        out[base:base + 16] = bytes(rng.getrandbits(8) for _ in range(16))
        # Scales 118..137 keep products well inside normal binary32 range while still exercising
        # rounding, cancellation and subnormal-free accumulation.
        out[base + 16] = rng.randint(118, 137)
    return bytes(out)


def set_nibble(slot, index, code):
    shift = 4 if index & 1 else 0
    byte = index // 2
    slot[byte] = (slot[byte] & ~(0xF << shift)) | ((code & 0xF) << shift)


def slot_one(code, scale):
    s = bytearray(32)
    set_nibble(s, 0, code)
    s[16] = scale
    return bytes(s)


def slot_fill(byte, scale):
    s = bytearray(32)
    for i in range(16):
        s[i] = byte
    s[16] = scale
    return bytes(s)


def slot_scale(scale):
    s = bytearray(32)
    s[16] = scale
    return bytes(s)


def put_slot(buf, major, q, kb, slot):
    off = (major * kb + q) * 32
    buf[off:off + 32] = slot


def load_lib():
    subprocess.run(["make", "-s", "-C", ROOT, "build/host/libmxdot_ref.so"], check=True)
    lib = ctypes.CDLL(LIB)
    lib.mxgemm_ref.argtypes = [ctypes.c_char_p, ctypes.c_char_p, ctypes.c_void_p,
                               ctypes.c_uint32, ctypes.c_uint32, ctypes.c_uint32]
    lib.mxgemm_ref.restype = None
    lib.mxdot_ref.argtypes = [ctypes.c_char_p, ctypes.c_uint8, ctypes.c_char_p, ctypes.c_uint8]
    lib.mxdot_ref.restype = ctypes.c_uint32
    return lib


def block_dot(lib, a, b, i, j, q, kb):
    ab = a[(i * kb + q) * 32:(i * kb + q) * 32 + 32]
    bb = b[(j * kb + q) * 32:(j * kb + q) * 32 + 32]
    return lib.mxdot_ref(ab, ab[16], bb, bb[16]) & 0xFFFFFFFF


def classify(words):
    nan = inf = sub = negzero = bad_nan = 0
    for w in words:
        exp = (w >> 23) & 0xFF
        frac = w & 0x7FFFFF
        if exp == 0xFF and frac:
            nan += 1
            if w != 0x7FC00000:
                bad_nan += 1
        elif w in (0x7F800000, 0xFF800000):
            inf += 1
        elif exp == 0 and frac:
            sub += 1
        # +0 is 0x00000000 and is not a negative zero.
        if w == 0x80000000:
            negzero += 1
    return nan, inf, sub, negzero, bad_nan


def build_extremes(lib):
    """6x4x64. Rows are independent; each phenomenon pairs one row with one column.

    row 0 / col 0: every block is the round-to-minus-zero pattern (e counts this +0).
    row 1 / col 1: both blocks overflow to +Inf.
    row 2 / col 1: both blocks overflow to -Inf.
    row 3 / col 1: block 0 is +Inf and block 1 is -Inf, so the K-sum is a NaN.
    row 4 / col 0: A's block 0 scale is 0xFF (NaN) and B's scale is not.
    row 0 / col 3: B's block 0 scale is 0xFF (NaN) and A's scale is not.
    row 5 / col 2: block 0 is an exact subnormal and block 1 is +0.
    Other cells are whatever those rows and columns produce. None may be 0x80000000.
    """
    m, n, k = 6, 4, 64
    kb = k // 32
    a = bytearray(m * kb * 32)
    b = bytearray(n * kb * 32)
    nz_a = slot_one(*NEGZERO_A)
    nz_b = slot_one(*NEGZERO_B)
    pos = slot_fill(*POS_FILL)
    neg = slot_fill(*NEG_FILL)
    sub_a = slot_one(*SUB_A)
    sub_b = slot_one(*SUB_B)
    nan = slot_scale(0xFF)
    quiet = slot_scale(127)

    for q in range(kb):
        put_slot(a, 0, q, kb, nz_a)
        put_slot(a, 1, q, kb, pos)
        put_slot(a, 2, q, kb, neg)
        put_slot(b, 0, q, kb, nz_b)
        put_slot(b, 1, q, kb, pos)
        put_slot(b, 2, q, kb, sub_b)
    put_slot(a, 3, 0, kb, pos)
    put_slot(a, 3, 1, kb, neg)
    put_slot(a, 4, 0, kb, nan)
    put_slot(a, 4, 1, kb, quiet)
    put_slot(a, 5, 0, kb, sub_a)
    put_slot(a, 5, 1, kb, quiet)
    put_slot(b, 3, 0, kb, nan)
    put_slot(b, 3, 1, kb, quiet)

    a, b = bytes(a), bytes(b)
    cbuf = (ctypes.c_uint32 * (m * n))()
    lib.mxgemm_ref(a, b, cbuf, m, n, k)
    words = [cbuf[t] & 0xFFFFFFFF for t in range(m * n)]

    e = 0
    for i in range(m):
        for j in range(n):
            dots = [block_dot(lib, a, b, i, j, q, kb) for q in range(kb)]
            if words[i * n + j] == 0x00000000 and all(d == 0x80000000 for d in dots):
                e += 1

    def at(i, j):
        return words[i * n + j]

    checks = (
        (at(0, 0) == 0x00000000, "C[0][0] zero-from-minus-zero is 0x%08x" % at(0, 0)),
        (all(block_dot(lib, a, b, 0, 0, q, kb) == 0x80000000 for q in range(kb)),
         "C[0][0] blocks are not all 0x80000000"),
        (at(1, 1) == 0x7F800000, "C[1][1] +Inf is 0x%08x" % at(1, 1)),
        (at(2, 1) == 0xFF800000, "C[2][1] -Inf is 0x%08x" % at(2, 1)),
        (block_dot(lib, a, b, 3, 1, 0, kb) == 0x7F800000 and
         block_dot(lib, a, b, 3, 1, 1, kb) == 0xFF800000 and
         at(3, 1) == 0x7FC00000,
         "C[3][1] Inf+(-Inf) is 0x%08x (blocks 0x%08x 0x%08x)" % (
             at(3, 1), block_dot(lib, a, b, 3, 1, 0, kb), block_dot(lib, a, b, 3, 1, 1, kb))),
        (a[(4 * kb) * 32 + 16] == 0xFF and b[16] != 0xFF and at(4, 0) == 0x7FC00000,
         "C[4][0] NaN from A's 0xFF scale is 0x%08x" % at(4, 0)),
        (b[(3 * kb) * 32 + 16] == 0xFF and a[16] != 0xFF and at(0, 3) == 0x7FC00000,
         "C[0][3] NaN from B's 0xFF scale is 0x%08x" % at(0, 3)),
        (((at(5, 2) >> 23) & 0xFF) == 0 and (at(5, 2) & 0x7FFFFF) != 0,
         "C[5][2] subnormal is 0x%08x" % at(5, 2)),
    )
    for ok, msg in checks:
        if not ok:
            sys.exit("gen-gemm-case: extremes " + msg)

    nan, inf, sub, negzero, bad_nan = classify(words)
    if nan == 0 or inf == 0 or sub == 0 or e == 0 or negzero != 0 or bad_nan:
        sys.exit("gen-gemm-case: extremes rejected: nan %d inf %d subnormal %d "
                 "negzero %d zero_from_negzero %d bad_nan %d" % (
                     nan, inf, sub, negzero, e, bad_nan))
    return m, n, k, a, b, words, e


def write_case(name, m, n, k, a, b, words, trailer=b""):
    os.makedirs(os.path.join(ROOT, "out", "cases"), exist_ok=True)
    path = os.path.join(ROOT, "out", "cases", name + ".bin")
    with open(path, "wb") as f:
        f.write(b"MXGC" + struct.pack("<III", m, n, k))
        f.write(a)
        f.write(b)
        f.write(struct.pack("<%dI" % (m * n), *words))
        f.write(trailer)
    return path


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--extremes", action="store_true",
                    help="one k>=64 case covering NaN, Inf, subnormals and zero-from-minus-zero")
    ap.add_argument("name")
    ap.add_argument("m", type=int, nargs="?")
    ap.add_argument("n", type=int, nargs="?")
    ap.add_argument("k", type=int, nargs="?")
    ap.add_argument("--seed", type=int, default=None)
    args = ap.parse_args()
    lib = load_lib()

    if args.extremes:
        if args.m is not None or args.n is not None or args.k is not None or args.seed is not None:
            sys.exit("gen-gemm-case: --extremes takes only NAME")
        m, n, k, a, b, words, e = build_extremes(lib)
        path = write_case(args.name, m, n, k, a, b, words, b"MXZ0" + struct.pack("<I", e))
        nan, inf, sub, negzero, _bad = classify(words)
        print("gen-gemm-case: %s %dx%dx%d nan %d inf %d subnormal %d negzero %d zero_from_negzero %d" % (
            path, m, n, k, nan, inf, sub, negzero, e))
        return

    if args.m is None or args.n is None or args.k is None:
        sys.exit("gen-gemm-case: NAME M N K [--seed S]")
    if not (1 <= args.m <= 256 and 1 <= args.n <= 256 and 32 <= args.k <= 4096 and args.k % 32 == 0):
        sys.exit("gen-gemm-case: sizes outside device limits")

    seed = args.seed if args.seed is not None else zlib.crc32(
        ("%s/%d/%d/%d" % (args.name, args.m, args.n, args.k)).encode())
    rng = random.Random(seed)
    kb = args.k // 32
    a = blocks(rng, args.m * kb)
    b = blocks(rng, args.n * kb)
    c = (ctypes.c_uint32 * (args.m * args.n))()
    lib.mxgemm_ref(a, b, c, args.m, args.n, args.k)
    words = [c[t] & 0xFFFFFFFF for t in range(args.m * args.n)]
    path = write_case(args.name, args.m, args.n, args.k, a, b, words)
    print("gen-gemm-case: %s %dx%dx%d seed %d" % (path, args.m, args.n, args.k, seed))


if __name__ == "__main__":
    main()
