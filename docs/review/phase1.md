# Phase 1 review: QEMU device + DRM accel driver, end to end

**State (2026-11-24):** A guest process allocates buffers on `/dev/accel/accel0`, submits MXFP4 GEMMs, waits for
them and gets bit-exact results from a QEMU PCIe device whose arithmetic is the C `mx_dot` reference. The
reference matches 101,276 of 101,276 of H1's RTL vectors. All tests run under a KASAN + lockdep + kmemleak kernel
with no reports.

## Design

- **Device** (`patches/qemu/`, `docs/device.md`):
  - A PCIe endpoint `1234:11f7`. BAR0 holds the registers and BAR2 the MSI-X table (1 vector).
  - The guest posts 64-byte descriptors in a ring of up to 256 entries and rings a TAIL doorbell.
  - A bottom half fetches the descriptor at HEAD, validates it, and DMA-reads all of A and B.
  - It computes C with a swappable `MxBackend` (C reference today, RTL in Task 8). It sums K blocks in order with
    binary32 RNE.
  - It writes C and raises DONE once a modelled cost has elapsed on the virtual clock: 1 µs plus 2 ns per block
    dot product. The guest therefore always sees real asynchrony.
  - Any validation or DMA failure sets ERROR_CODE, raises IRQ ERROR and halts the device until CTRL.RESET; C is
    never written.
  - Test-only QOM hooks (`x-fault-delay-ms`, `x-fault-drop-irq`, `x-fault-stall`) can be set at runtime.
- **Driver** (`driver/`, uapi `include/uapi/drm/mxcore_accel.h`):
  - A `DRIVER_GEM | DRIVER_COMPUTE_ACCEL` driver with four ioctls: BO_CREATE, BO_MMAP_OFFSET, SUBMIT and WAIT.
  - **SUBMIT** checks every size, alignment and bounds rule before touching the device. It looks up the three
    BOs and keeps a reference on each in a job. Under `submit_lock` it writes the descriptor and the doorbell.
  - **Jobs:** each job is a `dma_fence` whose refcount is the job's lifetime, with `seqno` equal to the device seq.
  - **IRQ:** the threaded handler acks IRQ_STATUS, reads COMPLETED_SEQ (hi/lo/hi), and retires every job up to it
    in order. Retiring signals the fence and drops the BO references.
  - **WAIT** looks up the fence in a per-file xarray keyed by seq. Fences of successful jobs are pruned on the
    next submit.
  - **Errors:** a device error fails all in-flight jobs with `-EIO` and re-arms the ring.
  - **Unbind:** `drm_dev_unplug`, then all jobs are cancelled with `-ENODEV`.

## Ours vs reused

| Ours | Reused |
|---|---|
| Device model, register map, descriptor format, timing model, fault hooks | QEMU PCI/PCIe device model, `pci_dma_read/write`, MSI-X (`msix_init_exclusive_bar`), BH, virtual-clock timers, QOM properties, qtest/libqos |
| `mxdot_ref` / `fp32_add_rne` (integer-only, contract-exact) | — |
| Driver: validation, job lifetime, ring, completion path, WAIT semantics, debugfs | DRM accel core (`DRIVER_COMPUTE_ACCEL`, `/dev/accel`), GEM DMA helpers (allocation, mmap), `dma_fence`, devres/pcim |
| Guest test harness: busybox initramfs, serial verdicts, splat grep, ttyS1↔QMP control channel (`scripts/qmp.py`) | KASAN, lockdep, kmemleak, KVM |

## Numbers

| What | Result |
|---|---|
| `mxdot_ref` vs H1 vectors | 101,276 / 101,276 identical (H1 `9cff670`) |
| `mxdot_ref` vs host-double oracle | 6,000,036 checks, 0 failures |
| QEMU qtests | 6 / 6 (ids, single GEMM, ring wrap, bad descriptors incl. DMA fault, reset, fault hooks) |
| Guest tests (KASAN+lockdep+kmemleak) | 7 / 7: probe/unload/reload, 4×4×64 and 256×256×4096 bit-exact, 4 procs × 16 queued jobs, 19 invalid submits → errno with no device activity, BO handles closed while queued, WAIT timeout on a stalled device |
| Whole guest run | about 8.5 s from boot to poweroff, 6 s of which is the kmemleak age wait |
| Size | driver 785 lines, device 490, qtest 461, guest test 416 |

## Open questions / known limits

- Errored fences stay in the per-file xarray until the file is closed, so WAIT can still report `-EIO` for them.
  A long-lived process that hits many device errors grows that table.
- WAIT on a seq this file never owned, if it is ≤ the device's last seq, reports 0. Per-file ownership tracking
  would make that `-EINVAL`.
- A process blocked on a full ring (255 jobs) waits interruptibly with no fairness between files. Task 7 replaces
  the hand-rolled queue with `drm_sched`, which gives job timeouts, hang recovery, crash cleanup and fair entities.
- There is no IOMMU in the VM, so DMA addresses are guest-physical. Bounds are enforced by the driver; the device
  itself trusts descriptors.
