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
| qtests (`scripts/run-qtests.sh`, `MXCORE_QTEST_BACKEND=rtl`) | 6/6 | 5/5 (`fault_hooks` skipped: needs exact virtual-clock timing) |
| Guest suite, KASAN kernel (`scripts/run-vm.sh`, `MXCORE_DEVICE=...,backend=rtl,rtl-lib=...`) | PASS | PASS |

What each row proves differs by backend. The guest GEMM checks and the qtest `single_gemm` compare the device's C
matrix with expected values computed by `mxdot_ref` (the guest cases by `scripts/gen-gemm-case.py` through
`libmxdot_ref.so`, the qtest in the test itself). With `backend=c` the device computes with that same `mxdot_ref`,
so those checks test the plumbing (ring, DMA, matrix layout, accumulation order, fault recovery), not the arithmetic.
The arithmetic of `mxdot_ref` is checked on the host only: against H1's vectors (independent expected values) and
against a host-double oracle (`make host-test`). With `backend=rtl` the same guest checks compare H1's RTL with
`mxdot_ref`, which is an independent arithmetic check end to end.

## Wall time per GEMM

Measured in the guest (KVM, KASAN+lockdep kernel) from the submit ioctl to the wait returning, as printed by
`mxgemm_test small|max`. Source: `scripts/check-all.sh --clean` in a clean worktree on 2026-11-25, logs
`out/serial-c-kasan.log` and `out/serial-rtl-kasan.log`. The host's load average was about 35 during that run (other
work on the machine), so all times below are slower than on an idle host and vary from run to run.

| GEMM (M×N×K) | Blocks | C | RTL | RTL / C |
|---|---|---|---|---|
| 4×4×64 (`small`) | 32 | 0.5 ms | 0.9 ms | 2× |
| 256×256×4096 (`max`), first run | 8,388,608 | 604.7 ms | 9,813.2 ms (17 timeout extensions) | 16× |
| 256×256×4096 (`max`), after the 60 s stress | 8,388,608 | 989.6 ms | 9,160.2 ms (16 timeout extensions) | 9× |

The small case is dominated by the device's fixed virtual-time cost (1 µs + 2 ns per block) and the interrupt
path. For the max case the RTL backend costs about 1.1–1.2 µs per block. On the host, in the same run,
`mxdot_tool --rtl` (`make rtl-test`, copied to `out/rtl-test-fix-wt.log`) measured 1,181 ns per block when streamed
(one block per Verilated cycle) and 2,355 ns per isolated call (latency 2 plus handshake). Earlier the same day, on a
less loaded host, it measured 920 and 1,706 ns (`out/rtl-test-3e73790.log`).

Stress throughput (60 s of mixed jobs with fault injection, same fault schedule for both) was 5,897 jobs completed
with C and 2,545 with RTL; both runs had 13 resets.

## What the RTL speed forced

At 9–10 s (in the run above) the max GEMM is far past the driver's 500 ms job timeout. Two changes make that work without
weakening hang detection:

1. **Device.** RTL computation runs on the `mxcore-rtl` worker thread, so guest MMIO and the vCPUs keep running.
   A new `PROGRESS` register (0x03C) counts blocks computed, and error code 5 reports a model that stops moving.
2. **Driver.** When a timeout fires, `timedout_job` samples `PROGRESS` over a 50 ms probe. If it moved, the
   handler returns `NO_HANG` and the job gets another period, up to 120 periods (about 60 s); debugfs counts these as
   `extensions`. A job on a device that has stopped making progress is reset at the first timeout after it stopped
   (`test_stall_inflight`). In both suites `reset_waiting`,
   `lost_irq` and `stress` behave the same as with C. With RTL the max GEMMs finished without a reset, so the
   extensions did their job.
