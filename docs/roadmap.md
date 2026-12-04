# XENON OS — Roadmap and milestone status

| Milestone | Status |
|---|---|
| **V0.1 Bootable Foundation** | **Complete (2026-12-02).** Verified in QEMU, BIOS and UEFI |
| **V0.2 CPU and Interrupts** | **Complete (2026-12-03).** Verified in QEMU, BIOS and UEFI |
| **V0.3 Memory Management** | **Complete (2026-12-04).** Verified in QEMU, BIOS and UEFI |
| V0.4 Scheduling | Next |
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

## V0.3 — Memory Management (complete)

| Item | Status | Verified by |
|---|---|---|
| Physical memory manager (bitmap, hint, aligned runs) | Done | Unit tests (differential, exhaustion, double free, overlapping maps); `memtest` on BIOS and UEFI maps |
| Bootloader memory reclaimed | Done | Boot log; frames counted in `meminfo`; debug builds poison it and still pass every test |
| Kernel-owned page tables (4/5-level), CR3 switch | Done | Boot log; every test boots on them; unit tests for the page-table code |
| Direct map with 2 MiB pages, framebuffer WC, PAT programmed | Done | `meminfo`; framebuffer screendump checks |
| Kernel image W^X, NX data | Done | `fault wp` (write to `.rodata`) and `fault nx` (jump into `.data`) fault, and the report names the section |
| Physical-mapping window folded into the VMM | Done | ACPI and APIC bring-up through `physmap_map`; `memtest` read-only alias check |
| #PF / #DF report the region and mapping of the address | Done | `fault pf`, `wp`, `nx`, `so` integration checks |
| Guarded kernel stack | Done | `fault so` overflows into the guard page and #DF names it |
| Page allocation API, kernel virtual area (`vmm_alloc`) | Done | `memtest` (zeroed, RW NX, guard page, no leak) |
| Kernel heap (`kmalloc`, page-backed above 1 KiB) | Done | Unit tests; `memtest` 768 mixed sizes with content checks |
| Slab allocator (`kmem_cache`) | Done | Unit tests (reuse, release, fault detection); `memtest` custom cache |
| Measurements | Done | [benchmarks.md](benchmarks.md): allocation latency, overhead, init cost |

**Deferred, with reasons:**

- **Locking, per-CPU caches and interrupt-safe allocation.** These need the
  V0.4 scheduler and SMP to be meaningful and testable.
- **Multi-page slabs for the 512 and 1024-byte classes.** They need an
  off-page slab lookup. Build them when measurements show those classes
  matter.
- **Global kernel mappings and 1 GiB direct-map pages.** These help once
  several address spaces exist (V0.6) or with much more RAM.
- **Recoverable page faults** (demand paging, copy-on-write). These need
  user address spaces (V0.6).

## V0.4 — Scheduling (next)

Recommended order:

1. **Threads.** A thread structure with a `vmm_alloc` stack (guard page
   included), a context-switch routine in `arch/`, and a run queue.
   Grow the VMM's area table or replace it for many stacks.
2. **Preemption.** Driven by the LAPIC timer. Decide between periodic and
   TSC-deadline mode and measure context-switch latency.
3. **Synchronisation:** spinlocks with interrupt masking, then sleeping
   locks. Make the frame allocator, VMM and slab allocator safe under them,
   and measure the cost with `membench`.
4. **SMP:** AP start-up (INIT-SIPI-SIPI, a trampoline below 1 MiB), per-CPU
   data, and TLB shootdown for kernel mappings.
