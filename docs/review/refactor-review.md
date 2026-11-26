# Refactor review: mxcore-accel (H3), HEAD 873cfd1

Date: 2026-11-25. Input: the whole tracked tree at `873cfd1` (code, tests, scripts, build files, docs), the H3 section of
the portfolio design (`design.md`), `contracts/mx_dot.md`, `docs/plan.md`, and every earlier review in `docs/review/`.

## Method

Seven lenses, each reviewed independently from the code. Lens (a), correctness against the contracts and the design,
was split three ways:

| Lens | Scope |
|---|---|
| a1 | driver concurrency, locking, lifetimes, IRQ, timeout/reset, and what a hostile caller can do through the uapi (checked against the pinned Linux 7.3.6 sources) |
| a2 | QEMU device model and RTL glue, against `docs/device.md` and a hostile guest (checked against the pinned QEMU 10.2.4 sources) |
| a3 | arithmetic and data layout against `contracts/mx_dot.md` |
| b | structure: boundaries, duplication, dead code, naming, oversized files, copy-paste |
| c | tests: tests that cannot fail, missing negative and boundary cases, flaky or slow tests, claims with no test behind them |
| d | reproducibility: pins, absolute paths, local state, whether a clean checkout passes |
| e | docs against code: every number and claim traced to the command that produces it |

Verification: every finding was checked again, with the aim of refuting it. Critical and Important findings got
three checks: code truth, reachability of the scenario, and scope/duplicate/severity. Minor findings got one check
covering all three. A finding is kept only if it was not refuted (at most one of three checks refuting for C/I, none
for Minor). The severity below is the majority view of the checks. Then a completeness pass looked for unread files
and unanswered questions, and focused reviews covered its gaps (section "Completeness round").

What was run: lens d ran the fast non-VM steps in a scratch worktree (fetch-sources with
`MXCORE_SOURCES`, `make host-test`, `check-ref-vs-h1.sh`, `rtl-backend/build.sh`, `make rtl-test`). All of them
passed with the documented counts. Lens c ran the H1-vector probes and check-serial probes listed below. No kernel or
QEMU builds and no VMs were run in the review: the guest and qtest repros below are commands, not observed output,
unless marked "observed". The full regression runs in Step 3.

Open items of `recheck.md` (round 3, as committed in `ff8c7e6`) were not re-reported. Their status is at the end.

## Findings

### Critical

**RR-C1. A guest can trigger a heap use-after-free in QEMU: the C write can land on the device's own CTRL.RESET.**
(a2; 3/3 checks confirm, Critical)
`patches/qemu/0001-…patch:270-286` (`mx_finish`, tree `hw/misc/mxcore_accel.c:366-382`) calls
`pci_dma_write(&s->pdev, s->c_addr, s->cbuf, s->cbytes)`. It runs from the virtual-clock timer (`mx_timer_cb`,
`0001:288-300`) and from the `x-fault-stall` setter (`0001:426-434`). Neither is covered by the device's
`mem_reentrancy_guard`, because only the BHs are created with `qemu_bh_new_guarded` (QEMU `util/async.c:160-176`;
timers never engage the guard). If `c_addr` points into BAR0, the write is dispatched as MMIO into `mx_write`. A C word
with bit 1 set that lands on CTRL runs `mx_soft_reset` → `mx_drop_work` → `g_free(s->cbuf)` (`0001:181-189`), and
`flatview_write_continue` (`system/physmem.c:3289-3311`) keeps reading the freed buffer for the rest of the M·N·4 bytes.
Afterwards `mx_finish` also sets HEAD=1, COMPLETED_SEQ and IRQ DONE right after the reset. The descriptor and A/B
reads in `mx_start` are safe because they run in the guarded `mx_bh` (a re-entrant access there gets
`MEMTX_ACCESS_ERROR` → error 2). A C value with bit 1 set is easy to produce: M=1, N=2, K=64 with A/B blocks whose
sum is 2^20+2^-2 gives C[0]=0x49800002. Reachable by a guest kernel or root programming the BAR, not through the driver
uapi (C is bounded to a RAM BO).
Repro (qtest): ring with one descriptor whose `c_addr` is BAR0+0x08 (from `qpci_iomap`), A/B as above, N=256,
`qtest_clock_step(10 ms)`. On an ASan build: heap-use-after-free READ in `flatview_write_continue_step` under
`mx_finish`←`mx_timer_cb`, freed by `mx_drop_work`←`mx_soft_reset`←`mx_write`. Without ASan: RING_HEAD==1 and
COMPLETED_SEQ==1 right after the reset. Expected: the self-DMA is blocked and reported as error 2, as in `mx_start`.

