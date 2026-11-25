REVIEW: DONE

# Independent review: mxcore-accel (H3), HEAD 664d20a

Reviewer: an independent reviewer who did not write this code. Date: 2026-11-25, host home-ubuntu (32 threads, 123 GiB).
Method: rebuild and re-run from clean copies where that was possible in this review; read the code otherwise.
STATUS.md, README.md and docs/results were not taken on trust.

## Limits of this review (read first)

- **`scripts/check-all.sh --clean` was not run by the reviewer.** No repo script or built binary was run directly
  (`scripts/*.sh`, `build/host/mxdot_tool`, ...); only `make`, `git`, `docker` and read-only commands were used. So the qtests, both kernels, the three guest runs and
  every guest-side number (GEMM times, stress counts, fault timings) are **not reproduced** here. For those, the
  table below compares the docs with the author's own most recent logs (`out/check/*.log`, `out/serial-*.log`,
  2026-11-24 12:36–12:46). That checks consistency, not reproduction.
- What *was* reproduced from a clean clone (`git clone` of HEAD plus a clone of H1, under
  `build/review-root/`, fresh `build/`): `make host-test` and `make rtl-test`. `make rtl-test` Verilates H1's
  `mx_dot.sv` from scratch in the devbox and runs every H1 vector line through both the C reference and the RTL.
- Plan items about formal proofs, coverage bins and seeded bugs belong to H1, not H3. The H3 plan has none, so they
  are N/A here.

## Findings

### Critical

None found. Within what could be checked, the arithmetic claims hold and the tests compare against independent
expected values.

### Important

