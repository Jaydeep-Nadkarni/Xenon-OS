# XENON OS — Roadmap and milestone status

| Milestone | Status |
|---|---|
| **V0.1 Bootable Foundation** | **Complete (2026-12-02).** Verified in QEMU, BIOS and UEFI |
| **V0.2 CPU and Interrupts** | **Complete (2026-12-03).** Verified in QEMU, BIOS and UEFI |
| V0.3 Memory Management | Next |
| V0.4 Scheduling | Planned |
| V0.5 Drivers and Storage | Planned |
| V0.6 Userspace | Planned |
| V0.7 Desktop Foundation | Planned |
| V0.8 Optimization | Planned |

## V0.1 — Bootable Foundation (complete)

| Item | Status | Verified by |
|---|---|---|
| Limine integration (v12.11.3, base revision 6) | Done | Integration tests: BIOS and UEFI boots |
| Kernel entry | Done | Boot log; `info` reports kernel phys/virt base |
| Serial logging (COM1) | Done | All integration tests read serial |
| Framebuffer initialization | Done | QMP screendump pixel checks |
| Kernel initialization sequence | Done | Ordered boot-log check |
| Panic handling | Done | `panic` command: serial + screen + halt checks |
| Basic startup interface (splash + log) | Done | Screendump |
| Kernel shell: `help` `clear` `info` `version` `meminfo` `reboot` | Done | Each command tested over serial; PS/2 keyboard tested via QMP |
| Reproducible build and QEMU execution | Done | Pinned and verified toolchain and Limine; clean rebuild passes all tests |
| Debug and release builds | Done | Both pass the full integration suite |
| Baseline measurements | Done | [benchmarks.md](benchmarks.md) |

## V0.2 — CPU and Interrupts (complete)

| Item | Status | Verified by |
|---|---|---|
| GDT and TSS (IST stacks for #DF, NMI, #MC) | Done | Boot log; `fault df` is reported from the IST stack with the corrupted RSP shown |
| IDT, all 256 vectors | Done | Boot log; unexpected vectors panic by design |
| CPU exceptions with register dump | Done | `fault de/ud/gp/pf/df` each panic with name, error code, full dump, screen banner, halt; `fault bp` resumes |
| ACPI table discovery + MADT parser | Done | Unit tests (RSDT and XSDT paths, checksum/length errors, malformed entries); boot log on BIOS and UEFI |
| Legacy PIC remapped and masked | Done | Boot log; no unexpected vectors in any test |
| Local APIC (xAPIC) | Done | Boot log; `irqinfo` shows 0 LAPIC errors |
| I/O APIC routing with ISA overrides | Done | IRQ 1 and IRQ 4 delivered; counts in `irqinfo` |
| LAPIC timer calibrated against the TSC | Done | Tick rate is 0.99–1.00 of the TSC (integration test, about 4 s window) |
| IRQ-driven keyboard and serial input | Done | Shell fully usable over serial and PS/2 (QMP), BIOS and UEFI |
| HLT idle | Done | Idle host CPU 2–3 % of a core, against 100 % in V0.1 |
| Measurements | Done | [benchmarks.md](benchmarks.md): init time, idle CPU, INT and EOI cost, timer accuracy |

**Deferred, with reasons:**

- **TSC-deadline timer mode.** It suits a tickless scheduler, so it is a V0.4
  decision.
- **x2APIC.** The EOI cost measured here makes it the first optimisation
  candidate; it is to be benchmarked.
- **Hardware interrupt latency** (device → handler). Not measured yet; it
  needs a timestamped reference.

## V0.3 — Memory Management (next)

Recommended order:

1. **Physical memory manager.** Build it from the validated memory map:
   - a bitmap or free-list frame allocator over usable memory;
   - bootloader-reclaimable memory reclaimed once nothing references it (the
     Limine page tables and stack are in there);
   - unit tests for the allocator logic.
2. **Virtual memory manager.**
   - Kernel-owned page tables (PML4 or LA57), built from scratch, with the
     kernel image mapped W^X and an HHDM of all RAM.
   - Fold the V0.2 physical-mapping window (`physmap_map`) into the VMM,
     with the same interface and caching rules.
   - #PF handling stays fatal, but reports which mapping, if any, covers
     the address.
3. **Kernel heap.** Page-granular first, with explicit failure reporting.
4. **Slab allocator** for fixed-size kernel objects.
5. **Measurements:** allocation latency and throughput, memory overhead and
   fragmentation, recorded in benchmarks.md.