**RR-C2. After a driver re-probe, the stale COMPLETED_SEQ makes new jobs look finished before the device ran them.**
(a1; 3/3 confirm, Critical)
CTRL.RESET keeps COMPLETED_SEQ (`docs/device.md:101-103`, QEMU `mx_soft_reset`), and nothing on the unbind/bind path
resets the function: the device has no FLR or PM capability, and `pci_device_remove`/`local_pci_probe` in 7.3.6 do no
reset. A new driver instance numbers its jobs from 1 again (`hw_seq` lives in a freshly zeroed `mxcore_dev`,
`driver/mxcore_job.c:162-165`), while `mxcore_retire_done()` (`driver/mxcore_job.c:107-126`) retires every inflight job
with `seqno <= COMPLETED_SEQ`. The first timeout-handler entry (`driver/mxcore_reset.c:93`) therefore signals such
jobs with status 0 as "lost IRQs" although the device has not finished them. Consequences: WAIT returns 0 with C
unwritten; `free_job` drops the BO references, so once user space closes the handles the pages are freed while the
device still writes C into them (guest memory corruption); after a real hang the reset blames a job that never ran.
The window lasts until the first completion after the re-probe. Any job longer than `job_timeout_ms` hits it (every
RTL max GEMM, any delay or stall). `tests/guest/list` reloads the module only in `test_probe`, before any job.
Repro (guest): `insmod`, `mxgemm_test small` (COMPLETED_SEQ=1), `rmmod`, `insmod`, `mxgemm_test pause_at_timeout`.
Expected: done at ~600 ms with correct C. Predicted: status 0 at ~500 ms, dmesg "job seq 1 finished without an
interrupt", C still 0xA5.

**RR-C3. Use-after-free read in `mxcore_file_prune()` when two threads SUBMIT on the same fd.**
(a1; 3/3 confirm, Critical)
`driver/mxcore_job.c:248-258` walks `mf->fences` with `xa_for_each`, which returns each entry after `xa_find()` has
dropped its RCU read lock (7.3.6 `lib/xarray.c:2192-2210`), and takes no reference. The body dereferences `f`
(`dma_fence_is_signaled(f)`, `f->error`). It is called at `:352` after `submit_lock` is released and SUBMIT takes no
lock (`driver/mxcore_drv.c:120`), so a second thread of the same file (or a forked process sharing the fd) can
`xa_cmpxchg` the same entry away and drop the last reference (`drm_sched_fence_release_finished` → `call_rcu` →
`kmem_cache_free`). The guest kernel is `PREEMPT_RCU`, so the first thread can be preempted between `xa_find()` and the
dereference for a grace period. Effect: a KASAN-visible read of freed slab memory, reachable by an unprivileged process.
The comment at `:254` covers the double put, not this stale dereference.
Repro (guest, KASAN): one fd, two threads looping SUBMIT 4×4×64 with a large table kept alive (queued jobs behind
`x-fault-delay-ms`), vCPUs oversubscribed, for minutes. Expected: no report. Predicted: eventually
`BUG: KASAN: slab-use-after-free in mxcore_file_prune`. The window is narrow; no deterministic repro.

### Important

