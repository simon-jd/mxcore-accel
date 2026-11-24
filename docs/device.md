# mxcore-accel QEMU device

The source is `patches/qemu/` (applied to QEMU v10.2.4 by `scripts/build-qemu.sh`). The files are
`hw/misc/mxcore_accel.c`, `hw/misc/mxcore_accel_backend.h` and `hw/misc/mxdot_ref.{c,h}` (copied from
`qemu-device/`), plus `tests/qtest/mxcore-accel-test.c`. Kconfig `MXCORE_ACCEL` defaults to y when `PCI_DEVICES` is set.

```
-device mxcore-accel[,backend=c|rtl]      # backend=rtl arrives in Task 8; today it is a realize error
```

## PCI identity

| Field | Value |
|---|---|
| Vendor / device | `0x1234` / `0x11f7` |
| Revision | 1 |
| Class | `0x0b40` (processor, co-processor) |
| Type | PCI Express endpoint (`pcie_endpoint_cap_init` at 0x80 when on a PCIe bus; q35 root bus is fine) |
| BAR0 | 4 KiB MMIO registers (below) |
| BAR2 | MSI-X table + PBA, 1 vector; no INTx |

I checked that ID `0x1234:0x11f7` is free in QEMU v10.2.4. `PCI_VENDOR_ID_QEMU` (0x1234, `include/hw/pci/pci.h`)
defines only `PCI_DEVICE_ID_QEMU_VGA` 0x1111. Across `hw/`, the only device ID in the 0x11xx range under that vendor
is `edu` (0x11e8). The only other `0x11f7` in the tree is a USB vendor ID in a pl2303 quirk table. This is a model,
not a product, so the ID is not registered with anyone.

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
| 0x034 | ERROR_CODE | RO | 0 none; 1 bad size; 2 DMA fault; 3 reserved; 4 ring misconfigured |
| 0x038 | BACKEND | RO | 0 C reference; 1 RTL |

Descriptor (64 bytes): `u64 a_addr, u64 b_addr, u64 c_addr, u32 m, u32 n, u32 k, u32 flags, u64 seq, u8 rsvd[16]`.
- A: M rows × (K/32) blocks; B: N columns × (K/32) blocks; each block is a 32-byte slot (16 bytes of elements in the
  contract's C layout, 1 byte scale, 15 bytes zero). C: row-major M × N `float` bit patterns.
- C[i][j] = FP32 sum over the K/32 block results of row i of A and column j of B, added in increasing block order with
  binary32 round-to-nearest-even after each addition (starting from +0.0).
- Limits: 1 ≤ M, N ≤ 256; 32 ≤ K ≤ 4096, K % 32 == 0. Violations → ERROR_CODE 1, IRQ ERROR, no writes to C.
- One MSI-X vector; DONE raised per descriptor completed while IRQ_MASK.DONE is set.
- Fault hooks (QOM properties, set with `qom-set` over QMP, for tests only): `x-fault-delay-ms` (delay each
  completion), `x-fault-drop-irq` (complete without raising the interrupt), `x-fault-stall` (stop processing until
  cleared or reset).

## Behaviour details (decisions made in the model)

- **Access size.** Every register is 32 bits wide, and only aligned 4-byte accesses are valid. Reads of unknown
  offsets return 0, and writes to RO or unknown offsets are ignored. Both are logged under `-d guest_errors`.
- **Layout.** A block (i, q) is at `a_addr + (i·K/32 + q)·32`, and B block (j, q) is at `b_addr + (j·K/32 + q)·32`.
  The scale is byte 16 of the slot. Bytes 17..31 and `flags` are ignored.
- **Scheduling.** A write to CTRL or RING_TAIL, or clearing `x-fault-stall`, schedules a bottom half. The BH
  starts the descriptor at HEAD only when all of these hold: ENABLE is set, the device is not halted on an error,
  nothing is in flight, the stall hook is off, and HEAD ≠ TAIL. One descriptor is in flight at a time.
- **Start.** The device first checks the ring: RING_SIZE must be a power of two in 2..256, RING_BASE must be
  64-byte aligned, and TAIL must be less than RING_SIZE. If any check fails, it reports error 4. It then
  DMA-reads the descriptor and checks M/N/K (error 1). Next it DMA-reads all of A and B; any failed read or
  address overflow, including one in the C range, gives error 2. Finally it computes C into a host buffer with
  the backend. C is not written yet.
- **Timing.** Completion fires on `QEMU_CLOCK_VIRTUAL` after `1 µs + M·N·(K/32)·2 ns + x-fault-delay-ms`. A
  256×256×4096 GEMM therefore takes about 17 ms of virtual time, and the guest always sees completion as
  asynchronous.
- **Completion.** The device DMA-writes C; a failed write gives error 2. It then advances HEAD modulo RING_SIZE,
  sets COMPLETED_SEQ to the descriptor's `seq`, sets IRQ_STATUS.DONE, and fires MSI-X vector 0 if IRQ_MASK.DONE
  is set and `x-fault-drop-irq` is off. After that it schedules the BH for the next descriptor.
- **Errors.** On an error the device drops the in-flight work, sets ERROR_CODE, STATUS.ERROR and IRQ_STATUS.ERROR
  (with an MSI-X if IRQ_MASK.ERROR is set), and halts. HEAD stays on the failing descriptor and C is not written.
  Only CTRL.RESET or a device reset clears the error.
- **Interrupts.** Setting IRQ_STATUS bits always works, whatever the mask. If a write to IRQ_MASK enables a bit
  that is already pending, the device sends an MSI-X at once, so no interrupt is lost when the driver unmasks.
- **STATUS.BUSY** reads 1 while a descriptor is in flight, or while the device is enabled, not in error, and
  HEAD ≠ TAIL.
- **`x-fault-stall`.** While set, no new descriptor starts. A descriptor already in flight finishes computing,
  but its completion (the C write, HEAD, SEQ and IRQ) is held. Clearing the hook releases a held completion at
  once, or else restarts processing.
- **CTRL.RESET** cancels in-flight work, including a held completion, so C is never written. It clears HEAD,
  TAIL, ERROR_CODE, STATUS.ERROR and IRQ_STATUS. It keeps RING_BASE, RING_SIZE, IRQ_MASK, COMPLETED_SEQ and the
  ENABLE bit written in the same access. RESET reads back as 0.
- **Device reset** (system reset or FLR) sets every register back to its power-on value: everything is 0 except
  ID, VERSION and BACKEND. The fault hooks are not register state, and reset leaves them alone.
- **Migration** is not supported; the vmstate is marked unmigratable.

## Tests

`scripts/run-qtests.sh` runs `tests/qtest/mxcore-accel-test` in the devbox. It has six cases:

- `ids_and_defaults`
- `single_gemm`
- `ring_wraparound`
- `bad_descriptor`, which covers every size limit, a DMA fault and a bad RING_SIZE
- `reset_clears`
- `fault_hooks`, which covers the delay, drop-irq and stall hooks plus a masked interrupt

Expected C values come from `mxdot_ref` + `fp32_add_rne`.
