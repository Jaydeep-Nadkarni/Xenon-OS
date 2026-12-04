# 0004 — Interrupt architecture for V0.2

**Status:** accepted (V0.2). Supersedes [0003](0003-polled-io-for-v0.1.md).
Decision 3 (the fixed physical-mapping window) was replaced in V0.3 by the
VMM's kernel virtual area; see [0005](0005-memory-management.md).

## Context
V0.2 needs CPU exception handling, external interrupts and a timer on
x86_64, with one CPU. SMP (V0.4) and a real virtual memory manager (V0.3)
come later, so whatever is chosen must not block either.

## Decisions

1. **Local APIC + I/O APIC, discovered from the ACPI MADT. The 8259 PIC is
   remapped and masked.**
   - The PIC cannot deliver to more than one CPU and has a fixed priority
     scheme, so it would be replaced at V0.4 anyway.
   - The MADT is the only reliable source for I/O APIC addresses, GSI bases,
     ISA overrides (q35 routes IRQ 0 to GSI 2, for example) and LINT1 NMI
     wiring. That justifies a small ACPI table walker now; there is no AML
     interpreter.
   - The PIC is still reprogrammed, not just ignored. Its reset vectors
     overlap CPU exceptions 0x08–0x0F, so a stray PIC interrupt would look
     like a double fault.

2. **xAPIC (MMIO) mode only. Panic if the firmware left x2APIC enabled.**
   - Every x86_64 CPU starts in xAPIC mode, and both QEMU firmwares leave it
     there.
   - Leaving x2APIC mode requires disabling the APIC, so a silent fallback
     is not possible. The kernel stops with a clear message instead.
   - x2APIC is a measured optimisation candidate (see below). It is not a
     correctness requirement on one CPU with 8-bit APIC IDs.

3. **A fixed physical-mapping window instead of an early VMM.**
   - Under Limine base revision 6 the HHDM maps only memory-map regions. The
     LAPIC and I/O APIC MMIO are not mapped. ACPI tables can sit in reserved
     memory, which is also unmapped.
   - A 2 MiB window (one PD and one PT in `.bss`) is hooked into the
     bootloader's page tables at PDPT[511], next to the kernel image
     (PDPT[510]). The slot is checked to be empty first. MMIO is mapped UC,
     tables read-only, and everything NX.
   - This is deliberately tiny and temporary. The V0.3 VMM builds its own
     page tables and absorbs it behind the same `physmap_map` interface.

4. **Periodic LAPIC timer at 100 Hz, calibrated against the TSC.**
   - The LAPIC timer's input clock is not discoverable in general, so it is
     measured. The TSC frequency comes from Limine.
   - Each of three 2 ms samples brackets the counter reads between TSC reads
     and uses their midpoints. The median of the three is used. Measured
     effect of the window size is in [benchmarks.md](../benchmarks.md):
     1 ms windows scattered by ±0.2%, and 2 ms windows mostly agreed within
     0.02%.
   - Why 100 Hz: there is no scheduler yet. Under nested virtualization each
     tick costs VM exits, so 100 Hz costs about one tenth of 1 kHz. The rate
     is one constant (`TIMER_HZ`) for V0.4 to revisit.
   - TSC-deadline mode was considered and deferred. It suits a tickless
     scheduler, and is a V0.4 decision.

5. **One 16-byte stub per vector and a single C dispatcher; interrupt gates
   only.**
   - All 256 vectors are populated, so an unexpected vector is reported
     instead of triple-faulting.
   - IF is clear in every handler, so there is no nesting and no
     reentrancy to reason about. NMI, #DF and #MC run on dedicated IST
     stacks.

6. **Interrupt handlers only move bytes into lock-free SPSC rings.**
   - The console and logger are not interrupt-safe. Handlers never print.
   - Translation (scancodes) and line editing run in normal context.
   - A full ring drops and counts bytes, and the count is reported; nothing
     is lost silently.

## Consequences

- **The idle shell halts the CPU.** Measured idle host CPU went from 100% to
  2–3% of a core. See [benchmarks.md](../benchmarks.md).
- **Kernel init got slower: 19 → 40 ms median** (release, nested KVM).
  - The timer calibration costs 6 ms by design.
  - Most of the rest is the new boot-log lines, at about 10 µs per serial
    byte under nested KVM.
- **A LAPIC EOI write costs about 6 µs in this VM,** a nested MMIO exit, against about 0.3 µs for a
  whole software-interrupt round trip. At 100 Hz that is negligible. With
  high interrupt rates it is the first thing to optimise: x2APIC (an MSR
  write) or a virtualised EOI on real hardware. Benchmark before changing.
- **The machine must provide ACPI with a MADT, an I/O APIC and a TSC
  frequency.** Otherwise the kernel panics with a specific message. All
  x86_64 PCs and QEMU qualify.
- **The i8042 is configured, not just used:** the mouse port is disabled
  (V0.5 re-enables it) and keyboard IRQs and translation are forced on. The
  controller is still not reset or self-tested.