**RR-I1. WAIT reports a job killed by a hang reset as `-ETIMEDOUT`, the value the uapi reserves for "not finished
yet".** (a1 A1-1, e E-1, c C-T9; 3/3 confirm Important for both a1 and e)
`include/uapi/drm/mxcore_accel.h:57-61` defines `@status` as "0 done, -ETIMEDOUT not finished yet, -EIO the job was
lost (device error or reset)". The driver fails the guilty job of a timeout reset with -ETIMEDOUT
(`driver/mxcore_reset.c:142`), drm_sched copies that onto the finished fence (7.3.6 `sched_main.c:184-188`,
`sched_fence.c:80-85`), and WAIT reports `dma_fence_is_signaled(f) ? f->error : -ETIMEDOUT`
(`driver/mxcore_job.c:400`). A terminally failed job thus reports "not finished yet" on every later WAIT, so a client
written to the header (`while (status == -ETIMEDOUT) wait(seq, 10 ms)`) spins forever. `docs/results/faults.md:107-108`
("so user space can tell the two apart") and `docs/plan.md` Review Focus 2 ("the waiter gets -EIO or completes")
disagree with the code. The header also omits `-ENODEV` (a WAIT blocked during unbind,
`driver/mxcore_drv.c:212`), and the SUBMIT comment says "anything else is -EINVAL" while unknown handles give -ENOENT.
Repro (guest): `hostctl qom-set x-fault-stall true`; submit one 4×4×64 job; WAIT(-1) returns after ~720 ms with
status -110; then WAIT(0) and WAIT(100 ms) also return -110 at once, forever. Expected per the uapi: -EIO.

**RR-I2. Hang and device-error recovery is postponed by every job pushed to the ring.** (a1 A1-3; checks: code
truth and scenario Important, scope Minor)
In 7.3.6, `drm_sched_run_job_work` → `drm_sched_job_begin` → `drm_sched_start_timeout()` calls
`mod_delayed_work(work_tdr, timeout)` for every job reaching `run_job`
(`third_party/linux-7.3.6/drivers/gpu/drm/scheduler/sched_main.c:198-205, 296-304, 1045`), which restarts the timer.
So the timeout measures "since the last push", not "oldest job running" as `driver/mxcore_reset.c:5-6` says. While the
head job hangs, any process submitting more often than every 500 ms keeps the device unrecovered until 255 jobs are on
the ring (up to ~127 s), and all waiters stay blocked. The "reset right away" on device ERROR
(`driver/mxcore_job.c:146`) is subject to the same re-arming once the free worker re-arms the timer. The README and
`faults.md` recovery times hold only when nobody else submits.
Repro (guest): stall the device; process A submits one job and WAITs; process B submits a 4×4×64 job every 400 ms for
20 s. Expected per the docs: A gets its failure at ~0.7 s. Predicted: at ~20.7 s.

**RR-I3. `test_reset_while_waiting` cannot fail on the innocent job.** (c C-T1; 3/3 confirm Important)
In the forked waiter, every failure goes through `die()` → `exit(1)` (`tests/guest/mxgemm_test.c:41-50`), and exit 1
is also the code for status -EIO (`:536`), which the parent counts as `eio++` (`:566`). The only assertion is
`timedout >= 1` (`:571`); `ok == 1` and `eio == 0` are not required. So a broken replay (innocent job gets -EIO or
-ETIMEDOUT, or waits 2-10 s) or a wrong C on the replayed job still passes. No other test checks replay. This is the
test behind README "innocent queued job replayed and correct".
Repro: mutant in `driver/mxcore_reset.c:152-154` that fails the remaining jobs with -EIO instead of replaying them,
then `scripts/run-vm.sh --tests test_reset_while_waiting.sh` → PASS with `0 ok, 1 -ETIMEDOUT, 1 -EIO`.

### Minor

Driver (a1):
- **RR-m1** (A1-2; one check Important, two Minor). SUBMIT never limits a file's outstanding jobs: job, hw fence,
  `drm_sched_fence` and an xarray slot per submit, GFP_KERNEL without accounting (`driver/mxcore_job.c:298,316,328,339`);
  the credit limit bounds only jobs on the ring. A loop of submits without WAIT can exhaust guest memory; `close()` then
  blocks until the backlog has reached the ring, unlike the "bounded" comment at `:238`. Repro: many fds × SUBMIT on a
  stalled device without WAIT, watch Slab in `/proc/meminfo`.
- **RR-m2** (A1-6). If the head job completes between the last probe poll and CTRL.RESET, the reset blames the next job
  (`driver/mxcore_reset.c:111-126, 134-152`): the post-reset retire signals `bad` with 0 and `list_first_entry` then
  fails a job that just started. Repro: `x-fault-delay-ms 700`, two queued small jobs, repeated.
