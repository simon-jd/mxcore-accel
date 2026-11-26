# C reference vs RTL backend

The device computes each 32-element block dot product (`mx_dot`, contracts/mx_dot.md) with one of two backends:

- `backend=c`: `mxdot_ref`, our C reference, computed inline in QEMU.
- `backend=rtl`: H1's `rtl/mx_dot.sv` (ARCH=1, commit pinned in `docs/versions.md`), compiled by Verilator 5.020 into
  `build/rtl-backend/libmxdot_rtl.so` and driven through its valid/ready handshake cycle by cycle
  (`rtl-backend/mxdot_rtl.cpp`). The QEMU device runs it on a worker thread, off the BQL.

Everything else (descriptor ring, DMA, fp32 accumulation over K with `fp32_add_rne`, interrupts, driver) is shared.

## Bit-exactness

| Check | C | RTL |
|---|---|---|
| Host: H1's vectors (expected values from H1's Python reference model; `scripts/check-ref-vs-h1.sh`, C) and those plus `tests/host/sample.vec` (`make rtl-test`, RTL) | 101,276 lines, 0 mismatches | 101,283 lines, 0 mismatches (one at a time and streamed in batches of 4096) |
| qtests (`scripts/run-qtests.sh`, `MXCORE_QTEST_BACKEND=rtl`) | 13/13 | 12/12 (`fault_hooks` skipped: needs exact virtual-clock timing; `fault_error` runs on both). Counts from R5 in [runs.md](runs.md) |
| Guest suite, KASAN kernel (`scripts/run-vm.sh`, `MXCORE_DEVICE=...,backend=rtl,rtl-lib=...`) | PASS | PASS |

What each row proves differs by backend. The guest GEMM checks and the qtest `single_gemm` compare the device's C
matrix with expected values computed by `mxdot_ref` (the guest cases by `scripts/gen-gemm-case.py` through
`libmxdot_ref.so`, the qtest in the test itself). With `backend=c` the device computes with that same `mxdot_ref`,
so those checks test the plumbing (ring, DMA, matrix layout, accumulation order, fault recovery), not the arithmetic.
The arithmetic is checked on the host only: `mxdot_ref` against H1's vectors (independent expected values,
`scripts/check-ref-vs-h1.sh`) and against a host-double oracle, and `fp32_add_rne` against host float addition
(`make host-test`).

