#!/usr/bin/env python3
"""Generate an mxcore GEMM test case with host-computed expected C.

Usage: scripts/gen-gemm-case.py NAME M N K [--seed S]  ->  out/cases/NAME.bin

File format (little endian): b"MXGC", u32 m, u32 n, u32 k, then A (m*k/32 slots of 32 bytes),
B (n*k/32 slots), C (m*n u32 binary32 bit patterns). Expected C comes from mxdot_ref + fp32_add_rne
(build/host/libmxdot_ref.so, built by `make build/host/libmxdot_ref.so`).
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


def blocks(rng, count):
    out = bytearray(count * 32)
    for s in range(count):
        base = s * 32
        out[base:base + 16] = bytes(rng.getrandbits(8) for _ in range(16))
        # Scales 118..137 keep products well inside normal binary32 range while still exercising
        # rounding, cancellation and subnormal-free accumulation.
        out[base + 16] = rng.randint(118, 137)
    return bytes(out)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("name")
    ap.add_argument("m", type=int)
    ap.add_argument("n", type=int)
    ap.add_argument("k", type=int)
    ap.add_argument("--seed", type=int, default=None)
    args = ap.parse_args()
    if not (1 <= args.m <= 256 and 1 <= args.n <= 256 and 32 <= args.k <= 4096 and args.k % 32 == 0):
        sys.exit("gen-gemm-case: sizes outside device limits")

    subprocess.run(["make", "-s", "-C", ROOT, "build/host/libmxdot_ref.so"], check=True)
    lib = ctypes.CDLL(LIB)
    lib.mxgemm_ref.argtypes = [ctypes.c_char_p, ctypes.c_char_p, ctypes.c_void_p,
                               ctypes.c_uint32, ctypes.c_uint32, ctypes.c_uint32]
    lib.mxgemm_ref.restype = None

    seed = args.seed if args.seed is not None else zlib.crc32(
        ("%s/%d/%d/%d" % (args.name, args.m, args.n, args.k)).encode())
    rng = random.Random(seed)
    kb = args.k // 32
    a = blocks(rng, args.m * kb)
    b = blocks(rng, args.n * kb)
    c = (ctypes.c_uint32 * (args.m * args.n))()
    lib.mxgemm_ref(a, b, c, args.m, args.n, args.k)

    os.makedirs(os.path.join(ROOT, "out", "cases"), exist_ok=True)
    path = os.path.join(ROOT, "out", "cases", args.name + ".bin")
    with open(path, "wb") as f:
        f.write(b"MXGC" + struct.pack("<III", args.m, args.n, args.k))
        f.write(a)
        f.write(b)
        f.write(struct.pack("<%dI" % (args.m * args.n), *c))
    print("gen-gemm-case: %s %dx%dx%d seed %d" % (path, args.m, args.n, args.k, seed))


if __name__ == "__main__":
    main()