- **RR-m3** (A1-7). WAIT on another file's seq returns status 0 at once even while that job runs
  (`driver/mxcore_job.c:381-385`); an interrupted WAIT restarts its full relative timeout (`:388-399`).
- **RR-m4** (A1-8). `dma_fence_init(..., &mx->job_lock, ...)` (`driver/mxcore_job.c:163`) uses the external-lock form
  that 7.3.6 marks as not for new users (`drivers/dma-buf/dma-fence.c:1105-1110`), with 32-bit `is_later` semantics for
  64-bit seqs.
- **RR-m5** (A1-9). Jobs of a SIGKILLed process that were still queued are freed later from `system_wq`
  (`sched_entity.c:241-291`) through our `free_job`; nothing waits for them before `drm_sched_fini` and `kfree(mx)`
  (`driver/mxcore_job.c:192-195`), so an rmmod right after the kill can run freed code. Narrow, needs root.
- **RR-m6** (A1-10, c C-T7). The device-error path (IRQ ERROR → `hw_err` → `-EIO`, `driver/mxcore_job.c:145-149`,
  `mxcore_reset.c:141-162`) and unbind/rmmod with jobs queued are never exercised: no fault hook makes the device raise
  ERROR, and `test_probe` reloads only before any job.

Device and RTL glue (a2):
- **RR-m7** (A2-2, c C-T8). The qtests never put work in flight when CTRL.RESET hits: `reset_clears` and `fault_hooks`
  set `x-fault-stall` before the doorbell (`0001:1144-1145`), so `mx_bh` starts nothing. Untested: reset of in-flight or
  held work, release of a held completion, COMPLETED_SEQ kept across RESET (which the driver relies on), IRQ_MASK unmask
  with a pending bit, system reset values, error 4 for base/tail, error 2 for B/descriptor/C faults. Repro: delete
  `mx_drop_work(s)` from `mx_soft_reset` → all 6 qtests still pass.
- **RR-m8** (A2-5). `mx_ring_ok` (`0001:200-204`) does not check HEAD < RING_SIZE or wrap of `ring_base + head*64`:
  after RING_SIZE is shrunk without a reset, the device fetches a descriptor outside the ring. Repro: ring of 8, five
  completions, RING_SIZE=4, descriptor at slot 5 completes.
- **RR-m9** (A2-4, e E-8). `docs/device.md` describes behaviour the model lacks: "device reset (system reset or FLR)"
  (no FLR capability, `0001:458`), "C is not written" on a failed C write (the RAM part of a range that runs past RAM is
  written), PROGRESS zeroed by device reset (a cancelled RTL worker adds its current row), and the PCI-ID survey misses
  `PCI_DEVICE_ID_QEMU_IPMI` 0x1112 (`include/hw/pci/pci.h:62`; 0x11f7 is still free).
- **RR-m10** (A2-6). `backend=c` computes a whole descriptor inside the main-loop BH with the BQL held
  (`hw/misc/mxcore_accel.c:258-267`): 0.3-0.9 s for a max GEMM, during which QMP, MMIO exits and timers stall.

Arithmetic and layout (a3):
- **RR-m11** (A3-2, c C-T10). Every end-to-end case uses scales 118..137 (`scripts/gen-gemm-case.py:30`, qtest
  `rand_blocks`), so only exact normal block results ever pass through the device: NaN scales, overflow, subnormal
  rounding, signed zero and Inf+(-Inf) in the K-sum are checked on the host only. `docs/results/backends.md:25-26` calls
  the guest RTL run "an independent arithmetic check end to end".
- **RR-m12** (A3-3). No accepted submit uses non-zero offsets or a shared BO (`tests/guest/mxgemm_test.c:130-142`), so
  `dma_addr + off` (`driver/mxcore_job.c:277-280, 321-323`) is untested. Repro: return `dma_addr` without `off` → suite
  still passes.
- **RR-m13** (A3-4). The "element order" checks (`tests/host/sample.vec:1,4`, `tests/host/test_mxdot_ref.c:41`) cannot
  fail: S is invariant under one permutation applied to both operands, which is what every component does.