**I1. A stalled job that has already started is reset after about two timeout periods (~1 s), not one; the docs
say one.**
`driver/mxcore_job.c:173` takes the PROGRESS baseline in `run_job`, before the device has computed anything for
the job. `driver/mxcore_reset.c:85-94` returns `NO_HANG` (an extension) whenever PROGRESS differs from that
baseline. The device adds to PROGRESS for **both** backends: `patches/qemu/0002-...patch:189` is in the shared
compute loop, and the C backend computes the whole job when it starts, then models time on the timer. So any job the
device started before it stalled gets one extension on its first timeout and is reset only at the second. This
contradicts `docs/results/backends.md:46-47` ("A job on a device that makes no progress is still reset after one
period") and the README hang-recovery line (`README.md:21`, "~500 ms"). The ~500 ms result holds only for the
case `test_reset_while_waiting` builds: the stall is set *before* submit, so the device never starts the job and
PROGRESS never moves.
Evidence in the author's logs: the 60 s stress injects 25 stalls of 100–700 ms. After Task 8 it gets `resets +1`
with C (`out/serial-c-kasan.log`) and `resets +0, 0 -ETIMEDOUT` with RTL (`out/serial-rtl-kasan.log`). The
pre-Task-8 run in `docs/results/faults.md:45` got 5 resets and 5 `-ETIMEDOUT`. That fits stalls shorter than
~1 s no longer reaching reset.
Reproduce: a guest test that submits a 256×256×4096 job, sets `x-fault-stall true` once PROGRESS is non-zero,
and times the `-ETIMEDOUT`. Expect ~1000 ms, not ~500 ms.
Fix: take the baseline when the device actually starts the job (or snapshot PROGRESS only at the first timeout
and extend only if it moves after that). Or document a 2-period worst case and add the test above.

**I2. faults.md's results table is stale. It was measured before Task 8 changed the timeout handler.**
`docs/results/faults.md:36-46` (8037 ok, 5 `-ETIMEDOUT`, 5 resets, 41 lost IRQs; reset_waiting 501/513 ms) comes
from commit 2678b17. Commit 012a712 changed `mxcore_reset.c` (extensions) and added only a prose bullet to
faults.md; the table was not re-run. The author's current logs give 7853 ok, 1 `-ETIMEDOUT`, resets +1 (C/KASAN)
and 7894 ok, 1 `-ETIMEDOUT`, resets +1 (KCSAN). The cited logs `build/serial-kasan.log` / `build/serial-kcsan.log`
(`faults.md:37-38`) no longer exist, because `check-all.sh --clean` deletes `build/`.
Fix: re-run, update the table, and cite `out/serial-<run>.log`.

**I3. The stress test cannot fail on the claim "every fault recovered" / that the fault paths actually ran.**
`tests/guest/mxgemm_test.c:739-742` toggles stalls blind, and `:762-767` checks only quiescence, idle
registers and `ok > 0`. A run with zero resets and zero `-ETIMEDOUT` passes (the RTL run did exactly that). So
`README.md:20` "every fault recovered" means "nothing hung" for the RTL backend; no reset happened at all.
Fix: assert `resets > 0` and `etimedout > 0` when `stalls > 0` (and make some stalls longer than 2 periods), or
reword the claim.

**I4. `check-all.sh` (and every devbox step) only works from a checkout at exactly `~/Desktop/hw-portfolio/mxcore-accel`.**
`devbox/run.sh:7` mounts `dirname $PROJ` as `/work` and hard-codes `-w /work/mxcore-accel`.
`scripts/check-all.sh:35` hard-codes `rtl-lib=/work/mxcore-accel/...`, and `rtl-backend/build.sh` and
`scripts/h1-vectors.sh` need `../mxcore`. From a worktree at `build/review-wt` (the requested clean copy), `make rtl-test` fails:
`exec: "rtl-backend/build.sh": stat rtl-backend/build.sh: no such file or directory`. Docker also left a
root-owned `build/mxcore-accel/` behind (the reviewer removed it). The "rebuilds from scratch" claim in
`README.md:35` and STATUS.md therefore holds only for the author's own checkout.
Reproduce: `git worktree add build/wt HEAD && make -C build/wt rtl-test`.
Fix: mount `$PROJ` itself (plus `../mxcore` read-only if present) and use `-w` from `basename $PROJ`; derive
`RTL_DEV` from the same variable.

**I5. The headline guest numbers are not backed by any artifact that still exists.**
`README.md:19-20` and `docs/results/backends.md:27-36` (348.0 ms, 8,560.9 ms, 7,572 / 3,129 jobs) cite
`build/serial-c.log` / `build/serial-rtl.log` (`backends.md:23`), which `--clean` deleted. The author's latest logs
give 358.6 / 345.9 ms (C), 8,483 / 8,748 ms (RTL), and 7,853 / 3,087 stress jobs: the same order but different
numbers. Nothing in the repo regenerates the README numbers.
Fix: quote numbers from the `check-all` run that produced `out/serial-*.log`, or give ranges over N runs.

### Minor

- **M1.** `README.md:13` "C reference vs H1's RTL vectors": the vectors come from H1's Python reference model
  (`mxcore/vectors/README.md`, exact rationals), not from the RTL. That is the better oracle, but name it correctly.
- **M2.** `tests/guest/lib.sh:8`: `check_kmemleak` returns success silently when `/sys/kernel/debug/kmemleak` is not
  writable, so the leak checks can pass without running. (In the current logs they did run: "kmemleak clean" was
  printed.) Make it fail, or check for the "kmemleak clean" line in run-vm.
- **M3.** `scripts/run-vm.sh:57`: the splat grep misses `INFO: task ... blocked for more than` (hung task),
  `general protection fault` / `Oops:` without a `BUG:` line, and `UBSAN:`. Add them.
- **M4.** With `backend=c`, `test_gemm_*` and stress compare `mxdot_ref` (in QEMU) with expected values that
  `gen-gemm-case.py` computed with the same `mxdot_ref`. That tests the plumbing, not the arithmetic. The arithmetic
  is covered on the host and by the RTL guest run; say so in the docs.
- **M5.** The RTL is pinned at H1 `2c92d21`. H1's final `3e73790` changed `rtl/mx_dot.sv` (+83/−2, ARCH=0
  added). The ARCH=1 backend has not been checked against H1's final RTL.
