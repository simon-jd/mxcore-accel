# mxcore-accel QEMU device

The source is `patches/qemu/` (applied to QEMU v10.2.4 by `scripts/build-qemu.sh`). The files are
`hw/misc/mxcore_accel.c`, `hw/misc/mxcore_accel_backend.h` and `hw/misc/mxdot_ref.{c,h}` (copied from
`qemu-device/`), plus `tests/qtest/mxcore-accel-test.c`. The register map, descriptor size and limits are in
`include/hw/misc/mxcore_accel_regs.h`, which both the device and the qtest include. Kconfig `MXCORE_ACCEL` defaults to
y when `PCI_DEVICES` is set.

```
-device mxcore-accel[,backend=c|rtl][,rtl-lib=PATH]
```

- `backend=c` (default) is the C reference `mxdot_ref`, computed inline.
- `backend=rtl` loads the RTL backend library: `rtl-lib`, else `$MXCORE_RTL_LIB`. The library is
  `build/rtl-backend/libmxdot_rtl.so`, made by `rtl-backend/build.sh`; it wraps H1's `mx_dot`, Verilated. Realize
  fails if the library is missing or its ABI (`mxdot_rtl_abi()`) is not `MXDOT_RTL_ABI`.

## PCI identity

| Field | Value |
|---|---|
| Vendor / device | `0x1234` / `0x11f7` |
| Revision | 1 |
| Class | `0x0b40` (processor, co-processor) |
| Type | PCI Express endpoint (`pcie_endpoint_cap_init` at 0x80 when on a PCIe bus). On the q35 root bus, where every test puts it, QEMU makes it a Root Complex Integrated Endpoint; behind a root port it is a plain endpoint |
| BAR0 | 4 KiB MMIO registers (below) |
| BAR2 | MSI-X table + PBA, 1 vector; no INTx |

I checked that ID `0x1234:0x11f7` is free in QEMU v10.2.4. `PCI_VENDOR_ID_QEMU` (0x1234, `include/hw/pci/pci.h`)
defines `PCI_DEVICE_ID_QEMU_VGA` 0x1111 (`vga-pci`, `bochs-display`) and `PCI_DEVICE_ID_QEMU_IPMI` 0x1112 (the PCI
IPMI BT and KCS devices). The only other device under that vendor in `hw/` is `edu` (0x11e8). The only other `0x11f7`
in the tree is a USB vendor ID in a pl2303 quirk table. This is a model, not a product, so the ID is not registered
with anyone. The device has no FLR or power-management capability.

## Device interface (BAR0, 4 KiB, little endian)

| Offset | Name | Access | Meaning |
|---|---|---|---|
| 0x000 | ID | RO | `0x4D584331` ("MXC1") |
| 0x004 | VERSION | RO | `0x00010000` |
| 0x008 | CTRL | RW | bit0 ENABLE; bit1 RESET (write 1: drop queued work, clear ring state, self-clears) |
| 0x00C | STATUS | RO | bit0 BUSY; bit1 ERROR |
| 0x010 | IRQ_STATUS | RW1C | bit0 DONE; bit1 ERROR |
| 0x014 | IRQ_MASK | RW | same bits; 1 = enabled |
| 0x018/0x01C | RING_BASE_LO/HI | RW | guest-physical base of the descriptor ring (64-byte aligned) |
| 0x020 | RING_SIZE | RW | entries, power of two, 2..256 |
| 0x024 | RING_TAIL | RW | doorbell: index after the last valid descriptor |
| 0x028 | RING_HEAD | RO | index of the next descriptor the device will read |
| 0x02C | COMPLETED_SEQ_LO | RO | `seq` of the last finished descriptor (low 32 bits) |
| 0x030 | COMPLETED_SEQ_HI | RO | high 32 bits |
| 0x034 | ERROR_CODE | RO | 0 none; 1 bad size; 2 DMA fault; 3 reserved; 4 ring misconfigured; 5 backend failure |
| 0x038 | BACKEND | RO | 0 C reference; 1 RTL |
| 0x03C | PROGRESS | RO | free-running count (mod 2^32) of block dot products computed; kept by CTRL.RESET, zeroed by device reset (see below) |