- **RR-m14** (A3-5). The interface docs do not say that C is little-endian or that every NaN in C is 0x7FC00000
  (`docs/device.md:56-66`, uapi header `:5-7`).

Tests (c):
- **RR-m15** (D-2, A3-1, C-T2; checks split Important/Minor). `scripts/check-ref-vs-h1.sh:7` (`mapfile < <(...)`) and
  the `rtl-test` recipe (`Makefile:18`, `$$(scripts/h1-vectors.sh)`) ignore a failing `h1-vectors.sh`, and
  `mxdot_tool` exits 0 after checking 0 lines (`tests/host/mxdot_tool.c:148-149`). Observed by lens c and d:
  `MXCORE_H1=/nonexistent scripts/check-ref-vs-h1.sh` → `checked 0`, exit 0; `make rtl-test` → `checked 7`, exit 0.
  These are the commands behind README's 101,276 and 101,283.
- **RR-m16** (B-1, C-T5). Nothing ties the guest tests that ran to the tests that exist: `tests/guest/run-all.sh:9` runs
  whatever `/tests/list` holds (empty → PASS), `scripts/run-vm.sh:61` checks only the PASS line, nothing compares the
  wrappers with the list, and the RTL suite never checks it ran on `backend=rtl`. `scripts/check-all.sh:54` prints
  `check-all: PASS` before its last check (`:55`).
- **RR-m17** (C-T11). `scripts/run-vm.sh:52-62` ignores QEMU's exit status once a PASS line exists: a QEMU crash at
  teardown, or a guest hang in `poweroff` until `timeout`, still passes.
- **RR-m18** (C-T3). `scripts/check-serial.sh:7-9` greps for hung-task, soft-lockup and UBSAN reports that the guest
  kernel cannot print (`DETECT_HUNG_TASK`, `SOFTLOCKUP_DETECTOR`, `UBSAN` unset in `build/linux-kasan/.config`), and
  misses RCU "self-detected stall" and "expedited stalls". Repro: a log with
  `rcu: INFO: rcu_preempt self-detected stall on CPU` → exit 0.
- **RR-m19** (C-T6). Uncovered uapi negatives: bad `b_handle`, misaligned/past-end `b_offset`, a/c offset overflow,
  BO_CREATE 64 MiB+1 and pad, MMAP_OFFSET pad/bad handle, WAIT pad/seq 0; valid minimums k=32, m=1, n=1 are never
  submitted (`tests/guest/mxgemm_test.c:302-342`).

Structure (b):
- **RR-m20** (B-2). The guest-test registry is kept by hand in six places that have drifted: the header comment
  (`tests/guest/mxgemm_test.c:4-14`, no `stall_inflight`), the usage string (`:931-933`, no `pause_at_timeout`), the
  strcmp chain, `tests/guest/list`, the wrappers, and the regex in `scripts/summarize-run.sh:24`.
- **RR-m21** (B-9). `run_one`, `multi_child`, `test_close_queued` and `test_wait_timeout` hand-roll the buffer setup
  that `gemm_new/gemm_close` (`tests/guest/mxgemm_test.c:429-454`) provide; helpers sit below a "Task 7" banner with a
  forward declaration of `now_ms`; timeouts are spelled `N * 1000 * 1000 * 1000` twelve times.
- **RR-m22** (B-3, A2-7, e E-7). The register map and GEMM limits are hand-copied into the driver header, the device
  enum and the qtest defines; `docs/plan.md`'s interface table (`:43-60`), which `:37` calls fixed, lacks PROGRESS
  (0x03C) and error 5, and the driver has no `MXCORE_ERR_BACKEND`.
- **RR-m23** (B-6). The devbox re-exec idiom is copied into 8 scripts, and env knobs are forwarded by hand-built,
  unquoted `MXCORE_DEVBOX_ARGS` strings: `MXCORE_QEMU`, `MXCORE_SERIAL` and `MXCORE_QMP` set on the host are silently
  ignored by `run-vm.sh`. Only `run-vm.sh` validates its arguments (`build-kernel.sh kcasn` builds a kernel named
  kcasn).
