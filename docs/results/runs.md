# Regression runs: the result lines

`out/` is git-ignored, so the logs that README and `docs/results/` cite (`out/...`) exist only on the machine that
ran them. This file keeps their result lines in the repository. Each run section below is the output of
`scripts/summarize-run.sh <out/check> <out> <check-all summary> <title>` on that run's logs; every number in it can
be regenerated with `scripts/check-all.sh --clean` (host-dependent wall times vary, see the ranges in README).

R0-R5 all ran on 2026-11-26 UTC (R0-R4 still on 2026-11-25 in the host's UTC-8 local time). All are
`scripts/check-all.sh --clean` from a clean detached
worktree on a shared host: R0, R2, R3, R4 and R5 with `env MXCORE_SOURCES=<main checkout>/third_party`, R1 with sources
fetched from the network:

| Run | Commit | Load average | Where the lines are |
|---|---|---|---|
| R0, round-1 recheck fixes | `c43373e` | 14-25 | below |
| R1, round-2 recheck | `ebfb339` | 27-32 | `docs/review/recheck-round2.md`, "Reproduction table" (that run used network sources; its C/KCSAN run 1 failed on the KCSAN filter, round-2 recheck I-1) |
| R2, round-2 fixes, data run | `4533804` | ~35 | below |
| R3, round-2 fixes, final | `bf715ae` | 29-39 | below (its C/KCSAN run had the core-IRQ KCSAN report of round-2 recheck I-1 again, with the idle task interrupted; classified `other`) |
| R4, refactor | `1ce66f9` | 2.32-39.40 | below, and the build host's R4 evidence archive (no KCSAN report in its C/KCSAN log; out/check step logs are gone) |
| R5, fix run | `03bf083` | 2.84-37.78 | below, and the build host's R5 evidence archive |

`<portfolio>` is the directory that holds this repository on the build host (as in `docs/plan.md`); the run archives
there are outside the repository and are not published, which is why the result lines are kept here.
Ranges quoted in README and `docs/results/` are min-max over R0-R5 (R1's values as the round-2 recheck reported them).
R4's load average is the min-max of `/proc/loadavg`'s 1-minute field, 23 samples taken every 30 s during the run
(2.32 to 39.40). The run started at 2026-11-26T07:31:24Z, which is 2026-11-25 on this machine's local clock.
R5's 1-minute load average, sampled the same way, was 2.84-37.78 over 23 samples. It started at 2026-11-26T16:10:08Z
and finished at 2026-11-26T16:21:21Z.

## Values outside the R0–R5 ranges

Other full `scripts/check-all.sh --clean` runs passed too. Their pass/fail and bit-exact results agree with R0-R5, but
some host-dependent timing and throughput values fall outside the R0-R5 ranges that README and `docs/results/`
quote. The table lists those of the runs this repository documents. The per-change verification runs of the fix
run, whose `check-all` output stays on the build host, show the same kind of spread (their lowest first RTL `max` is
8,213.8 ms). `error_under_load` and `hang_after_nohang` exist only since the fix run, so their published values are
R5's alone:

| Run | Value | R0-R5 range |
|---|---|---|
| Round-3 recheck's scratch run at `d9dd2a0` ("Reproduction table" of the round-3 recheck report, `docs/review/recheck.md` as committed in `ff8c7e6`) | RTL replayed job 3 ms after the guilty one (731 → 734 ms) | 4-26 ms |
| The refactor's first run at `1ce66f9` (`docs/review/refactor.md`, "Regressions") | C/KASAN first `max` 862.8 ms | 345-757 ms on KASAN (`docs/results/backends.md`); README's 337-870 ms spans both kernels |
| same | RTL/C first `max` on KASAN, 8,544.1 / 862.8 ms = 9.9× | 13-24× |
| same | RTL stress 2,870 jobs ok | 2,434-2,858 |
| A4, the round-4 acceptance run at `c3ccf15` (section A4 below) | RTL first `max` 8,240.3 ms | 8,244-10,451 ms |
| same | RTL stress 2,990 jobs ok | 2,434-2,858 |
| same | `error_under_load` on RTL, 3 ms | 4-12 ms (R5) |
| same | `hang_after_nohang` 527 / 528 ms (C/KASAN, C/KCSAN) and 667 ms (RTL) | 534-660 ms (R5) |
| same | host RTL 893 ns streamed, 1,636 ns isolated | 907-1,180 ns, 1,674-2,591 ns |

The round-3 scratch run's RTL stress count of 2,842, which earlier versions of README listed here, is inside the range
since R5.

## Single-test evidence logs

Key lines of the before/after logs cited in `docs/results/faults.md` and `docs/review/fix-notes.md`:

```
out/serial-stall-inflight-prefix.log (before the round-1 I1 fix):
stall_inflight: stall set 320 ms after submit, PROGRESS last moved at 302 ms, reset at 1312 ms: 992 ms after the device stopped (job_timeout_ms 500), extensions +1, backend c
stall_inflight: FAIL: timeout extension granted 488 ms after the device stopped making progress
out/serial-pause-at-timeout-prefix.log (before the round-1 recheck m2 fix):
pause_at_timeout: job paused 600 ms (job_timeout_ms 500) finished after 557 ms, status -110, timeouts +1, resets +1
pause_at_timeout: FAIL: pause_at_timeout: a job that finished ~100 ms after its timeout was reset (status -110, resets +1)
out/serial-m3-prefix.log (round-2 m-3: new assert, driver without the counters):
pause_at_timeout: FAIL: register timeout_calls not in /sys/kernel/debug/mxcore/regs
out/serial-m3-mutant-timeout1000.log (round-2 m-3: counters added, job_timeout_ms temporarily 1000):
pause_at_timeout: job paused 600 ms (job_timeout_ms 500) finished after 603 ms, status 0, timeout handler +0, finished during probe +0, timeouts +0, resets +0
pause_at_timeout: FAIL: pause_at_timeout: timeout handler ran 0 times, took the finished-during-probe path 0 times; want 1 and 1: nothing tested
```

(The mutant still prints "job_timeout_ms 500": that text is a constant in the test.)

## R0: c43373e

```
fetch-sources          ok   (4s)
devbox                 ok   (0s)
host-test              ok   (2s)
ref-vs-h1              ok   (0s)
rtl-backend            ok   (4s)
rtl-test               ok   (1s)
qemu                   ok   (45s)
qtest-c                ok   (1s)
qtest-rtl              ok   (2s)
kernel-kasan           ok   (208s)
kernel-kcsan           ok   (144s)
driver-kasan           ok   (2s)
driver-kcsan           ok   (2s)
guest-tests            ok   (8s)
initramfs-c-kasan      ok   (1s)
vm-c-kasan             ok   (94s)
initramfs-c-kcsan      ok   (0s)
vm-c-kcsan             ok   (96s)
initramfs-rtl-kasan    ok   (1s)
vm-rtl-kasan           ok   (112s)
check-all: PASS
```

```
PASS: 6000036 checks, 0 failures
checked 7 mismatches 0 parse-errors 0
test-check-serial: PASS
test-guest-kmemleak: PASS
test-doc-links: PASS
test-fetch-sources: PASS
ok 1 /x86_64/mxcore-accel/ids_and_defaults
ok 2 /x86_64/mxcore-accel/single_gemm
ok 3 /x86_64/mxcore-accel/ring_wraparound
ok 4 /x86_64/mxcore-accel/bad_descriptor
ok 5 /x86_64/mxcore-accel/reset_clears
ok 6 /x86_64/mxcore-accel/fault_hooks
ok 1 /x86_64/mxcore-accel/ids_and_defaults
ok 2 /x86_64/mxcore-accel/single_gemm
ok 3 /x86_64/mxcore-accel/ring_wraparound
ok 4 /x86_64/mxcore-accel/bad_descriptor
ok 5 /x86_64/mxcore-accel/reset_clears
checked 101276 mismatches 0 parse-errors 0
```

Serial `serial-c-kasan.log`:

```
probe: kmemleak clean
small: 4x4x64 seq 1 bit-exact, 0.5 ms submit to done, backend c, timeout extensions +0, resets +0
max: 256x256x4096 seq 2 bit-exact, 372.2 ms submit to done, backend c, timeout extensions +0, resets +0
multi: 4 processes x 16 jobs ok, completed seq 2 -> 66
bad: 19 invalid submits rejected, device untouched
close_queued: job completed after handles closed, BOs freed
close_queued: kmemleak clean
wait_timeout: -ETIMEDOUT while stalled, completed after
lost_irq: recovered after 503 ms without a reset, next 4 jobs in 0 ms
reset_waiting: pid 177 status -110 after 723 ms
reset_waiting: pid 178 status 0 after 727 ms
reset_waiting: 1 ok, 1 -ETIMEDOUT, 0 -EIO, resets 0 -> 1
stall_inflight: stall set 315 ms after submit, PROGRESS last moved at 301 ms, reset at 1028 ms: 713 ms after the device stopped (job_timeout_ms 500), extensions +0, backend c
pause_at_timeout: job paused 600 ms (job_timeout_ms 500) finished after 600 ms, status 0, timeouts +0, resets +0
kill_inflight: killed with 8 jobs on the ring, bystander ok, device completed 12 descriptors, everything freed
kill_inflight: kmemleak clean
stress: 60s, 7938 ok, 7 -ETIMEDOUT, 0 -EIO, 1209 abandoned; 45 kills, 21 stalls (7 >= 800 ms), 36 irq drops, 33 delay changes; resets +8, lost irqs +38
max: 256x256x4096 seq 9437 bit-exact, 338.2 ms submit to done, backend c, timeout extensions +0, resets +0
stress: kmemleak clean
MXCORE-TEST: PASS
```

Serial `serial-c-kcsan.log`:

```
probe: kmemleak clean
small: 4x4x64 seq 1 bit-exact, 0.9 ms submit to done, backend c, timeout extensions +0, resets +0
max: 256x256x4096 seq 2 bit-exact, 337.4 ms submit to done, backend c, timeout extensions +0, resets +0
multi: 4 processes x 16 jobs ok, completed seq 2 -> 66
bad: 19 invalid submits rejected, device untouched
close_queued: job completed after handles closed, BOs freed
close_queued: kmemleak clean
wait_timeout: -ETIMEDOUT while stalled, completed after
lost_irq: recovered after 501 ms without a reset, next 4 jobs in 0 ms
reset_waiting: pid 178 status -1[   18.893590] mxcore_accel 0000:00:03.0: [drm] *ERROR* seq 75 timed out: reset, 1 jobs replayed
reset_waiting: pid 179 status 0 after 741 ms
reset_waiting: 1 ok, 1 -ETIMEDOUT, 0 -EIO, resets 0 -> 1
stall_inflight: stall set 343 ms after submit, PROGRESS last moved at 304 ms, reset at 1033 ms: 690 ms after the device stopped (job_timeout_ms 500), extensions +0, backend c
pause_at_timeout: job paused 600 ms (job_timeout_ms 500) finished after 600 ms, status 0, timeouts +0, resets +0
kill_inflight: killed with 8 jobs on the ring, bystander ok, device completed 12 descriptors, everything freed
kill_inflight: kmemleak clean
stress: 60s, 7116 ok, 9 -ETIMEDOUT, 0 -EIO, 1144 abandoned; 45 kills, 22 stalls (8 >= 800 ms), 36 irq drops, 33 delay changes; resets +9, lost irqs +39
max: 256x256x4096 seq 8560 bit-exact, 378.9 ms submit to done, backend c, timeout extensions +0, resets +0
stress: kmemleak clean
MXCORE-TEST: PASS
```

Serial `serial-rtl-kasan.log`:

```
probe: kmemleak clean
small: 4x4x64 seq 1 bit-exact, 1.3 ms submit to done, backend rtl, timeout extensions +0, resets +0
max: 256x256x4096 seq 2 bit-exact, 9037.7 ms submit to done, backend rtl, timeout extensions +17, resets +0
multi: 4 processes x 16 jobs ok, completed seq 2 -> 66
bad: 19 invalid submits rejected, device untouched
close_queued: job completed after handles closed, BOs freed
close_queued: kmemleak clean
wait_timeout: -ETIMEDOUT while stalled, completed after
lost_irq: recovered after 504 ms without a reset, next 4 jobs in 0 ms
reset_waiting: pid 176 status -110 after 724 ms
reset_waiting: pid 177 status 0 after 734 ms
reset_waiting: 1 ok, 1 -ETIMEDOUT, 0 -EIO, resets 0 -> 1
stall_inflight: stall set 313 ms after submit, PROGRESS last moved at 300 ms, reset at 1030 ms: 717 ms after the device stopped (job_timeout_ms 500), extensions +0, backend rtl
pause_at_timeout: job paused 600 ms (job_timeout_ms 500) finished after 600 ms, status 0, timeouts +0, resets +0
kill_inflight: killed with 8 jobs on the ring, bystander ok, device completed 12 descriptors, everything freed
kill_inflight: kmemleak clean
stress: 60s, 2704 ok, 7 -ETIMEDOUT, 0 -EIO, 470 abandoned; 45 kills, 21 stalls (7 >= 800 ms), 36 irq drops, 33 delay changes; resets +9, lost irqs +36
max: 256x256x4096 seq 3503 bit-exact, 9100.0 ms submit to done, backend rtl, timeout extensions +17, resets +0
stress: kmemleak clean
MXCORE-TEST: PASS
```

R0 kept no step log for `rtl-test`; its output was saved as `out/rtl-test-fix-wt.log`:
`rtl: 101283 blocks one at a time (2183 ns each), streamed (1012 ns each), 405185 cycles`,
`checked 101283 mismatches 0 parse-errors 0`. In the C/KCSAN log a kernel message interleaved with the guilty job's
`reset_waiting` line (status -110); `docs/review/fix-notes.md` reported it as 727 ms.

## R2: 4533804 (data run)

```
fetch-sources          ok   (5s)
devbox                 ok   (0s)
host-test              ok   (1s)
ref-vs-h1              ok   (0s)
rtl-backend            ok   (4s)
rtl-test               ok   (1s)
qemu                   ok   (62s)
qtest-c                ok   (1s)
qtest-rtl              ok   (1s)
kernel-kasan           ok   (178s)
kernel-kcsan           ok   (130s)
driver-kasan           ok   (4s)
driver-kcsan           ok   (5s)
guest-tests            ok   (15s)
initramfs-c-kasan      ok   (0s)
vm-c-kasan             ok   (96s)
initramfs-c-kcsan      ok   (0s)
vm-c-kcsan             ok   (99s)
initramfs-rtl-kasan    ok   (0s)
vm-rtl-kasan           ok   (117s)
check-all: PASS
```

```
PASS: 6000036 checks, 0 failures
checked 7 mismatches 0 parse-errors 0
test-check-serial: PASS
test-guest-kmemleak: PASS
test-doc-links: PASS
test-fetch-sources: PASS
ok 1 /x86_64/mxcore-accel/ids_and_defaults
ok 2 /x86_64/mxcore-accel/single_gemm
ok 3 /x86_64/mxcore-accel/ring_wraparound
ok 4 /x86_64/mxcore-accel/bad_descriptor
ok 5 /x86_64/mxcore-accel/reset_clears
ok 6 /x86_64/mxcore-accel/fault_hooks
ok 1 /x86_64/mxcore-accel/ids_and_defaults
ok 2 /x86_64/mxcore-accel/single_gemm
ok 3 /x86_64/mxcore-accel/ring_wraparound
ok 4 /x86_64/mxcore-accel/bad_descriptor
ok 5 /x86_64/mxcore-accel/reset_clears
checked 101276 mismatches 0 parse-errors 0
rtl: 101283 blocks one at a time (1766 ns each), streamed (955 ns each), 405185 cycles
checked 101283 mismatches 0 parse-errors 0
```

Serial `serial-c-kasan.log`:

```
probe: kmemleak clean
small: 4x4x64 seq 1 bit-exact, 0.4 ms submit to done, backend c, timeout extensions +0, resets +0
max: 256x256x4096 seq 2 bit-exact, 722.4 ms submit to done, backend c, timeout extensions +0, resets +0
multi: 4 processes x 16 jobs ok, completed seq 2 -> 66
bad: 19 invalid submits rejected, device untouched
close_queued: job completed after handles closed, BOs freed
close_queued: kmemleak clean
wait_timeout: -ETIMEDOUT while stalled, completed after
lost_irq: recovered after 507 ms without a reset, next 4 jobs in 1 ms
reset_waiting: pid 174 status -110 after 725 ms
reset_waiting: pid 175 status 0 after 737 ms
reset_waiting: 1 ok, 1 -ETIMEDOUT, 0 -EIO, resets 0 -> 1
stall_inflight: stall set 321 ms after submit, PROGRESS last moved at 301 ms, reset at 1031 ms: 710 ms after the device stopped (job_timeout_ms 500), extensions +0, backend c
pause_at_timeout: job paused 600 ms (job_timeout_ms 500) finished after 600 ms, status 0, timeout handler +1, finished during probe +1, timeouts +0, resets +0
kill_inflight: killed with 8 jobs on the ring, bystander ok, device completed 12 descriptors, everything freed
kill_inflight: kmemleak clean
stress: 60s, 6951 ok, 8 -ETIMEDOUT, 0 -EIO, 1133 abandoned; 45 kills, 21 stalls (5 >= 1000 ms), 36 irq drops, 33 delay changes; resets +8, lost irqs +38
max: 256x256x4096 seq 8379 bit-exact, 356.1 ms submit to done, backend c, timeout extensions +0, resets +0
stress: kmemleak clean
MXCORE-TEST: PASS
```

Serial `serial-c-kcsan.log`:

```
probe: kmemleak clean
small: 4x4x64 seq 1 bit-exact, 4.5 ms submit to done, backend c, timeout extensions +0, resets +0
max: 256x256x4096 seq 2 bit-exact, 705.9 ms submit to done, backend c, timeout extensions +0, resets +0
multi: 4 processes x 16 jobs ok, completed seq 2 -> 66
bad: 19 invalid submits rejected, device untouched
close_queued: job completed after handles closed, BOs freed
close_queued: kmemleak clean
wait_timeout: -ETIMEDOUT while stalled, completed after
lost_irq: recovered after 503 ms without a reset, next 4 jobs in 2 ms
reset_waiting: pid 183 status -110 after 763 ms
reset_waiting: pid 182 status 0 after 781 ms
reset_waiting: 1 ok, 1 -ETIMEDOUT, 0 -EIO, resets 0 -> 1
stall_inflight: stall set 333 ms after submit, PROGRESS last moved at 302 ms, reset at 1064 ms: 731 ms after the device stopped (job_timeout_ms 500), extensions +0, backend c
pause_at_timeout: job paused 600 ms (job_timeout_ms 500) finished after 601 ms, status 0, timeout handler +1, finished during probe +1, timeouts +0, resets +0
kill_inflight: killed with 8 jobs on the ring, bystander ok, device completed 12 descriptors, everything freed
kill_inflight: kmemleak clean
stress: 60s, 6250 ok, 7 -ETIMEDOUT, 0 -EIO, 1032 abandoned; 45 kills, 21 stalls (5 >= 1000 ms), 36 irq drops, 33 delay changes; resets +8, lost irqs +38
max: 256x256x4096 seq 7595 bit-exact, 357.4 ms submit to done, backend c, timeout extensions +0, resets +0
stress: kmemleak clean
MXCORE-TEST: PASS
```

Serial `serial-rtl-kasan.log`:

```
probe: kmemleak clean
small: 4x4x64 seq 1 bit-exact, 2.8 ms submit to done, backend rtl, timeout extensions +0, resets +0
max: 256x256x4096 seq 2 bit-exact, 10451.2 ms submit to done, backend rtl, timeout extensions +20, resets +0
multi: 4 processes x 16 jobs ok, completed seq 2 -> 66
bad: 19 invalid submits rejected, device untouched
close_queued: job completed after handles closed, BOs freed
close_queued: kmemleak clean
wait_timeout: -ETIMEDOUT while stalled, completed after
lost_irq: recovered after 504 ms without a reset, next 4 jobs in 2 ms
reset_waiting: pid 176 status -110 after 725 ms
reset_waiting: pid 175 status 0 after 751 ms
reset_waiting: 1 ok, 1 -ETIMEDOUT, 0 -EIO, resets 0 -> 1
stall_inflight: stall set 339 ms after submit, PROGRESS last moved at 302 ms, reset at 1040 ms: 701 ms after the device stopped (job_timeout_ms 500), extensions +0, backend rtl
pause_at_timeout: job paused 600 ms (job_timeout_ms 500) finished after 601 ms, status 0, timeout handler +1, finished during probe +1, timeouts +0, resets +0
kill_inflight: killed with 0 jobs on the ring, bystander ok, device completed 12 descriptors, everything freed
kill_inflight: kmemleak clean
stress: 60s, 2434 ok, 8 -ETIMEDOUT, 0 -EIO, 448 abandoned; 44 kills, 21 stalls (5 >= 1000 ms), 33 irq drops, 33 delay changes; resets +9, lost irqs +32
max: 256x256x4096 seq 3190 bit-exact, 10344.8 ms submit to done, backend rtl, timeout extensions +20, resets +0
stress: kmemleak clean
MXCORE-TEST: PASS
```

## R3: bf715ae (final)

```
fetch-sources          ok   (3s)
devbox                 ok   (1s)
host-test              ok   (1s)
ref-vs-h1              ok   (0s)
rtl-backend            ok   (5s)
rtl-test               ok   (0s)
qemu                   ok   (40s)
qtest-c                ok   (1s)
qtest-rtl              ok   (1s)
kernel-kasan           ok   (196s)
kernel-kcsan           ok   (172s)
driver-kasan           ok   (4s)
driver-kcsan           ok   (4s)
guest-tests            ok   (17s)
initramfs-c-kasan      ok   (1s)
vm-c-kasan             ok   (100s)
initramfs-c-kcsan      ok   (1s)
vm-c-kcsan             ok   (100s)
initramfs-rtl-kasan    ok   (1s)
vm-rtl-kasan           ok   (116s)
check-all: PASS
```

```
PASS: 6000036 checks, 0 failures
checked 7 mismatches 0 parse-errors 0
test-check-serial: PASS
test-guest-kmemleak: PASS
test-doc-links: PASS
test-fetch-sources: PASS
ok 1 /x86_64/mxcore-accel/ids_and_defaults
ok 2 /x86_64/mxcore-accel/single_gemm
ok 3 /x86_64/mxcore-accel/ring_wraparound
ok 4 /x86_64/mxcore-accel/bad_descriptor
ok 5 /x86_64/mxcore-accel/reset_clears
ok 6 /x86_64/mxcore-accel/fault_hooks
ok 1 /x86_64/mxcore-accel/ids_and_defaults
ok 2 /x86_64/mxcore-accel/single_gemm
ok 3 /x86_64/mxcore-accel/ring_wraparound
ok 4 /x86_64/mxcore-accel/bad_descriptor
ok 5 /x86_64/mxcore-accel/reset_clears
checked 101276 mismatches 0 parse-errors 0
rtl: 101283 blocks one at a time (1730 ns each), streamed (936 ns each), 405185 cycles
checked 101283 mismatches 0 parse-errors 0
```

Serial `serial-c-kasan.log`:

```
probe: kmemleak clean
small: 4x4x64 seq 1 bit-exact, 1.8 ms submit to done, backend c, timeout extensions +0, resets +0
max: 256x256x4096 seq 2 bit-exact, 757.2 ms submit to done, backend c, timeout extensions +0, resets +0
multi: 4 processes x 16 jobs ok, completed seq 2 -> 66
bad: 19 invalid submits rejected, device untouched
close_queued: job completed after handles closed, BOs freed
close_queued: kmemleak clean
wait_timeout: -ETIMEDOUT while stalled, completed after
lost_irq: recovered after 509 ms without a reset, next 4 jobs in 3 ms
reset_waiting: pid 177 status -110 after 744 ms
reset_waiting: pid 178 status 0 after 769 ms
reset_waiting: 1 ok, 1 -ETIMEDOUT, 0 -EIO, resets 0 -> 1
stall_inflight: stall set 335 ms after submit, PROGRESS last moved at 304 ms, reset at 1026 ms: 692 ms after the device stopped (job_timeout_ms 500), extensions +0, backend c
pause_at_timeout: job paused 600 ms (job_timeout_ms 500) finished after 602 ms, status 0, timeout handler +1, finished during probe +1, timeouts +0, resets +0
kill_inflight: killed with 0 jobs on the ring, bystander ok, device completed 12 descriptors, everything freed
kill_inflight: kmemleak clean
stress: 60s, 5741 ok, 8 -ETIMEDOUT, 0 -EIO, 978 abandoned; 44 kills, 21 stalls (5 >= 1000 ms), 34 irq drops, 33 delay changes; resets +8, lost irqs +34
max: 256x256x4096 seq 7031 bit-exact, 479.7 ms submit to done, backend c, timeout extensions +0, resets +0
stress: kmemleak clean
MXCORE-TEST: PASS
```

Serial `serial-c-kcsan.log`:

```
probe: kmemleak clean
small: 4x4x64 seq 1 bit-exact, 2.4 ms submit to done, backend c, timeout extensions +0, resets +0
max: 256x256x4096 seq 2 bit-exact, 682.1 ms submit to done, backend c, timeout extensions +0, resets +0
multi: 4 processes x 16 jobs ok, completed seq 2 -> 66
bad: 19 invalid submits rejected, device untouched
close_queued: job completed after handles closed, BOs freed
close_queued: kmemleak clean
wait_timeout: -ETIMEDOUT while stalled, completed after
lost_irq: recovered after 503 ms without a reset, next 4 jobs in 1 ms
reset_waiting: pid 179 status -110 after 757 ms
reset_waiting: pid 180 status 0 after 763 ms
reset_waiting: 1 ok, 1 -ETIMEDOUT, 0 -EIO, resets 0 -> 1
stall_inflight: stall set 329 ms after submit, PROGRESS last moved at 304 ms, reset at 1038 ms: 709 ms after the device stopped (job_timeout_ms 500), extensions +0, backend c
pause_at_timeout: job paused 600 ms (job_timeout_ms 500) finished after 601 ms, status 0, timeout handler +1, finished during probe +1, timeouts +0, resets +0
kill_inflight: killed with 0 jobs on the ring, bystander ok, device completed 12 descriptors, everything freed
kill_inflight: kmemleak clean
BUG: KCSAN: data-race in __synchronize_hardirq / handle_irq_event
stress: 60s, 5403 ok, 7 -ETIMEDOUT, 0 -EIO, 871 abandoned; 44 kills, 21 stalls (5 >= 1000 ms), 34 irq drops, 33 delay changes; resets +8, lost irqs +36
max: 256x256x4096 seq 6568 bit-exact, 883.5 ms submit to done, backend c, timeout extensions +0, resets +0
stress: kmemleak clean
MXCORE-TEST: PASS
```

Serial `serial-rtl-kasan.log`:

```
probe: kmemleak clean
small: 4x4x64 seq 1 bit-exact, 0.4 ms submit to done, backend rtl, timeout extensions +0, resets +0
max: 256x256x4096 seq 2 bit-exact, 10069.9 ms submit to done, backend rtl, timeout extensions +19, resets +0
multi: 4 processes x 16 jobs ok, completed seq 2 -> 66
bad: 19 invalid submits rejected, device untouched
close_queued: job completed after handles closed, BOs freed
close_queued: kmemleak clean
wait_timeout: -ETIMEDOUT while stalled, completed after
lost_irq: recovered after 502 ms without a reset, next 4 jobs in 5 ms
reset_waiting: pid 176 status -110 after 726 ms
reset_waiting: pid 177 status 0 after 746 ms
reset_waiting: 1 ok, 1 -ETIMEDOUT, 0 -EIO, resets 0 -> 1
stall_inflight: stall set 329 ms after submit, PROGRESS last moved at 301 ms, reset at 1042 ms: 713 ms after the device stopped (job_timeout_ms 500), extensions +0, backend rtl
pause_at_timeout: job paused 600 ms (job_timeout_ms 500) finished after 601 ms, status 0, timeout handler +1, finished during probe +1, timeouts +0, resets +0
kill_inflight: killed with 8 jobs on the ring, bystander ok, device completed 12 descriptors, everything freed
kill_inflight: kmemleak clean
stress: 60s, 2664 ok, 8 -ETIMEDOUT, 0 -EIO, 435 abandoned; 44 kills, 21 stalls (5 >= 1000 ms), 35 irq drops, 33 delay changes; resets +9, lost irqs +37
max: 256x256x4096 seq 3416 bit-exact, 9778.8 ms submit to done, backend rtl, timeout extensions +19, resets +0
stress: kmemleak clean
MXCORE-TEST: PASS
```


## R4: 1ce66f9 (refactor)

```
fetch-sources          ok   (3s)
devbox                 ok   (0s)
host-test              ok   (3s)
ref-vs-h1              ok   (0s)
rtl-backend            ok   (3s)
rtl-test               ok   (1s)
qemu                   ok   (34s)
qtest-c                ok   (1s)
qtest-rtl              ok   (2s)
kernel-kasan           ok   (132s)
kernel-kcsan           ok   (110s)
driver-kasan           ok   (3s)
driver-kcsan           ok   (2s)
guest-tests            ok   (7s)
initramfs-c-kasan      ok   (1s)
vm-c-kasan             ok   (118s)
initramfs-c-kcsan      ok   (0s)
vm-c-kcsan             ok   (119s)
initramfs-rtl-kasan    ok   (1s)
vm-rtl-kasan           ok   (134s)
check-all: PASS
```

```
PASS: 6000036 checks, 0 failures
checked 7 mismatches 0 parse-errors 0
test-check-serial: PASS
test-guest-kmemleak: PASS
test-doc-links: PASS
test-fetch-sources: PASS
test-judge-run: PASS
test-check-all: PASS
test-pins: PASS
test-build-qemu: PASS
test-guest-list: PASS
ok 1 /x86_64/mxcore-accel/ids_and_defaults
ok 2 /x86_64/mxcore-accel/single_gemm
ok 3 /x86_64/mxcore-accel/ring_wraparound
ok 4 /x86_64/mxcore-accel/bad_descriptor
ok 5 /x86_64/mxcore-accel/reset_clears
ok 6 /x86_64/mxcore-accel/self_dma
ok 7 /x86_64/mxcore-accel/ring_shrunk
ok 8 /x86_64/mxcore-accel/ring_checks
ok 9 /x86_64/mxcore-accel/reset_inflight
ok 10 /x86_64/mxcore-accel/stall_release
ok 11 /x86_64/mxcore-accel/irq_unmask_pending
ok 12 /x86_64/mxcore-accel/fault_hooks
ok 1 /x86_64/mxcore-accel/ids_and_defaults
ok 2 /x86_64/mxcore-accel/single_gemm
ok 3 /x86_64/mxcore-accel/ring_wraparound
ok 4 /x86_64/mxcore-accel/bad_descriptor
ok 5 /x86_64/mxcore-accel/reset_clears
ok 6 /x86_64/mxcore-accel/self_dma
ok 7 /x86_64/mxcore-accel/ring_shrunk
ok 8 /x86_64/mxcore-accel/ring_checks
ok 9 /x86_64/mxcore-accel/reset_inflight
ok 10 /x86_64/mxcore-accel/stall_release
ok 11 /x86_64/mxcore-accel/irq_unmask_pending
checked 101276 mismatches 0 parse-errors 0
rtl: 101283 blocks one at a time (1687 ns each), streamed (923 ns each), 405185 cycles
checked 101283 mismatches 0 parse-errors 0
```

Serial `serial-c-kasan.log`:

```
probe: kmemleak clean
small: 4x4x64 seq 1 bit-exact, 0.3 ms submit to done, backend c, timeout extensions +0, resets +0
max: 256x256x4096 seq 2 bit-exact, 345.0 ms submit to done, backend c, timeout extensions +0, resets +0
multi: 4 processes x 16 jobs ok, completed seq 2 -> 66
threads: 4 threads on one fd for 10 s, 4992 jobs ok and bit-exact, completed seq 66 -> 5058
threads: kmemleak clean
bad: 19 invalid submits rejected, device untouched
close_queued: job completed after handles closed, BOs freed
close_queued: kmemleak clean
wait_timeout: -ETIMEDOUT while stalled, completed after
lost_irq: recovered after 506 ms without a reset, next 4 jobs in 0 ms
reset_waiting: pid 194 status -5 after 729 ms
reset_waiting: pid 195 status 0 after 752 ms
reset_waiting: 1 ok, 0 -ETIMEDOUT, 1 -EIO, resets 0 -> 1
stall_inflight: stall set 314 ms after submit, PROGRESS last moved at 301 ms, reset at 1029 ms: 715 ms after the device stopped (job_timeout_ms 500), extensions +0, backend c
pause_at_timeout: job paused 600 ms (job_timeout_ms 500) finished after 600 ms, status 0, timeout handler +1, finished during probe +1, timeouts +0, resets +0
small: 4x4x64 seq 5072 bit-exact, 0.1 ms submit to done, backend c, timeout extensions +0, resets +0
reload_after_jobs: driver reloaded, device DONE_SEQ_LO 0x000013d0
pause_at_timeout: job paused 600 ms (job_timeout_ms 500) finished after 600 ms, status 0, timeout handler +1, finished during probe +1, timeouts +0, resets +0
reload_after_jobs: kmemleak clean
kill_inflight: killed with 8 jobs on the ring, bystander ok, device completed 12 descriptors, everything freed
kill_inflight: kmemleak clean
stress: 60s, 8110 ok, 0 -ETIMEDOUT, 9 -EIO, 1217 abandoned; 45 kills, 21 stalls (5 >= 1000 ms), 36 irq drops, 33 delay changes; resets +9, lost irqs +38
max: 256x256x4096 seq 9542 bit-exact, 339.2 ms submit to done, backend c, timeout extensions +0, resets +0
stress: kmemleak clean
MXCORE-TEST: PASS
```

Serial `serial-c-kcsan.log`:

```
probe: kmemleak clean
small: 4x4x64 seq 1 bit-exact, 1.1 ms submit to done, backend c, timeout extensions +0, resets +0
max: 256x256x4096 seq 2 bit-exact, 343.8 ms submit to done, backend c, timeout extensions +0, resets +0
multi: 4 processes x 16 jobs ok, completed seq 2 -> 66
threads: 4 threads on one fd for 10 s, 4960 jobs ok and bit-exact, completed seq 66 -> 5026
threads: kmemleak clean
bad: 19 invalid submits rejected, device untouched
close_queued: job completed after handles closed, BOs freed
close_queued: kmemleak clean
wait_timeout: -ETIMEDOUT while stalled, completed after
lost_irq: recovered after 504 ms without a reset, next 4 jobs in 1 ms
reset_waiting: pid 198 status -5 after 726 ms
reset_waiting: pid 199 status 0 after 738 ms
reset_waiting: 1 ok, 0 -ETIMEDOUT, 1 -EIO, resets 0 -> 1
stall_inflight: stall set 321 ms after submit, PROGRESS last moved at 301 ms, reset at 1031 ms: 710 ms after the device stopped (job_timeout_ms 500), extensions +0, backend c
pause_at_timeout: job paused 600 ms (job_timeout_ms 500) finished after 600 ms, status 0, timeout handler +1, finished during probe +1, timeouts +0, resets +0
small: 4x4x64 seq 5040 bit-exact, 0.3 ms submit to done, backend c, timeout extensions +0, resets +0
reload_after_jobs: driver reloaded, device DONE_SEQ_LO 0x000013b0
pause_at_timeout: job paused 600 ms (job_timeout_ms 500) finished after 602 ms, status 0, timeout handler +1, finished during probe +1, timeouts +0, resets +0
reload_after_jobs: kmemleak clean
kill_inflight: killed with 8 jobs on the ring, bystander ok, device completed 12 descriptors, everything freed
kill_inflight: kmemleak clean
stress: 60s, 7806 ok, 0 -ETIMEDOUT, 7 -EIO, 1173 abandoned; 44 kills, 21 stalls (5 >= 1000 ms), 35 irq drops, 33 delay changes; resets +8, lost irqs +39
max: 256x256x4096 seq 9193 bit-exact, 341.3 ms submit to done, backend c, timeout extensions +0, resets +0
stress: kmemleak clean
MXCORE-TEST: PASS
```

Serial `serial-rtl-kasan.log`:

```
probe: kmemleak clean
small: 4x4x64 seq 1 bit-exact, 0.5 ms submit to done, backend rtl, timeout extensions +0, resets +0
max: 256x256x4096 seq 2 bit-exact, 8244.3 ms submit to done, backend rtl, timeout extensions +16, resets +0
multi: 4 processes x 16 jobs ok, completed seq 2 -> 66
threads: 4 threads on one fd for 10 s, 4992 jobs ok and bit-exact, completed seq 66 -> 5058
threads: kmemleak clean
bad: 19 invalid submits rejected, device untouched
close_queued: job completed after handles closed, BOs freed
close_queued: kmemleak clean
wait_timeout: -ETIMEDOUT while stalled, completed after
lost_irq: recovered after 507 ms without a reset, next 4 jobs in 0 ms
reset_waiting: pid 194 status -5 after 723 ms
reset_waiting: pid 195 status 0 after 748 ms
reset_waiting: 1 ok, 0 -ETIMEDOUT, 1 -EIO, resets 0 -> 1
stall_inflight: stall set 318 ms after submit, PROGRESS last moved at 300 ms, reset at 1027 ms: 709 ms after the device stopped (job_timeout_ms 500), extensions +0, backend rtl
pause_at_timeout: job paused 600 ms (job_timeout_ms 500) finished after 601 ms, status 0, timeout handler +1, finished during probe +1, timeouts +0, resets +0
small: 4x4x64 seq 5072 bit-exact, 0.2 ms submit to done, backend rtl, timeout extensions +0, resets +0
reload_after_jobs: driver reloaded, device DONE_SEQ_LO 0x000013d0
pause_at_timeout: job paused 600 ms (job_timeout_ms 500) finished after 601 ms, status 0, timeout handler +1, finished during probe +1, timeouts +0, resets +0
reload_after_jobs: kmemleak clean
kill_inflight: killed with 8 jobs on the ring, bystander ok, device completed 12 descriptors, everything freed
kill_inflight: kmemleak clean
stress: 60s, 2814 ok, 0 -ETIMEDOUT, 8 -EIO, 491 abandoned; 45 kills, 22 stalls (5 >= 1000 ms), 36 irq drops, 33 delay changes; resets +10, lost irqs +39
max: 256x256x4096 seq 3540 bit-exact, 8361.5 ms submit to done, backend rtl, timeout extensions +16, resets +0
stress: kmemleak clean
MXCORE-TEST: PASS
```


R4's C/KCSAN serial log has no `BUG: KCSAN` line. The 1-minute load samples and the start time are in the table above.
R4's surviving logs are in the build host's R4 evidence archive:
check-all.log, serial-c-kasan.log, serial-c-kcsan.log, serial-rtl-kasan.log, loadavg.log, r4-summary.md,
started.txt, finished.txt and head.txt. Its out/check step logs are gone, because build/r4-wt was deleted by a
later `check-all --clean`.

## R5: 03bf083 (fix run)

```
fetch-sources          ok   (3s)
devbox                 ok   (1s)
host-test              ok   (3s)
ref-vs-h1              ok   (0s)
rtl-backend            ok   (3s)
rtl-test               ok   (1s)
qemu                   ok   (33s)
qtest-c                ok   (2s)
qtest-rtl              ok   (2s)
kernel-kasan           ok   (124s)
kernel-kcsan           ok   (107s)
driver-kasan           ok   (2s)
driver-kcsan           ok   (2s)
guest-tests            ok   (10s)
initramfs-c-kasan      ok   (0s)
vm-c-kasan             ok   (121s)
initramfs-c-kcsan      ok   (1s)
vm-c-kcsan             ok   (121s)
initramfs-rtl-kasan    ok   (1s)
vm-rtl-kasan           ok   (136s)
check-all: PASS
```

```
host-test.log:
PASS: 6000036 checks, 0 failures
checked 7 mismatches 0 parse-errors 0
test-check-serial: PASS
test-guest-kmemleak: PASS
test-doc-links: PASS
test-fetch-sources: PASS
skip rtl-test-no-h1: no build/rtl-backend/libmxdot_rtl.so (built by rtl-backend/build.sh)
test-h1-checks: PASS
test-judge-run: PASS
test-check-all: PASS
test-pins: PASS
test-build-qemu: PASS
test-guest-list: PASS
check-kernel-style: PASS (7 files, checkpatch --strict clean)

qtest-c.log:
ok 1 /x86_64/mxcore-accel/ids_and_defaults
ok 2 /x86_64/mxcore-accel/single_gemm
ok 3 /x86_64/mxcore-accel/ring_wraparound
ok 4 /x86_64/mxcore-accel/bad_descriptor
ok 5 /x86_64/mxcore-accel/reset_clears
ok 6 /x86_64/mxcore-accel/self_dma
ok 7 /x86_64/mxcore-accel/ring_shrunk
ok 8 /x86_64/mxcore-accel/ring_checks
ok 9 /x86_64/mxcore-accel/reset_inflight
ok 10 /x86_64/mxcore-accel/stall_release
ok 11 /x86_64/mxcore-accel/irq_unmask_pending
ok 12 /x86_64/mxcore-accel/fault_error
ok 13 /x86_64/mxcore-accel/fault_hooks

qtest-rtl.log:
ok 1 /x86_64/mxcore-accel/ids_and_defaults
ok 2 /x86_64/mxcore-accel/single_gemm
ok 3 /x86_64/mxcore-accel/ring_wraparound
ok 4 /x86_64/mxcore-accel/bad_descriptor
ok 5 /x86_64/mxcore-accel/reset_clears
ok 6 /x86_64/mxcore-accel/self_dma
ok 7 /x86_64/mxcore-accel/ring_shrunk
ok 8 /x86_64/mxcore-accel/ring_checks
ok 9 /x86_64/mxcore-accel/reset_inflight
ok 10 /x86_64/mxcore-accel/stall_release
ok 11 /x86_64/mxcore-accel/irq_unmask_pending
ok 12 /x86_64/mxcore-accel/fault_error

ref-vs-h1.log:
check-ref-vs-h1: 2 file(s), H1 commit 3e73790
checked 101276 mismatches 0 parse-errors 0

rtl-test.log:
rtl: 101283 blocks one at a time (1674 ns each), streamed (907 ns each), 405185 cycles
checked 101283 mismatches 0 parse-errors 0
```

Serial `serial-c-kasan.log`:

```
probe: kmemleak clean
small: 4x4x64 seq 1 bit-exact, 0.3 ms submit to done, backend c, timeout extensions +0, resets +0
max: 256x256x4096 seq 2 bit-exact, 574.9 ms submit to done, backend c, timeout extensions +0, resets +0
multi: 4 processes x 16 jobs ok, completed seq 2 -> 66
threads: 4 threads on one fd for 10 s, 4992 jobs ok and bit-exact, completed seq 66 -> 5058
threads: kmemleak clean
bad: 19 invalid submits rejected, device untouched
uapi_negatives: 11 negative cases ok, minimum shape ok
shared_bo_offsets: bit-exact, 2 submits with non-zero offsets
gemm_extremes: bit-exact, 24 elements, nan 10 inf 2 subnormal 3 negzero 0 zero_from_negzero 1
close_queued: job completed after handles closed, BOs freed
close_queued: kmemleak clean
wait_timeout: -ETIMEDOUT while stalled, completed after
lost_irq: recovered after 500 ms without a reset, next 4 jobs in 0 ms
reset_waiting: pid 210 status -5 after 720 ms
reset_waiting: pid 211 status 0 after 733 ms
reset_waiting: 1 ok, 0 -ETIMEDOUT, 1 -EIO, resets 0 -> 1
stall_inflight: stall set 315 ms after submit, PROGRESS last moved at 301 ms, reset at 1025 ms: 710 ms after the device stopped (job_timeout_ms 500), extensions +0, backend c
pause_at_timeout: job paused 600 ms (job_timeout_ms 500) finished after 601 ms, status 0, timeout handler +1, finished during probe +1, timeouts +0, resets +0
hang_under_load: guilty -EIO after 722 ms, 15 jobs pushed meanwhile
error_under_load: guilty -EIO after 9 ms, 2 jobs pushed meanwhile, error resets +1
hang_after_nohang: guilty -EIO after 534 ms, 5 jobs pushed meanwhile
small: 4x4x64 seq 5103 bit-exact, 0.1 ms submit to done, backend c, timeout extensions +0, resets +0
reload_after_jobs: driver reloaded, device DONE_SEQ_LO 0x000013ef
pause_at_timeout: job paused 600 ms (job_timeout_ms 500) finished after 601 ms, status 0, timeout handler +1, finished during probe +1, timeouts +0, resets +0
reload_after_jobs: kmemleak clean
kill_inflight: killed with 8 jobs on the ring, bystander ok, device completed 12 descriptors, everything freed
kill_inflight: kmemleak clean
stress: 60s, 7873 ok, 0 -ETIMEDOUT, 8 -EIO, 1223 abandoned; 45 kills, 21 stalls (5 >= 1000 ms, 5 with a job and frozen seq/progress, 5 reset before release), 36 irq drops, 33 delay changes; resets +8, lost irqs +38
max: 256x256x4096 seq 9325 bit-exact, 343.2 ms submit to done, backend c, timeout extensions +0, resets +0
stress: kmemleak clean
MXCORE-TEST: PASS
```

Serial `serial-c-kcsan.log`:

```
probe: kmemleak clean
small: 4x4x64 seq 1 bit-exact, 1.0 ms submit to done, backend c, timeout extensions +0, resets +0
max: 256x256x4096 seq 2 bit-exact, 348.8 ms submit to done, backend c, timeout extensions +0, resets +0
multi: 4 processes x 16 jobs ok, completed seq 2 -> 66
threads: 4 threads on one fd for 10 s, 4992 jobs ok and bit-exact, completed seq 66 -> 5058
threads: kmemleak clean
bad: 19 invalid submits rejected, device untouched
uapi_negatives: 11 negative cases ok, minimum shape ok
shared_bo_offsets: bit-exact, 2 submits with non-zero offsets
gemm_extremes: bit-exact, 24 elements, nan 10 inf 2 subnormal 3 negzero 0 zero_from_negzero 1
close_queued: job completed after handles closed, BOs freed
close_queued: kmemleak clean
wait_timeout: -ETIMEDOUT while stalled, completed after
lost_irq: recovered after 506 ms without a reset, next 4 jobs in 1 ms
reset_waiting: pid 213 status -5 after 724 ms
reset_waiting: pid 214 status 0 after 736 ms
reset_waiting: 1 ok, 0 -ETIMEDOUT, 1 -EIO, resets 0 -> 1
stall_inflight: stall set 344 ms after submit, PROGRESS last moved at 306 ms, reset at 1040 ms: 696 ms after the device stopped (job_timeout_ms 500), extensions +0, backend c
pause_at_timeout: job paused 600 ms (job_timeout_ms 500) finished after 601 ms, status 0, timeout handler +1, finished during probe +1, timeouts +0, resets +0
hang_under_load: guilty -EIO after 728 ms, 15 jobs pushed meanwhile
error_under_load: guilty -EIO after 4 ms, 2 jobs pushed meanwhile, error resets +1
hang_after_nohang: guilty -EIO after 535 ms, 5 jobs pushed meanwhile
small: 4x4x64 seq 5103 bit-exact, 0.1 ms submit to done, backend c, timeout extensions +0, resets +0
reload_after_jobs: driver reloaded, device DONE_SEQ_LO 0x000013ef
pause_at_timeout: job paused 600 ms (job_timeout_ms 500) finished after 601 ms, status 0, timeout handler +1, finished during probe +1, timeouts +0, resets +0
reload_after_jobs: kmemleak clean
kill_inflight: killed with 8 jobs on the ring, bystander ok, device completed 12 descriptors, everything freed
kill_inflight: kmemleak clean
stress: 60s, 7611 ok, 0 -ETIMEDOUT, 7 -EIO, 1182 abandoned; 45 kills, 21 stalls (5 >= 1000 ms, 5 with a job and frozen seq/progress, 5 reset before release), 36 irq drops, 33 delay changes; resets +8, lost irqs +38
max: 256x256x4096 seq 8978 bit-exact, 343.0 ms submit to done, backend c, timeout extensions +0, resets +0
stress: kmemleak clean
MXCORE-TEST: PASS
```

Serial `serial-rtl-kasan.log`:

```
probe: kmemleak clean
small: 4x4x64 seq 1 bit-exact, 1.0 ms submit to done, backend rtl, timeout extensions +0, resets +0
max: 256x256x4096 seq 2 bit-exact, 8267.8 ms submit to done, backend rtl, timeout extensions +16, resets +0
multi: 4 processes x 16 jobs ok, completed seq 2 -> 66
threads: 4 threads on one fd for 10 s, 4992 jobs ok and bit-exact, completed seq 66 -> 5058
threads: kmemleak clean
bad: 19 invalid submits rejected, device untouched
uapi_negatives: 11 negative cases ok, minimum shape ok
shared_bo_offsets: bit-exact, 2 submits with non-zero offsets
gemm_extremes: bit-exact, 24 elements, nan 10 inf 2 subnormal 3 negzero 0 zero_from_negzero 1
close_queued: job completed after handles closed, BOs freed
close_queued: kmemleak clean
wait_timeout: -ETIMEDOUT while stalled, completed after
lost_irq: recovered after 506 ms without a reset, next 4 jobs in 1 ms
reset_waiting: pid 208 status -5 after 722 ms
reset_waiting: pid 209 status 0 after 731 ms
reset_waiting: 1 ok, 0 -ETIMEDOUT, 1 -EIO, resets 0 -> 1
stall_inflight: stall set 319 ms after submit, PROGRESS last moved at 300 ms, reset at 1034 ms: 715 ms after the device stopped (job_timeout_ms 500), extensions +0, backend rtl
pause_at_timeout: job paused 600 ms (job_timeout_ms 500) finished after 600 ms, status 0, timeout handler +1, finished during probe +1, timeouts +0, resets +0
hang_under_load: guilty -EIO after 722 ms, 15 jobs pushed meanwhile
error_under_load: guilty -EIO after 12 ms, 3 jobs pushed meanwhile, error resets +1
hang_after_nohang: guilty -EIO after 660 ms, 5 jobs pushed meanwhile
small: 4x4x64 seq 5104 bit-exact, 0.2 ms submit to done, backend rtl, timeout extensions +0, resets +0
reload_after_jobs: driver reloaded, device DONE_SEQ_LO 0x000013f0
pause_at_timeout: job paused 600 ms (job_timeout_ms 500) finished after 600 ms, status 0, timeout handler +1, finished during probe +1, timeouts +0, resets +0
reload_after_jobs: kmemleak clean
kill_inflight: killed with 8 jobs on the ring, bystander ok, device completed 12 descriptors, everything freed
kill_inflight: kmemleak clean
stress: 60s, 2858 ok, 0 -ETIMEDOUT, 8 -EIO, 515 abandoned; 45 kills, 22 stalls (5 >= 1000 ms, 5 with a job and frozen seq/progress, 5 reset before release), 36 irq drops, 33 delay changes; resets +9, lost irqs +35
max: 256x256x4096 seq 3613 bit-exact, 8238.9 ms submit to done, backend rtl, timeout extensions +16, resets +0
stress: kmemleak clean
MXCORE-TEST: PASS
```

The block above is the output of `scripts/summarize-run.sh` at d1243be17c04523fdb676597d71d8df7f9b86de9 on the archived R5 logs (out/check/*.log and out/serial-*.log inside r5-out.tar.xz, plus r5-check-all.log), without rerunning R5. The archived r5-summary.md is the 03bf083 rendering and is unchanged. It differs from the block above only by these four added lines: `skip rtl-test-no-h1: no build/rtl-backend/libmxdot_rtl.so (built by rtl-backend/build.sh)`, `test-h1-checks: PASS`, `check-kernel-style: PASS (7 files, checkpatch --strict clean)`, and `check-ref-vs-h1: 2 file(s), H1 commit 3e73790`.

R5 started at 2026-11-26T16:10:08Z and finished at 2026-11-26T16:21:21Z. The 1-minute load average, from `/proc/loadavg` sampled every 30 s, was 2.84-37.78 over 23 samples. R5's C/KCSAN serial log has no `BUG: KCSAN` line. The archive is the build host's R5 evidence archive:

```
r5-check-all.log
r5-serial-c-kasan.log
r5-serial-c-kcsan.log
r5-serial-rtl-kasan.log
r5-qtest-c.log
r5-qtest-rtl.log
r5-host-test.log
r5-ref-vs-h1.log
r5-rtl-test.log
r5-out.tar.xz
r5-loadavg.log
r5-summary.md
r5-meta.txt
r5-listing.txt
```

## A4: c3ccf15 (round-4 acceptance)

```
fetch-sources          ok   (3s)
devbox                 ok   (1s)
host-test              ok   (2s)
ref-vs-h1              ok   (1s)
rtl-backend            ok   (3s)
rtl-test               ok   (1s)
qemu                   ok   (35s)
qtest-c                ok   (2s)
qtest-rtl              ok   (2s)
kernel-kasan           ok   (146s)
kernel-kcsan           ok   (139s)
driver-kasan           ok   (2s)
driver-kcsan           ok   (2s)
guest-tests            ok   (8s)
initramfs-c-kasan      ok   (1s)
vm-c-kasan             ok   (121s)
initramfs-c-kcsan      ok   (0s)
vm-c-kcsan             ok   (121s)
initramfs-rtl-kasan    ok   (1s)
vm-rtl-kasan           ok   (137s)
check-all: PASS
```

```
host-test.log:
PASS: 6000036 checks, 0 failures
checked 7 mismatches 0 parse-errors 0
test-check-serial: PASS
test-guest-kmemleak: PASS
test-doc-links: PASS
test-fetch-sources: PASS
skip rtl-test-no-h1: no build/rtl-backend/libmxdot_rtl.so (built by rtl-backend/build.sh)
test-h1-checks: PASS
test-judge-run: PASS
test-check-all: PASS
test-pins: PASS
test-build-qemu: PASS
test-guest-list: PASS
check-kernel-style: PASS (7 files, checkpatch --strict clean)

qtest-c.log:
ok 1 /x86_64/mxcore-accel/ids_and_defaults
ok 2 /x86_64/mxcore-accel/single_gemm
ok 3 /x86_64/mxcore-accel/ring_wraparound
ok 4 /x86_64/mxcore-accel/bad_descriptor
ok 5 /x86_64/mxcore-accel/reset_clears
ok 6 /x86_64/mxcore-accel/self_dma
ok 7 /x86_64/mxcore-accel/ring_shrunk
ok 8 /x86_64/mxcore-accel/ring_checks
ok 9 /x86_64/mxcore-accel/reset_inflight
ok 10 /x86_64/mxcore-accel/stall_release
ok 11 /x86_64/mxcore-accel/irq_unmask_pending
ok 12 /x86_64/mxcore-accel/fault_error
ok 13 /x86_64/mxcore-accel/fault_hooks

qtest-rtl.log:
ok 1 /x86_64/mxcore-accel/ids_and_defaults
ok 2 /x86_64/mxcore-accel/single_gemm
ok 3 /x86_64/mxcore-accel/ring_wraparound
ok 4 /x86_64/mxcore-accel/bad_descriptor
ok 5 /x86_64/mxcore-accel/reset_clears
ok 6 /x86_64/mxcore-accel/self_dma
ok 7 /x86_64/mxcore-accel/ring_shrunk
ok 8 /x86_64/mxcore-accel/ring_checks
ok 9 /x86_64/mxcore-accel/reset_inflight
ok 10 /x86_64/mxcore-accel/stall_release
ok 11 /x86_64/mxcore-accel/irq_unmask_pending
ok 12 /x86_64/mxcore-accel/fault_error

ref-vs-h1.log:
check-ref-vs-h1: 2 file(s), H1 commit 3e73790
checked 101276 mismatches 0 parse-errors 0

rtl-test.log:
rtl: 101283 blocks one at a time (1636 ns each), streamed (893 ns each), 405185 cycles
checked 101283 mismatches 0 parse-errors 0
```

Serial `serial-c-kasan.log`:

```
probe: kmemleak clean
small: 4x4x64 seq 1 bit-exact, 0.3 ms submit to done, backend c, timeout extensions +0, resets +0
max: 256x256x4096 seq 2 bit-exact, 357.3 ms submit to done, backend c, timeout extensions +0, resets +0
multi: 4 processes x 16 jobs ok, completed seq 2 -> 66
threads: 4 threads on one fd for 10 s, 4992 jobs ok and bit-exact, completed seq 66 -> 5058
threads: kmemleak clean
bad: 19 invalid submits rejected, device untouched
uapi_negatives: 11 negative cases ok, minimum shape ok
shared_bo_offsets: bit-exact, 2 submits with non-zero offsets
gemm_extremes: bit-exact, 24 elements, nan 10 inf 2 subnormal 3 negzero 0 zero_from_negzero 1
close_queued: job completed after handles closed, BOs freed
close_queued: kmemleak clean
wait_timeout: -ETIMEDOUT while stalled, completed after
lost_irq: recovered after 503 ms without a reset, next 4 jobs in 0 ms
reset_waiting: pid 212 status -5 after 725 ms
reset_waiting: pid 213 status 0 after 739 ms
reset_waiting: 1 ok, 0 -ETIMEDOUT, 1 -EIO, resets 0 -> 1
stall_inflight: stall set 314 ms after submit, PROGRESS last moved at 301 ms, reset at 1026 ms: 712 ms after the device stopped (job_timeout_ms 500), extensions +0, backend c
pause_at_timeout: job paused 600 ms (job_timeout_ms 500) finished after 600 ms, status 0, timeout handler +1, finished during probe +1, timeouts +0, resets +0
hang_under_load: guilty -EIO after 726 ms, 15 jobs pushed meanwhile
error_under_load: guilty -EIO after 7 ms, 2 jobs pushed meanwhile, error resets +1
hang_after_nohang: guilty -EIO after 527 ms, 5 jobs pushed meanwhile
small: 4x4x64 seq 5103 bit-exact, 0.3 ms submit to done, backend c, timeout extensions +0, resets +0
reload_after_jobs: driver reloaded, device DONE_SEQ_LO 0x000013ef
pause_at_timeout: job paused 600 ms (job_timeout_ms 500) finished after 601 ms, status 0, timeout handler +1, finished during probe +1, timeouts +0, resets +0
reload_after_jobs: kmemleak clean
kill_inflight: killed with 8 jobs on the ring, bystander ok, device completed 12 descriptors, everything freed
kill_inflight: kmemleak clean
stress: 60s, 7335 ok, 0 -ETIMEDOUT, 7 -EIO, 1168 abandoned; 45 kills, 22 stalls (5 >= 1000 ms, 5 with a job and frozen seq/progress, 5 reset before release), 36 irq drops, 33 delay changes; resets +9, lost irqs +38
max: 256x256x4096 seq 8722 bit-exact, 351.3 ms submit to done, backend c, timeout extensions +0, resets +0
stress: kmemleak clean
MXCORE-TEST: PASS
```

Serial `serial-c-kcsan.log`:

```
probe: kmemleak clean
small: 4x4x64 seq 1 bit-exact, 1.4 ms submit to done, backend c, timeout extensions +0, resets +0
max: 256x256x4096 seq 2 bit-exact, 349.7 ms submit to done, backend c, timeout extensions +0, resets +0
multi: 4 processes x 16 jobs ok, completed seq 2 -> 66
threads: 4 threads on one fd for 10 s, 4992 jobs ok and bit-exact, completed seq 66 -> 5058
threads: kmemleak clean
bad: 19 invalid submits rejected, device untouched
uapi_negatives: 11 negative cases ok, minimum shape ok
shared_bo_offsets: bit-exact, 2 submits with non-zero offsets
gemm_extremes: bit-exact, 24 elements, nan 10 inf 2 subnormal 3 negzero 0 zero_from_negzero 1
close_queued: job completed after handles closed, BOs freed
close_queued: kmemleak clean
wait_timeout: -ETIMEDOUT while stalled, completed after
lost_irq: recovered after 503 ms without a reset, next 4 jobs in 1 ms
reset_waiting: pid 214 status -5[   35.663622] mxcore_accel 0000:00:03.0: [drm] *ERROR* seq 5072 timed out: reset, 1 jobs replayed
reset_waiting: pid 215 status 0 after 733 ms
reset_waiting: 1 ok, 0 -ETIMEDOUT, 1 -EIO, resets 0 -> 1
stall_inflight: stall set 315 ms after submit, PROGRESS last moved at 301 ms, reset at 1029 ms: 714 ms after the device stopped (job_timeout_ms 500), extensions +0, backend c
pause_at_timeout: job paused 600 ms (job_timeout_ms 500) finished after 600 ms, status 0, timeout handler +1, finished during probe +1, timeouts +0, resets +0
hang_under_load: guilty -EIO after 728 ms, 15 jobs pushed meanwhile
error_under_load: guilty -EIO after 6 ms, 2 jobs pushed meanwhile, error resets +1
hang_after_nohang: guilty -EIO after 528 ms, 5 jobs pushed meanwhile
small: 4x4x64 seq 5103 bit-exact, 0.2 ms submit to done, backend c, timeout extensions +0, resets +0
reload_after_jobs: driver reloaded, device DONE_SEQ_LO 0x000013ef
pause_at_timeout: job paused 600 ms (job_timeout_ms 500) finished after 601 ms, status 0, timeout handler +1, finished during probe +1, timeouts +0, resets +0
reload_after_jobs: kmemleak clean
kill_inflight: killed with 8 jobs on the ring, bystander ok, device completed 12 descriptors, everything freed
kill_inflight: kmemleak clean
stress: 60s, 7429 ok, 0 -ETIMEDOUT, 7 -EIO, 1178 abandoned; 45 kills, 21 stalls (5 >= 1000 ms, 5 with a job and frozen seq/progress, 5 reset before release), 36 irq drops, 33 delay changes; resets +8, lost irqs +37
max: 256x256x4096 seq 8836 bit-exact, 352.3 ms submit to done, backend c, timeout extensions +0, resets +0
stress: kmemleak clean
MXCORE-TEST: PASS
```

Serial `serial-rtl-kasan.log`:

```
probe: kmemleak clean
small: 4x4x64 seq 1 bit-exact, 0.4 ms submit to done, backend rtl, timeout extensions +0, resets +0
max: 256x256x4096 seq 2 bit-exact, 8240.3 ms submit to done, backend rtl, timeout extensions +16, resets +0
multi: 4 processes x 16 jobs ok, completed seq 2 -> 66
threads: 4 threads on one fd for 10 s, 4992 jobs ok and bit-exact, completed seq 66 -> 5058
threads: kmemleak clean
bad: 19 invalid submits rejected, device untouched
uapi_negatives: 11 negative cases ok, minimum shape ok
shared_bo_offsets: bit-exact, 2 submits with non-zero offsets
gemm_extremes: bit-exact, 24 elements, nan 10 inf 2 subnormal 3 negzero 0 zero_from_negzero 1
close_queued: job completed after handles closed, BOs freed
close_queued: kmemleak clean
wait_timeout: -ETIMEDOUT while stalled, completed after
lost_irq: recovered after 501 ms without a reset, next 4 jobs in 0 ms
reset_waiting: pid 208 status -5 after 725 ms
reset_waiting: pid 209 status 0 after 738 ms
reset_waiting: 1 ok, 0 -ETIMEDOUT, 1 -EIO, resets 0 -> 1
stall_inflight: stall set 314 ms after submit, PROGRESS last moved at 301 ms, reset at 1029 ms: 715 ms after the device stopped (job_timeout_ms 500), extensions +0, backend rtl
pause_at_timeout: job paused 600 ms (job_timeout_ms 500) finished after 600 ms, status 0, timeout handler +1, finished during probe +1, timeouts +0, resets +0
hang_under_load: guilty -EIO after 727 ms, 15 jobs pushed meanwhile
error_under_load: guilty -EIO after 3 ms, 2 jobs pushed meanwhile, error resets +1
hang_after_nohang: guilty -EIO after 667 ms, 5 jobs pushed meanwhile
small: 4x4x64 seq 5103 bit-exact, 0.5 ms submit to done, backend rtl, timeout extensions +0, resets +0
reload_after_jobs: driver reloaded, device DONE_SEQ_LO 0x000013ef
pause_at_timeout: job paused 600 ms (job_timeout_ms 500) finished after 600 ms, status 0, timeout handler +1, finished during probe +1, timeouts +0, resets +0
reload_after_jobs: kmemleak clean
kill_inflight: killed with 8 jobs on the ring, bystander ok, device completed 12 descriptors, everything freed
kill_inflight: kmemleak clean
stress: 60s, 2990 ok, 0 -ETIMEDOUT, 9 -EIO, 525 abandoned; 45 kills, 22 stalls (5 >= 1000 ms, 5 with a job and frozen seq/progress, 5 reset before release), 36 irq drops, 33 delay changes; resets +9, lost irqs +34
max: 256x256x4096 seq 3755 bit-exact, 8516.2 ms submit to done, backend rtl, timeout extensions +16, resets +0
stress: kmemleak clean
MXCORE-TEST: PASS
```


A4 is the round-4 acceptance's own run of `env MXCORE_SOURCES=<main checkout>/third_party scripts/check-all.sh --clean`
in a clean detached worktree at `c3ccf15` (the main branch the acceptance started from), without any edit. It is
not one of the R0-R5 runs the published ranges come from; its values outside those ranges are in the table near the
top of this file. The block above is the output of `scripts/summarize-run.sh` on its logs, carriage returns removed.
It started at 2026-11-26T18:09:43Z and finished at 2026-11-26T18:21:51Z. The 1-minute load average, sampled every
30 s, was 3.79-59.68 over 25 samples (other review jobs ran at the same time). Its C/KCSAN serial log
has no `BUG: KCSAN` line. The logs are in `<portfolio>/wt/acc4-logs/a4-c3ccf15.tar.xz` on the build host (sha256
`bc0ce0482ce3bf8ffcaa6e03c89441c64a1b689fa5973aeb7999f9b885908bbb`). The acceptance's later commits changed
`kill_inflight`, `reset_while_waiting`, the end of `check-all.sh` and the `job_timeout_ms` description, so A4's
`kill_inflight` and `reset_waiting` lines have the old form. Since then `kill_inflight` prints the count still on the
ring after the victim exited and runs with `x-fault-delay-ms` 100 instead of 40.