With `backend=rtl` the same guest checks compare H1's RTL with `mxdot_ref`. The ordinary guest and qtest cases draw
their scales from 118..137 (`scripts/gen-gemm-case.py`, the qtest's `rand_blocks`), so those block results are exact
and normal (or +0 when the block cancels). `gemm_extremes` is the guest end-to-end check that goes further, on C and
on RTL (R5 in [runs.md](runs.md)): NaN from an E8M0 NaN scale and from Inf + (-Inf); +/-Inf from overflow; FP32
subnormal results; and round-to-minus-zero block results, which sum to +0 because the K-sum starts at +0.0
([docs/device.md](../device.md)). Each R5 suite printed
`gemm_extremes: bit-exact, 24 elements, nan 10 inf 2 subnormal 3 negzero 0 zero_from_negzero 1`.
C never holds -0: `negzero` is 0 and `zero_from_negzero` is 1. Because each C element is a K-sum that starts at
+0.0, the guest check cannot see two block-level details: a -0 block result and a +0 one give the same C (+0), and
every NaN reaches C as the canonical `0x7FC00000`. So a backend that got the sign of a zero block or a NaN's payload
wrong would still pass `gemm_extremes`. Those details are checked on the host only: `make rtl-test` runs H1's vectors
through the RTL (H1's directed set covers each class, compared block by block), and `make host-test` covers
`mxdot_ref` and `fp32_add_rne` as above.

## Wall time per GEMM

Measured in the guest (KVM, KASAN+lockdep kernel) from the submit ioctl to the wait returning, as printed by
`mxgemm_test small|max`. The table is one run, R2 in [runs.md](runs.md) (`env MXCORE_SOURCES=<main checkout>/third_party
scripts/check-all.sh --clean` in a clean worktree at `4533804` on 2026-11-25, logs `out/wt1/serial-c-kasan.log` and
`out/wt1/serial-rtl-kasan.log`, git-ignored). The host was shared with other work (load average about 35), so all
times below are host-dependent; the line under the table gives the range over R0–R5.

| GEMM (M×N×K) | Blocks | C | RTL | RTL / C |
|---|---|---|---|---|
| 4×4×64 (`small`) | 32 | 0.4 ms | 2.8 ms | 7× |
| 256×256×4096 (`max`), first run | 8,388,608 | 722.4 ms | 10,451.2 ms (20 timeout extensions) | 14× |
| 256×256×4096 (`max`), after the 60 s stress | 8,388,608 | 356.1 ms | 10,344.8 ms (20 timeout extensions) | 29× |

Range over the KASAN-kernel runs R0–R5 in [runs.md](runs.md): `small` 0.3–1.8 ms C (R4 and R5 set 0.3, R3 sets 1.8),
0.4–2.8 ms RTL (R3 sets 0.4, R2 sets 2.8); `max` first run 345–757 ms C (R4 sets 345.0, R3 sets 757.2),
8,244–10,451 ms RTL (R4 sets 8,244.3, R2 sets 10,451.2; 16–20 extensions, R4 and R5 set 16, R2 sets 20); `max` after
the stress 338–786 ms C (R0 sets 338.2, R1 sets 786.0; the round-2 report does not say which of R1's three C runs,
KASAN or KCSAN, gave 786.0, and without it the KASAN maximum is R3's 479.7), 8,238.9–10,344.8 ms RTL (R5 sets 8,238.9,
R2 sets 10,344.8). Values of other full runs outside these ranges are listed in [runs.md](runs.md), "Values outside
the R0–R5 ranges". At a few ms, `small` is mostly scheduling noise on a loaded host.

The device's own cost for the small case is tiny: 1 µs + 32 × 2 ns ≈ 1.1 µs of virtual time, and with RTL 32 blocks
at the host rates below add well under 0.1 ms. The measured 0.3–2.8 ms is the guest software path around it: the
submit ioctl, `drm_sched` handing the job to `run_job`, the doorbell, the MSI-X interrupt and the driver's IRQ thread,
and the waiter waking up. For the max case the RTL backend costs about 0.98–1.25 µs per block over R0–R5 (each run's first RTL max in [runs.md](runs.md), divided by 8,388,608 blocks: 0.98 µs is R4's 8,244.3 ms, 1.25 µs is R2's 10,451.2 ms; R5's 8,267.8 ms is inside that). On the host,
`mxdot_tool --rtl` (`make rtl-test`) costs 0.91–1.18 µs per block when streamed (one block per Verilated cycle)
and 1.67–2.59 µs per isolated call (latency 2 plus handshake) over R0–R5; R5 sets both low ends (907 ns streamed and
1,674 ns isolated) and R1 both high ends. Measured values (streamed / isolated):
1,012 / 2,183 ns in R0 (`out/rtl-test-fix-wt.log`), 1,180 / 2,591 ns in R1, 955 / 1,766 ns in R2
(`out/wt1/check/rtl-test.log`), 936 / 1,730 ns in R3, 923 / 1,687 ns in R4, 907 / 1,674 ns in R5. Outside R0–R5:
1,234 / 2,676 ns in the round-1 recheck's `make rtl-test` (not a full regression), 920 / 1,706 ns on a less loaded
host (`out/rtl-test-3e73790.log`, a log that was not kept) and 893 / 1,636 ns in the round-4 acceptance run A4.

Stress throughput (60 s of mixed jobs with fault injection, same fault schedule for both) was 6,951 jobs completed
with C and 2,434 with RTL in R2; 8 and 9 resets (range over R0–R5: 5,247–8,110 C, set by R1 and R4; 2,434–2,858 RTL, set by R2 and R5; 8–10 resets).

## What the RTL speed forced

At 10.3–10.5 s in the run above (8.2–10.5 s over R0–R5) the max GEMM is far past the driver's 500 ms job timeout.
Two changes make that work without weakening hang detection:

1. **Device.** RTL computation runs on the `mxcore-rtl` worker thread, so guest MMIO and the vCPUs keep running.
   A new `PROGRESS` register (0x03C) counts blocks computed, and error code 5 reports a model that stops moving.
2. **Driver.** When a timeout fires, `timedout_job` polls `PROGRESS` (and the job's completion) every 10 ms for up to 200 ms. If it moved, the
   handler returns `NO_HANG` and the job gets another period, up to 120 periods (about 60 s); debugfs counts these as
   `extensions`. A job on a device that has stopped making progress is reset at the first timeout after it stopped
   plus the probe (`test_stall_inflight`: 690–734 ms over the runs in runs.md). The probe is long enough that a backend thread descheduled by a
loaded host, or a job that finishes shortly after its timeout, is not reset (`test_pause_at_timeout`). In both suites `reset_waiting`,
   `lost_irq` and `stress` behave the same as with C. With RTL the max GEMMs finished without a reset, so the
   extensions did their job.