- **RR-m24** (B-7). The RTL backend ABI is declared three times (`rtl-backend/mxdot_rtl.h`, `#define MXDOT_RTL_ABI` in
  the device patch, hand-typed casts in `tests/host/mxdot_tool.c`); a prototype change compiles silently.
- **RR-m25** (B-8). 62 lines over 100 columns (67 counting each tab as 8 columns; see RR-m38) in `driver/` and the uapi header (warnings in patch-mode checkpatch),
  2 `kzalloc_obj` warnings, a mutex without a comment.
- **RR-m26** (B-10). Pins are duplicated: the QEMU tag in three scripts, the H1 commit scraped from a Markdown table cell
  in two scripts (so `docs/versions.md` is build input), the QOM id `mx` assumed in five places.

Reproducibility (d):
- **RR-m27** (D-1). The QEMU build downloads four meson subprojects from gitlab.com (`scripts/build-qemu.sh:37-40`,
  configure without `--disable-download`); `MXCORE_SOURCES` runs were never offline.
- **RR-m28** (D-3, e E-10). README says everything runs in the devbox, but `fetch-sources.sh` and `check-ref-vs-h1.sh`
  run on the host (host make/cc/git/curl/tar), every devbox step needs `/dev/kvm`, and the README gives no requirements
  and no way to get H1.
- **RR-m29** (D-4). A half-extracted Linux tree is accepted forever (`scripts/fetch-sources.sh:36,60-62`), and a failed
  `git am` leaves `rebase-apply` behind so every later `build-qemu.sh` fails (`:16-25`).

Docs (e):
- **RR-m30** (E-3). `docs/results/backends.md:46` says the small case is dominated by the device's 1 µs + 2 ns/block cost
  (1,064 ns vs 0.4-4.5 ms measured); `:58` "9-10 s (in the run above)" vs 10.3-10.5 s in R2; the comment at
  `tests/guest/mxgemm_test.c:206` says ~8 s.
- **RR-m31** (E-4). README:14 labels 6,000,036 checks "vs host-double oracle"; 4,000,000 of them compare
  `fp32_add_rne` with host float addition and 36 are hand cases. README:15 says "the same vectors" for 101,283 lines =
  101,276 + 7 sample lines.
- **RR-m32** (E-5). "Innocent queued job replayed and correct 4-26 ms later" subtracts two per-child durations with
  different start times and mostly measures the test's own un-stall round trip.
- **RR-m33** (E-9). `MODULE_PARM_DESC(job_timeout_ms, "A job running longer than this resets the device")`
  (`driver/mxcore_job.c:29`) is stale since the progress probe and extensions.

Refuted (not kept, for the record): A2-3 (error 5 unrecoverable: unreachable with the pinned RTL), B-4 (test literals
tied to driver constants), B-5 (QEMU patch export workflow), B-11 (driver file boundaries), B-12 (dead code and
names), B-13 (devbox image not rebuilt on Dockerfile change), B-14 (ranges hand-copied; duplicate of recheck m-3),
D-5 (apt not pinned; already in `final.md`), E-2 ("about 10 minutes"), E-6 (snapshot docs), C-T4 (kmemleak after
rmmod).

### Completeness round

The completeness pass named six gaps; focused reviews covered them and the same verification applied (19 findings, 15 kept).
Kept, beyond the items above:

- **RR-I4** (Important; 2 of 3 checks Important). `README.md:37` lists `dma_resv` among what the driver reuses, but
  the driver never uses it: SUBMIT adds no fence to any reservation object (`git grep -n resv 873cfd1 -- driver include`
  prints nothing). The first-screen reuse table is a required deliverable (design.md), so the claim must be true.
- **RR-I5** (Important, 3/3). RR-m5 is under-rated: rmmod itself starts the killed-job chain (`mxcore_remove` →
  `mxcore_job_cancel_all` signals the ring jobs), and user space controls how long the chain is (any queue deeper than
  the ring), so the drmm release (`driver/mxcore_job.c:192-195`) races a long chain of `system_wq` frees through our
  `free_job`. Same fix as RR-m5.
- **RR-m34** (Minor). Synchronisation is explicit-only (WAIT), but no doc says so: a BO exported with PRIME looks idle
  to dma-buf poll/sync while a job writing it runs (`include/uapi/drm/mxcore_accel.h:3-8`).