- **M6.** `docs/plan.md:21,26,27,101,200` and a comment at `devbox/run.sh:7` contain `~/Desktop/hw-portfolio`
  paths (not absolute `/home/...` paths). Harmless, but they show the project's dependence on that location (see I4).
- **M7.** `lost irqs +42` with 39 IRQ drops (C stress) suggests the lost-IRQ path also fires for jobs that merely
  completed late. Worth a look; not a correctness failure.

### Hygiene (task 4)

- Commit messages (all 9 commits): no `Co-Authored-By` or "Generated with" trailers.
- Tracked tree (excluding build/out/third_party): no secrets or keys found (grep for key/secret/password/private-key
  /token patterns). No absolute `/home/...` paths and no user name or e-mail in committed files. Only `~/Desktop`
  references (M6).
- Large binaries: none. 66 tracked files, all text (sources, scripts, patches, a 14-line `.vec`).
- Recorded versions match what was used: QEMU base `3e0bcba1` = `v10.2.4^{commit}` with the two patches on top
  (`third_party/qemu` HEAD `2bf34bb`); guest kernel `7.3.6` (`kernel.release` and the serial log banner); devbox
  image id `sha256:faf7ee23...` matches `docs/versions.md`; Verilator 5.020 (the reviewer's rebuild printed it); gcc
  13.3.0-6ubuntu2~24.04.1 (serial banner). Not checked: that `patches/qemu/*.patch` are byte-identical to the
  commits in `third_party/qemu` (the patch-id comparison was not run).

### Plan tasks vs tests (task 3)

| Task | What the plan asks | Verdict |
|---|---|---|
| 3 | Hand cases + integer-only ref; vs H1 vectors | OK. `test_mxdot_ref.c` has the listed hand cases plus 6M random checks against a host-double oracle (`oracle_dot`, separate code). The H1 vectors carry expected values from H1's Python model. `mxdot_tool` compares each line with the file's expected value, not with the DUT. |
| 4 | qtests incl. single_gemm vs `mxdot_ref` | OK. `expected_c()` is computed in the test from guest-written A/B, not read back from the device. With RTL, `MXCORE_QTEST_BACKEND=rtl` really adds `backend=rtl` (0002 patch:433-443). `ids_and_defaults` asserts BACKEND==1 under RTL (0002 patch:479), so the RTL qtest run really uses the RTL device. |
| 5 | probe, splat detection | OK, apart from M3. |
| 6 | bit-exact GEMMs, bad sizes, close-queued, wait-timeout | OK. `test_bad` has 19 invalid cases and checks RING_TAIL/DONE_SEQ and C unchanged. M4 applies. |
| 7 | lost_irq, reset_while_waiting (≤2 s), kill_inflight, 60 s stress | lost_irq asserts `lost_irqs+1, resets+0`; reset_waiting asserts ≤2000 ms and one `-ETIMEDOUT`. The stress test cannot fail on fault recovery (I3), and the stalled-in-flight case is untested (I1). |
| 8 | RTL qtests, all H1 lines through RTL, guest suite with RTL | Host part reproduced (below). Guest/qtest part not reproduced (author's logs say PASS, 5/5). |

## Reproduction table

R = reproduced by the reviewer from a clean clone. NR = not reproduced (could not run). Logs = matches or
mismatches the author's latest logs only. X = contradicted.

| Claim (source) | Command | Result |
|---|---|---|
| `check-all.sh --clean` passes, ~10 min (README:35, STATUS.md) | `scripts/check-all.sh --clean` in `build/review-wt` | **NR**: the repo scripts were not run in this review. From a worktree it **would fail** (I4; shown with `make rtl-test`). Author's log mtimes: 12:36→12:46, ~10 min. |
| C ref vs host-double oracle: 6,000,036 checks, 0 failures (README:14) | `make host-test` (clean clone) | **R**: `PASS: 6000036 checks, 0 failures`; sample.vec 7/7 |
| C ref vs H1 vectors 101,276/101,276 (README:13, backends:16) | `make rtl-test` (compares `mxdot_ref` with each line's expected value as well) | **R**: 101,283 lines = 101,276 H1 (`directed.vec`, `random_s1.vec` at 2c92d21) + 7 sample, 0 mismatches. Author's `ref-vs-h1.log`: 101276/0. |
| RTL backend 101,283/101,283, one-at-a-time and streamed (README:15) | `make rtl-test` (fresh Verilator build, H1 2c92d21, ARCH=1) | **R**: `checked 101283 mismatches 0`, 405,185 cycles |
| Host RTL 903 ns streamed / 1,692 ns isolated (backends:33) | same | **R (approx.)**: 944 ns / 1,744 ns (author's check run: 945 / 1,775). About 5% off; the number is host-dependent. |
| qtests 6/6 C, 5/5 RTL (README:16) | `scripts/run-qtests.sh` | **NR**. Logs: 6/6 and 5/5 ok. |
| Guest 11/11 KASAN C and RTL, 11/11 KCSAN, no splats (README:17-18) | `scripts/run-vm.sh` ×3 | **NR**. Logs: 11 `MXCORE-RUN ... ok` in each serial log, `MXCORE-TEST: PASS`, run-vm PASS. |
| 256³-ish GEMM 348 ms C / 8.6 s RTL, 25× (README:19, backends:28-29) | `mxgemm_test max` in guest | **NR**. Logs: 358.6 / 345.9 ms C (KASAN), 366.7 / 341.3 ms (KCSAN); 8,483 / 8,748 ms RTL. Ratio ~24–25×. The cited logs are gone (I5). |
| 4×4×64: 0.4 ms both (backends:27) | `mxgemm_test small` | **NR**. Logs: 0.4 ms C and RTL (KASAN); 2.0 ms on KCSAN. |
| Stress 7,572 ok C / 3,129 RTL, every fault recovered (README:20, backends:36) | `mxgemm_test stress 60` | **NR**. Logs: 7,853 C / 3,087 RTL. "Every fault recovered" cannot fail (I3); the RTL run had 0 resets. |
| Hang: guilty `-ETIMEDOUT` ~500 ms, innocent replayed ~15 ms later (README:21) | `test_reset_while_waiting` | **NR**. Logs: 509/521 ms (C KASAN), 505/516 (RTL), 507/515 (KCSAN). True only when the stall comes before the job starts. **X** for a job stalled in flight (I1). |
| faults.md table: 8037 ok, 5 ETIMEDOUT, 5 resets, 41 lost IRQs; KCSAN 7814 / 6 resets (faults:45) | stress, KASAN and KCSAN | **X vs current logs**: 7853 / 1 / +1 / +42 and 7894 / 1 / +1 / +40. Measured before Task 8 (I2). |
| lost_irq recovered at 503 ms, no reset (faults:42) | `test_lost_irq` | **NR**. Logs: 503 / 502 / 506 ms, asserted `resets` unchanged. |
| kill_inflight: 8 jobs on ring, bystander ok, kmemleak clean (faults:44) | `test_kill_inflight` | **NR**. Logs match. |
| KCSAN: no races in our code (README:18, faults:52-55) | KCSAN run | **NR**. Log: no `BUG: KCSAN` reports at all. |
| Max RTL GEMM finished without reset via extensions (backends:48) | RTL guest run | **NR / not checkable**: the `extensions` counter is printed only at probe (0); no end-of-run dump. |
| Versions (docs/versions.md) | `git -C third_party/qemu`, `kernel.release`, `docker image inspect`, rebuild output | **R** (see Hygiene) |

Reviewer's scratch files (git-ignored): `build/review-root/` (clean clones of H3 and H1, fresh build),
`build/review-logs/`.
