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
| qtests (`scripts/run-qtests.sh`, `MXCORE_QTEST_BACKEND=rtl`) | 12/12 | 11/11 (`fault_hooks` skipped: needs exact virtual-clock timing). Counts from R4 in [runs.md](runs.md) |
| Guest suite, KASAN kernel (`scripts/run-vm.sh`, `MXCORE_DEVICE=...,backend=rtl,rtl-lib=...`) | PASS | PASS |

What each row proves differs by backend. The guest GEMM checks and the qtest `single_gemm` compare the device's C
matrix with expected values computed by `mxdot_ref` (the guest cases by `scripts/gen-gemm-case.py` through
`libmxdot_ref.so`, the qtest in the test itself). With `backend=c` the device computes with that same `mxdot_ref`,
so those checks test the plumbing (ring, DMA, matrix layout, accumulation order, fault recovery), not the arithmetic.
The arithmetic is checked on the host only: `mxdot_ref` against H1's vectors (independent expected values,
`scripts/check-ref-vs-h1.sh`) and against a host-double oracle, and `fp32_add_rne` against host float addition
(`make host-test`).

With `backend=rtl` the same guest checks compare H1's RTL with `mxdot_ref`, but only on what those cases contain.
Every guest and qtest case draws its scales from 118..137 (`scripts/gen-gemm-case.py`, the qtest's `rand_blocks`), so
every block result is exact and normal (or +0 when the block cancels), and the sum over K is the device's
`fp32_add_rne` on both sides. End to end, the RTL run therefore checks H1's element decoding, products, signs and
scale handling for such blocks, and the glue around the model (handshake, streamed batches, worker thread,
PROGRESS). It does not check rounding: NaN scales, overflow to Inf, subnormal results and their ties, and signed zero
never reach the device, and the K-sum is never compared with an independent implementation. Those cases are checked
on the host: `make rtl-test` runs H1's vectors through the RTL (H1's directed set covers each of these classes), and
`make host-test` covers `mxdot_ref` and `fp32_add_rne` as above.

## Wall time per GEMM

Measured in the guest (KVM, KASAN+lockdep kernel) from the submit ioctl to the wait returning, as printed by
`mxgemm_test small|max`. The table is one run, R2 in [runs.md](runs.md) (`env MXCORE_SOURCES=<main checkout>/third_party
scripts/check-all.sh --clean` in a clean worktree at `4533804` on 2026-11-25, logs `out/wt1/serial-c-kasan.log` and
`out/wt1/serial-rtl-kasan.log`, git-ignored). The host was shared with other work (load average about 35), so all
times below are host-dependent; the line under the table gives the range over all runs that day.

| GEMM (M×N×K) | Blocks | C | RTL | RTL / C |
|---|---|---|---|---|
| 4×4×64 (`small`) | 32 | 0.4 ms | 2.8 ms | 7× |
| 256×256×4096 (`max`), first run | 8,388,608 | 722.4 ms | 10,451.2 ms (20 timeout extensions) | 14× |
| 256×256×4096 (`max`), after the 60 s stress | 8,388,608 | 356.1 ms | 10,344.8 ms (20 timeout extensions) | 29× |

Range over the KASAN-kernel runs R0–R4 in [runs.md](runs.md): `small` 0.3–1.8 ms C,
0.4–2.8 ms RTL; `max` first run 345–757 ms C, 8,244–10,451 ms RTL (16–20 extensions); `max` after the stress
338–786 ms C, 8,362–10,345 ms RTL. At a few ms, `small` is mostly scheduling noise on a loaded host.

The device's own cost for the small case is tiny: 1 µs + 32 × 2 ns ≈ 1.1 µs of virtual time, and with RTL 32 blocks
at the host rates below add well under 0.1 ms. The measured 0.3–2.8 ms is the guest software path around it: the
submit ioctl, `drm_sched` handing the job to `run_job`, the doorbell, the MSI-X interrupt and the driver's IRQ thread,
and the waiter waking up. For the max case the RTL backend costs about 0.98–1.25 µs per block over R0–R4 (each run's first RTL max in [runs.md](runs.md), divided by 8,388,608 blocks: 0.98 µs is R4's 8,244.3 ms, 1.25 µs is R2's 10,451.2 ms). On the host,
`mxdot_tool --rtl` (`make rtl-test`) costs about 0.9–1.2 µs per block when streamed (one block per Verilated cycle)
and about 1.7–2.7 µs per isolated call (latency 2 plus handshake; R4 measured 1,687 ns), depending on host load. Measured values
(streamed / isolated):
1,012 / 2,183 ns in R0 (`out/rtl-test-fix-wt.log`), 1,180 / 2,591 ns in R1, 955 / 1,766 ns in R2
(`out/wt1/check/rtl-test.log`), 936 / 1,730 ns in R3, 923 / 1,687 ns in R4, 1,234 / 2,676 ns in the round-1 recheck's `make rtl-test` (not
a full regression), 920 / 1,706 ns on a less loaded host (`out/rtl-test-3e73790.log`).

Stress throughput (60 s of mixed jobs with fault injection, same fault schedule for both) was 6,951 jobs completed
with C and 2,434 with RTL in R2; 8 and 9 resets (range over R0–R4: 5,247–8,110 C, 2,434–2,814 RTL, 8–10 resets).

## What the RTL speed forced

At 10.3–10.5 s in the run above (8.2–10.5 s over R0–R4) the max GEMM is far past the driver's 500 ms job timeout.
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