- **RR-m35** (Minor; checks split Important/Minor). The uapi promises BO_CREATE up to 64 MiB
  (`include/uapi/drm/mxcore_accel.h:23`, `MXCORE_MAX_BO_SIZE`), but the buffer is one physically contiguous
  dma-direct allocation capped at `MAX_PAGE_ORDER` (4 MiB) on the reference guest (no CMA, no IOMMU), so every larger
  size fails with a silent `-ENOMEM`. No GEMM needs more than 1 MiB per operand.
- **RR-m36** (Minor). BO_CREATE has no per-file or per-device budget: one opener can pin guest RAM in unmovable DMA
  pages that do not count toward its RSS (`driver/mxcore_gem.c:41-55`). Sibling of RR-m1.
- **RR-m37** (Minor). No kernel-style or static-analysis step runs anywhere: checkpatch is called by no script, sparse
  is not in the devbox, and gcc does not check `__le32`, so a dropped `cpu_to_le32()` builds clean
  (`driver/mxcore_job.c:321-326`).
- **RR-m38** (Minor). RR-m25's count is wrong: checkpatch measures with tab stops, giving 62 long lines, not 67; and
  the "0 errors" baseline holds only in `-f` mode (patch mode adds MISSING_SIGN_OFF for these commits).
- **RR-m39** (Minor). No CI, which design.md lists as a per-repo deliverable, and the deviation is recorded nowhere.
- **RR-m40** (Minor). The guest kernel has no fault injection (`FAILSLAB`, `FAIL_PAGE_ALLOC`), so no allocation-failure
  unwind in the driver can be exercised; the obvious `failslab=` run would pass vacuously (GFP_KERNEL is skipped by
  default).
- **RR-m41** (Minor; 3/3 Minor). QEMU is built and run without ASan/UBSan/TSan anywhere in the regression
  (`scripts/build-qemu.sh:38-40`), so host-side memory-safety bugs such as RR-C1 are found only by reading.

Refuted in this round: a second self-MSI reentrancy channel (duplicate of RR-C1, covered by its fix), errored fences
pinning slab until close (documented limit), the warning that distro sparse checks nothing on 7.3.6 (not a defect in
H3), and that the planned two-thread run cannot tell a fixed driver from a broken one (true, and acted on: RR-C3 was
shown with a widened window, see `docs/review/refactor.md`).

### Open items from recheck round 3 (`docs/review/recheck.md` as committed in `ff8c7e6`)

- **C-1** still open: `docs/results/runs.md:14` and `docs/review/fix-notes.md:3` cite `docs/review/recheck.md` for the
  round-2 reproduction table; that file now holds round 3 (round 2 is `recheck-round2.md`).
- **I-1** still open: `tests/guest/mxgemm_test.c:755` reads `inflight` and only prints it; 3 of 9 recorded runs killed
  the victim with 0 jobs on the ring.
- m-1 (R1 counted twice), m-2 (faults.md/backends.md slips), m-3 (two ranges exceeded), m-4 (pause_at_timeout message),
  m-5 (KCSAN classifier, truncated report followed by another), m-6 (weak host tests): open.

## Refactor plan

Rules: each commit makes the code easier to read, test or reproduce, or fixes a verified defect. Refactors keep
behaviour; a bug fix comes with a test that fails first (or, where the defect is a race that cannot be forced, a
regression test plus the reasoning). Interfaces (uapi structs and ioctl numbers, register map, descriptor, PCI IDs)
do not change; RR-I1 changes the driver to match the documented uapi, and the docs and tests move with it. Fast tests
after every commit: `make host-test` (devbox), driver build W=1 for both flavours plus checkpatch, guest-test build,
and the guest tests or qtests the commit touches.

Order:

1. **Safety nets first** (so the later moves are checked):
   - `scripts/test-guest-list.sh` in `make host-test`: wrappers == `tests/guest/list` == `mxgemm_test` dispatch (RR-m16,
     RR-m20).
   - `run-vm.sh`: the number of `MXCORE-RUN: … ok` lines must equal the number of tests run, never zero; QEMU must exit
     0 (RR-m16, RR-m17). `check-all.sh` prints PASS only after its last check.
   - H1-vector checks fail closed: `h1-vectors.sh` status checked, `mxdot_tool --expect N` (RR-m15).