Descriptor (64 bytes): `u64 a_addr, u64 b_addr, u64 c_addr, u32 m, u32 n, u32 k, u32 flags, u64 seq, u8 rsvd[16]`.
- A: M rows × (K/32) blocks; B: N columns × (K/32) blocks; each block is a 32-byte slot (16 bytes of elements in the
  contract's C layout, 1 byte scale, 15 bytes zero). C: row-major M × N binary32 bit patterns, each stored as a
  little-endian 32-bit word.
- C[i][j] = FP32 sum over the K/32 block results of row i of A and column j of B, added in increasing block order with
  binary32 round-to-nearest-even after each addition (`fp32_add_rne`), starting from +0.0. Because the sum starts
  from +0.0, C is never -0.0, even when every block result is -0.0. Every NaN in C is `0x7FC00000`, whether it
  comes from a block result (a scale of 0xFF) or from the sum (a NaN operand, or +Inf + -Inf).
- Limits: 1 ≤ M, N ≤ 256; 32 ≤ K ≤ 4096, K % 32 == 0. Violations → ERROR_CODE 1, IRQ ERROR, no writes to C.
- One MSI-X vector; DONE raised per descriptor completed while IRQ_MASK.DONE is set.
- Fault hooks (QOM properties, set with `qom-set` over QMP, for tests only): `x-fault-delay-ms` (delay each
  completion), `x-fault-drop-irq` (complete without raising the interrupt), `x-fault-stall` (stop processing until
  cleared; a reset leaves it set), `x-fault-error` (the next descriptor that starts fails with a chosen error code; one-shot).

## Behaviour details (decisions made in the model)

- **Access size.** Every register is 32 bits wide, and only aligned 4-byte accesses are valid. Reads of unknown
  offsets return 0, and writes to RO or unknown offsets are ignored. Both are logged under `-d guest_errors`.
- **Layout.** A block (i, q) is at `a_addr + (i·K/32 + q)·32`, and B block (j, q) is at `b_addr + (j·K/32 + q)·32`.
  The scale is byte 16 of the slot. Bytes 17..31 and `flags` are ignored.
- **Scheduling.** A write to CTRL or RING_TAIL, or clearing `x-fault-stall`, schedules a bottom half. The BH
  starts the descriptor at HEAD only when all of these hold: ENABLE is set, the device is not halted on an error,
  nothing is in flight, the stall hook is off, and HEAD ≠ TAIL. One descriptor is in flight at a time.
- **Start.** If `x-fault-error` is non-zero, this start fails with that code and the hook clears itself, before
  the checks below and before any DMA. Otherwise the device first checks the ring: RING_SIZE must be a power of
  two in 2..256, RING_BASE must be 64-byte aligned, RING_BASE + RING_SIZE·64 must not wrap past 2^64, and both
  TAIL and HEAD must be less than RING_SIZE. HEAD can be past the end when RING_SIZE was shrunk without CTRL.RESET.
  If any check fails, it reports error 4, so the device never fetches a descriptor from outside the ring. It then
  DMA-reads the descriptor and checks M/N/K (error 1). Next it DMA-reads all of A and B; any failed read or
  address overflow, including one in
  the C range, gives error 2. Finally it computes C into a host buffer with the backend. C is not written yet.
- **RTL backend thread.** With `backend=rtl` the compute runs on a worker thread ("mxcore-rtl"), off the BQL:
  the Verilated model costs about 0.9 µs per block, so a 256×256×4096 GEMM (8.4M blocks) takes seconds of
  real time and must not freeze the guest's MMIO. The thread hands the result back through a bottom half.
  A generation counter, bumped by CTRL.RESET and device reset, discards results of cancelled work; the
  thread also stops early once its work is stale. If the model stops making progress
  (`mxdot_rtl_dot_n` returns -1), the device reports error 5. PROGRESS advances while the thread computes,
  which lets the driver tell slow from hung.
- **Timing.** Completion fires on `QEMU_CLOCK_VIRTUAL` after `1 µs + M·N·(K/32)·2 ns + x-fault-delay-ms`. A
  256×256×4096 GEMM therefore takes about 17 ms of virtual time, and the guest always sees completion as
  asynchronous. With the RTL backend, completion comes at the later of that time and the moment the worker
  thread finishes.
- **Completion.** When the modelled time has elapsed, the timer schedules a completion bottom half, which runs at
  the same virtual time. The BH DMA-writes C; a failed write gives error 2. It then advances HEAD modulo
  RING_SIZE, sets COMPLETED_SEQ to the descriptor's `seq`, sets IRQ_STATUS.DONE, and fires MSI-X vector 0 if
  IRQ_MASK.DONE is set and `x-fault-drop-irq` is off. After that it schedules the BH for the next descriptor.
- **DMA into the device's own BARs.** The device does all its DMA (descriptor, A, B, C) from bottom halves
  created with `qemu_bh_new_guarded`, so QEMU's memory re-entrancy guard is engaged. If an address falls in the
  device's own BAR0 or BAR2, the memory core refuses the access (QEMU prints a "Blocked re-entrant IO on
  MemoryRegion" warning, once per process), and the device reports error 2. A C range that points at CTRL
  therefore cannot reset the device. The completion BH takes ownership of the C buffer before the write. If the
  write reaches anything that resets the device, the BH leaves HEAD, COMPLETED_SEQ and IRQ_STATUS as the reset
  set them.
- **Errors.** On an error the device drops the in-flight work, sets ERROR_CODE, STATUS.ERROR and IRQ_STATUS.ERROR
  (with an MSI-X if IRQ_MASK.ERROR is set), and halts. HEAD stays on the failing descriptor and COMPLETED_SEQ does
  not move. Errors 1, 4 and 5, and error 2 from the descriptor, A or B reads or from a C range that overflows, come
  before the C write, so C is untouched. A failed C write is different: QEMU's DMA write goes on past the failing
  part, so any part of the C range that is guest RAM is written, and only the rest (unassigned addresses, the
  device's own BARs) is not. Only CTRL.RESET or a device reset clears the error.
- **Interrupts.** Setting IRQ_STATUS bits always works, whatever the mask. If a write to IRQ_MASK enables a bit
  that is already pending, the device sends an MSI-X at once, so no interrupt is lost when the driver unmasks.
- **STATUS.BUSY** reads 1 while a descriptor is in flight, or while the device is enabled, not in error, and
  HEAD ≠ TAIL.
- **`x-fault-stall`.** While set, no new descriptor starts. A descriptor already in flight finishes computing,
  but its completion (the C write, HEAD, SEQ and IRQ) is held. Clearing the hook releases a held completion at
  once (it schedules the completion BH; the virtual clock does not have to move), or else restarts processing.
- **`x-fault-error`.** Test-only uint32, default 0 (off). A non-zero value must be an error code the device
  already reports (1 bad size, 2 DMA fault, 4 ring misconfigured, 5 backend failure); `qom-set` rejects any
  other value, including the reserved code 3. The next descriptor the device starts after the property is set
  fails with ERROR_CODE equal to that value, exactly as a real failure of that descriptor would: STATUS.ERROR
  and IRQ ERROR are set, C is not written, COMPLETED_SEQ is not advanced, HEAD stays on that descriptor, and
  processing stops until CTRL.RESET. The hook runs in the main-loop bottom half when the descriptor starts,
  before any DMA and before the job is handed to a backend. It does not run on the RTL worker thread or in the
  completion bottom half. If `x-fault-stall` is set, no descriptor starts until the stall is released, and the
  descriptor the hook fails is the first one started after that. The hook is one-shot: once it has fired the
  property reads back 0. CTRL.RESET and a device reset do not disarm a hook that is armed but has not fired.
- **CTRL.RESET** cancels in-flight work, including a held completion, so C is never written. It clears HEAD,
  TAIL, ERROR_CODE, STATUS.ERROR and IRQ_STATUS. It keeps RING_BASE, RING_SIZE, IRQ_MASK, COMPLETED_SEQ and the
  ENABLE bit written in the same access. RESET reads back as 0.
- **Device reset** (a system reset; the device has no FLR) sets every register back to its power-on value:
  everything is 0 except ID, VERSION and BACKEND. The fault hooks are not register state, and reset leaves them
  alone, including an `x-fault-error` value that is armed but has not fired. With `backend=rtl`, a computation
  cancelled by a reset stops only at the end of the C row it is on. So
  PROGRESS can still grow by up to N·K/32 blocks after a device reset (or a CTRL.RESET).
- **Migration** is not supported; the vmstate is marked unmigratable.

## Tests

`scripts/run-qtests.sh` runs `tests/qtest/mxcore-accel-test` in the devbox. With
`MXCORE_QTEST_BACKEND=rtl` it uses the RTL backend: `wait_until` then also waits up to 10 s in real time, and
`fault_hooks` is skipped because it relies on exact virtual-clock timing. It has thirteen cases (twelve with the RTL
backend):

- `ids_and_defaults`
- `single_gemm`
- `ring_wraparound`
- `bad_descriptor`, which covers every size limit, a DMA fault and a bad RING_SIZE
- `reset_clears`, which resets queued work held by `x-fault-stall` before it starts
- `self_dma`: C points at the device's own CTRL register with a C word that has CTRL.RESET set; expects error 2,
  CTRL unchanged and no completion
- `ring_shrunk`: RING_SIZE shrunk from 8 to 4 while HEAD is 5; expects error 4 and no fetch from slot 5
- `ring_checks`: a ring that wraps past 2^64, a misaligned base, TAIL ≥ RING_SIZE and RING_SIZE > 256 each give
  error 4
- `reset_inflight`: CTRL.RESET while the completion timer is pending and while a computed completion is held by
  `x-fault-stall`; C is never written and COMPLETED_SEQ does not move; COMPLETED_SEQ survives CTRL.RESET after a
  completion
- `stall_release`: clearing `x-fault-stall` completes a held descriptor without the virtual clock moving
- `irq_unmask_pending`: unmasking a pending DONE or ERROR sends the MSI-X at once
- `fault_hooks`, which covers the delay, drop-irq and stall hooks plus a masked interrupt
- `fault_error`, on both backends: an undefined code is rejected, and CTRL.RESET leaves an armed hook armed.
  With `x-fault-stall` set, two queued descriptors do not start and the hook stays armed. After the stall is
  released the first fails with error 5 and IRQ ERROR, COMPLETED_SEQ does not advance, C is untouched and the
  property reads 0. After CTRL.RESET and re-ringing, both descriptors complete bit-exact

Expected C values come from `mxdot_ref` + `fp32_add_rne`.
