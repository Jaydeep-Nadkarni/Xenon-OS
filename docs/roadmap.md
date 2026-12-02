# XENON OS — Roadmap and milestone status

| Milestone | Status |
|---|---|
| **V0.1 Bootable Foundation** | **Complete (2026-12-02).** Verified in QEMU, BIOS and UEFI |
| V0.2 CPU and Interrupts | Next |
| V0.3 Memory Management | Planned |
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

## V0.2 — CPU and Interrupts (next)

Recommended order:

1. **Kernel GDT and TSS.** Replace Limine's GDT, which lives in
   bootloader-reclaimable memory. The TSS needs IST stacks for #DF, NMI and
   #MC.
2. **IDT with exception handlers.** Panic with a full register dump, CR2 and
   the error code. This replaces today's behaviour, where any exception
   triple-faults and resets the machine.
3. **Interrupt controllers.** Mask the legacy PIC, then bring up the local
   APIC. Interrupt routing through the I/O APIC needs MADT parsing, which
   means a minimal ACPI table walker.
4. **Timer.** Calibrate the LAPIC timer against the TSC. Use the TSC
   deadline mode where it is available.
5. **IRQ-driven input.** Move keyboard and serial input to interrupts and
   make the shell idle with `HLT`. This removes the busy-poll noted in the
   V0.1 limitations.
6. **Measurements.** Record interrupt latency and timer accuracy in
   benchmarks.md.