2. **Guest test program** (`tests/guest/mxgemm_test.c`): helpers moved above the tests, phase-1 tests use the `gemm`
   helpers, `SEC_NS`, table-driven dispatch that prints the usage, and a child exit code that cannot collide with a
   status (RR-m20, RR-m21). `summarize-run.sh` selects result lines by the `MXCORE-RUN` markers, not a hand-kept list
   (checked by diffing old and new output on a saved run).
3. **Scripts**: `devbox/run.sh` forwards every `MXCORE_*` variable, the per-script `MXCORE_DEVBOX_ARGS` strings go,
   flavours and options are validated, and `check-ref-vs-h1.sh` runs in the devbox like every other step (RR-m23,
   RR-m28). One `scripts/pins.sh` holds QEMU tag/commit, Linux version/hash and the H1 commit; `docs/versions.md` no
   longer feeds the build, and a host test checks that it quotes the same values (RR-m26).
4. **Driver style and readability**: checkpatch `--strict` clean (RR-m25), `MXCORE_ERR_BACKEND` and the error names in
   messages (RR-m22), `mxcore_timedout_job` split into a progress probe and a reset/replay helper, accurate
   `MODULE_PARM_DESC` (RR-m33).
5. **QEMU**: one register header shared by the device and the qtest (RR-m22), kept as new patches on top of the two
   existing ones.
6. **Verified bugs, test first**:
   - RR-C1: qtest with C pointed at BAR0 expects error 2; fix by completing from a guarded BH (and taking the C buffer
     before the write). RR-m8 (HEAD check) and the RR-m7 qtests (reset of in-flight and held work, COMPLETED_SEQ kept)
     go with it.
   - RR-C2: guest test "job, reload, slow job" expects correct C at ~600 ms; fix by starting `hw_seq` at the device's
     COMPLETED_SEQ at probe.
   - RR-C3: two-thread submit guest test (regression net; the race cannot be forced); fix by pruning under the xarray
     lock.
   - RR-I1: tests expect -EIO for the reset job and a finite WAIT that does not report "not finished"; fix in the
     driver; uapi comment lists -ENODEV and -ENOENT; docs updated.
   - RR-I3: reset_waiting requires ok == 1, eio == 0 and the replay checks; recheck I-1: kill_inflight waits for and
     asserts jobs on the ring.
   - RR-m2 (blame race) and RR-m5 (entity-killed jobs outliving the module), with reasoning where no test can force
     the race.
7. **Docs**: fix the claims above (RR-m9, RR-m11, RR-m14, RR-m30 to RR-m32, C-1, m-1, m-2), keep the observed ranges
   once in README and link to them, move review history out of `faults.md`, mark `plan.md`'s interface tables as the
   plan of record with `docs/device.md` and the uapi header as current, add README requirements.

Deliberately stays:
- The 13 (then more) `test_*.sh` wrappers: they are the unit that `--tests`, `MXCORE-TEST: FAIL <name>`, `runs.md` and
  `faults.md` name. Only their registry gets a check.
- One static guest test binary; no split into several files unless it is still unwieldy after the dedupe.
- The driver's four-file layout and the global debugfs directory (tests read `/sys/kernel/debug/mxcore/regs`).
- The copy of `mxdot_ref.[ch]` inside the QEMU patch (QEMU must build standalone; `build-qemu.sh` checks it matches).
- The two existing QEMU patches are not rewritten; new work comes as new patches.

Left for the fix run (not refactors, and each needs a behaviour or interface decision): RR-I2 (needs a driver-side
watchdog for the ring head), RR-m1 (a per-file job cap changes SUBMIT's errors), RR-m3, RR-m4, RR-m6 (needs a test-only
error hook), RR-m10, RR-m11/RR-m12/RR-m19 (new test cases), RR-m13, RR-m18 (kernel config change), RR-m24, RR-m27,
RR-m29, recheck m-3 to m-7. Anything from this list done along the way is marked in `docs/review/refactor.md`.
