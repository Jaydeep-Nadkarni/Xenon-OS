# XENON OS — Project Engineering Guidelines

> Engineered for Speed.

## 1. Project Overview

XENON OS is an independent operating system developed from scratch.

The long-term goal is a lightweight, high-performance desktop operating system with its own kernel, memory management, process management, drivers, filesystem, userspace and desktop environment.

This is not a Linux distribution or a modified existing OS.

Every subsystem must be implemented as part of XENON OS unless an explicitly approved external component is required.

## 2. Core Technical Decisions

| Component | Decision |
|---|---|
| Architecture | x86_64 |
| Kernel | Hybrid |
| Language | C11, freestanding |
| Low-level code | x86_64 Assembly |
| Bootloader | Limine 12.11.3, protocol base revision 6 |
| Compiler | x86_64-elf GCC 15.3.0 + binutils 2.46.1 (built from source) |
| Build | GNU Make |
| Emulator | QEMU (8.2.2 from Ubuntu 24.04) |
| Debugger | GDB |
| Development | WSL2 Ubuntu 24.04 LTS |

Use established standards and maintain a reproducible toolchain.

## 3. Engineering Priorities

Priority order:

1. Correctness and stability.
2. Performance and low overhead.
3. Memory efficiency.
4. Modularity and maintainability.
5. Security and isolation.
6. Developer experience.

Never sacrifice correctness for an unverified performance improvement.

Avoid unnecessary abstractions, dependencies, allocations, memory copies and blocking operations.

Do not optimize based on assumptions. Benchmark first.

## 4. Coding Standards

### C
- Use freestanding C11.
- Prefer fixed-width integer types from stdint.h.
- Use explicit types and clear ownership rules.
- Avoid undefined behavior.
- Handle errors explicitly.
- Keep functions focused.
- Avoid unnecessary dynamic allocation.
- Document hardware-specific assumptions.

### Assembly
- Use assembly only when required for CPU initialization, interrupts, context switching or other architecture-specific operations.
- Keep assembly routines minimal.
- Document calling conventions and register assumptions.

### General
- Use descriptive names.
- Keep headers and implementations organized.
- Avoid global mutable state where practical.
- Do not leave unfinished TODOs disguised as working features.
- Never introduce silent fallback behavior for critical failures.

## 5. Architecture Rules

Maintain separation between:

- Architecture-specific code.
- Generic kernel logic.
- Memory management.
- Scheduling.
- Drivers.
- Filesystems.
- IPC and system calls.
- Userspace.
- Desktop components.

Architecture-specific code belongs under `kernel/arch/x86_64/`.

Keep interfaces clean so that future architecture changes do not unnecessarily affect generic kernel code.

The kernel is intended to follow a hybrid architecture. Begin with a small privileged kernel core and modular subsystems. Move suitable services into userspace as isolation and architecture mature.

Do not assume a hybrid architecture automatically guarantees better performance.

## 6. Performance Engineering

Performance must be considered throughout development.

Follow these principles:

- Minimize boot overhead.
- Minimize memory fragmentation.
- Prefer efficient allocation strategies.
- Keep interrupt handlers short.
- Avoid blocking operations inside interrupt context.
- Minimize lock contention.
- Design for cache locality.
- Minimize unnecessary memory copies.
- Avoid unnecessary context switches.
- Keep critical paths simple.
- Measure latency and throughput.
- Separate debug and release builds.

Use a sensible release configuration, initially evaluating `-O2`. Evaluate LTO and other optimizations using benchmarks.

Never use compiler flags without understanding their impact on kernel correctness.

### Benchmarking

Record relevant metrics as subsystems are introduced:

- Boot and initialization time.
- Kernel image size.
- Memory consumption.
- Allocation latency and throughput.
- Context-switch latency.
- Interrupt latency.
- System-call overhead.
- IPC throughput.
- Filesystem and storage performance.
- Graphics performance.

For each benchmark, document:
- Hardware or VM configuration.
- Compiler and version.
- Build configuration.
- Test methodology.
- Number of iterations.
- Median and percentiles where meaningful.
- Previous baseline.

QEMU performance is not equivalent to physical hardware performance.

Never fabricate results.

## 7. Development and Testing Rules

Before modifying code:
1. Inspect the existing implementation.
2. Understand dependencies.
3. Identify affected subsystems.
4. Preserve working functionality.

After modifying code:
1. Compile.
2. Resolve important warnings.
3. Run relevant unit tests.
4. Run QEMU integration tests where applicable.
5. Check serial logs.
6. Verify the intended behavior.
7. Update documentation.

Use host-native tests for portable components where practical.

Use GDB, QEMU logging and serial output for debugging.

A milestone is not complete merely because the code compiles. It must be verified.

## 8. Repository Organization

Use this structure as the project grows:

```text
XENON-OS/
├── boot/
│   └── limine/
├── kernel/
│   ├── arch/
│   │   └── x86_64/
│   ├── core/
│   ├── mm/
│   ├── sched/
│   ├── interrupts/
│   ├── drivers/
│   ├── ipc/
│   ├── syscall/
│   ├── fs/
│   ├── include/
│   └── lib/
├── userspace/
│   ├── init/
│   ├── shell/
│   ├── libc/
│   └── apps/
├── desktop/
├── tests/
│   ├── unit/
│   ├── integration/
│   └── benchmarks/
├── scripts/
├── docs/
├── Makefile
├── linker.ld
├── CLAUDE.md
└── README.md
```

Only create directories when the corresponding implementation is needed.

## 9. Build System

Maintain predictable build targets where applicable:

```bash
make
make clean
make run
make debug
make test
```

Keep debug and release configurations separate.

Build scripts must report errors clearly and return nonzero exit codes on failure.

Avoid relying on the developer's current working directory or undocumented environment variables.

## 10. Security and Reliability

- Validate external and bootloader-provided data.
- Validate pointer ranges and memory sizes.
- Check integer overflow in memory calculations.
- Avoid unsafe assumptions about hardware.
- Keep privilege boundaries explicit.
- Do not expose kernel memory to userspace.
- Design future system calls with validation and isolation in mind.
- Treat driver input and filesystem data as untrusted.

## 11. Development Roadmap

Implement incrementally.

### V0.1 — Bootable Foundation
- Limine integration.
- Kernel entry.
- Serial logging.
- Framebuffer initialization.
- Kernel initialization.
- Panic handling.
- Basic startup interface.
- Reproducible build and QEMU execution.

### V0.2 — CPU and Interrupts
- GDT.
- IDT.
- CPU exceptions.
- Interrupt controllers.
- Timer support.

### V0.3 — Memory Management
- Physical memory manager.
- Virtual memory manager.
- Page allocation.
- Kernel heap.
- Slab allocator.

### V0.4 — Scheduling
- Threads.
- Context switching.
- Preemptive scheduling.
- Synchronization primitives.
- SMP support.

### V0.5 — Drivers and Storage
- PCI discovery.
- Keyboard and mouse.
- Block devices.
- RAM filesystem.
- VFS.
- FAT32 support.

### V0.6 — Userspace
- Ring 3 execution.
- ELF loading.
- Processes.
- System calls.
- IPC.
- Init process.
- Userspace shell.

### V0.7 — Desktop Foundation
- Graphics abstraction.
- Window management.
- Compositor.
- Input handling.
- Fonts and basic applications.

### V0.8 — Optimization
- Performance profiling.
- Regression benchmarks.
- Memory optimization.
- Scheduling optimization.
- I/O optimization.
- Reliability improvements.

Do not skip milestones or implement future phases prematurely.

## 12. Documentation

Maintain:

- `README.md`: project overview, setup, build and execution.
- `CLAUDE.md`: persistent engineering instructions.
- `docs/architecture.md`: architecture and subsystem boundaries.
- `docs/roadmap.md`: milestone progress.
- `docs/benchmarks.md`: benchmark methodology and results.
- `docs/security.md`: threat model, security reviews and their findings.
- `docs/decisions/`: significant architecture decisions.

Update documentation whenever implementation changes make it inaccurate.

## 13. Claude Code Working Rules

You are expected to act as an autonomous senior systems engineer.

- Inspect before implementing.
- Plan complex changes briefly.
- Implement actual working code.
- Build and test after changes.
- Fix problems rather than hiding them.
- Explain important architectural decisions.
- Avoid unnecessary questions.
- Never claim untested functionality works.
- Never silently skip a failed build or test.
- Do not replace the kernel with an existing operating system.
- Do not generate massive amounts of speculative code.
- Keep changes focused on the current milestone.

At the end of each milestone, report:

1. What was implemented.
2. Files changed.
3. Build and test results.
4. QEMU verification.
5. Known limitations.
6. Performance measurements, if applicable.
7. Next recommended milestone.

## 14. Current Implementation State

**Completed milestones:** V0.1 Bootable Foundation (2026-12-02), V0.2 CPU
and Interrupts (2026-12-03) and V0.3 Memory Management (2026-12-04), all
verified in QEMU under BIOS and UEFI. Next: V0.4 Scheduling. See
`docs/roadmap.md`.

### Environment facts

- **WSL distribution:** `Ubuntu-24.04`, used as **root**; no user account
  was created.
- **Toolchain:** `/root/opt/xenon-cross/bin/x86_64-elf-*`, which the
  Makefile finds automatically through `TOOLCHAIN_DIR`. Rebuild it with
  `bash scripts/build-toolchain.sh`; the pinned checksums are in
  `scripts/toolchain.sha256`.
- **Limine:** `scripts/fetch-limine.sh` downloads it into `boot/limine/`
  (gitignored), cached in `~/.cache/xenon`. Its version and SHA-256 are
  pinned in that script and in the Makefile. `kernel/include/limine.h` is
  vendored from limine-protocol commit `877c2d4c`.
- **KVM:** `/dev/kvm` is available in WSL2, so QEMU uses `-accel kvm`. This
  is nested virtualization, and port-I/O VM exits are expensive (about
  10 µs each).
- **Running commands from Windows:** use
  `.\scripts\xenon.ps1 <make args>`, or
  `wsl -d Ubuntu-24.04 -u root --cd "<repo>" -- make ...`.
- **Git Bash quirk:** when calling `wsl` from Git Bash, set
  `MSYS_NO_PATHCONV=1`, or MSYS rewrites Linux paths.
- **No AF_UNIX sockets on Windows-drive mounts.** They do not work on
  `/mnt/*`, so QMP sockets for tests live in `/tmp`.

### Verification gate (run before declaring any change done)

```bash
make clean && make                      # -Werror: must be warning-free
make test                               # unit (ASan/UBSan) + QEMU integration
make BUILD=release && make BUILD=release test-integration
```

**Performance-relevant changes:** also run `make BUILD=release bench`, then
record before/after numbers in `docs/benchmarks.md`.

### Invariants established in V0.1 (keep them)

- **Only `kernel/core/bootinfo.c` includes `<limine.h>`.** Everything else
  uses `struct boot_info`.
- **Treat bootloader data as untrusted.** Validate pointers against the
  higher half and the HHDM, bound every count, and overflow-check every size.
- **Serial is the primary diagnostic channel and stays plain text.** Tests
  grep it. Colour belongs to the framebuffer only.
- **Boot-log lines keep their format.** `scripts/qemu_test.py` checks the
  `[XENON] ...` lines and their order, so a change to a boot message must
  update the test.
- **Never read back from the framebuffer.** It is write-combining memory.
- **No FP/SIMD in the kernel.** The kernel is built with `-mno-sse` and
  related flags.
- **Pure logic lives apart from hardware access,** so it gets host unit
  tests. Examples: `kbd_set1.c`, `line_editor.c`, `memmap.c`, `format.c`,
  `units.c`.
- **Static buffers are sized and documented,** and an overflow is reported
  instead of being silently truncated. (Dynamic allocation arrived in V0.3;
  see below.)

### Invariants established in V0.2 (keep them)

- **Interrupts stay disabled until the end of `kernel_main` init.** Every
  device's state must be ready before its IRQ is unmasked and before `STI`.
- **Interrupt handlers never log or print.** The console and logger are not
  interrupt-safe. Handlers move bytes into `xenon/ringbuf.h` rings and count
  events; normal context does the rest.
- **Edge-triggered sources must be drained after routing.** A byte that is
  already pending never produces an edge (see `ps2kbd_init`).
- **The vector map lives in `arch/interrupts.h`.** Allocate new vectors
  there; `vector_register` panics on a collision.
- **Device MMIO and firmware tables go through `physmap_map`.** The HHDM
  does not cover them under base revision 6. Use `PHYSMAP_MMIO` (UC) for
  registers and `PHYSMAP_READONLY` for tables.
- **APIC details stay in `arch/`.** Generic code uses `xenon/irq.h`
  (`irq_install_isa`), and ACPI parsing stays free of hardware access and
  logging, so it remains host-testable.
- **The idle loop is `CLI; check rings; STI; HLT`.** Never use a bare `HLT`
  after checking with interrupts enabled; that loses wakeups.
- **The ISR stubs are exactly 16 bytes per vector.** `isr.S` uses `.org`, so
  an oversized stub fails the build.
- **Tests:** integration tests check the new boot lines in order, every
  `fault` kind, the tick rate against the TSC, idle CPU below 25 %, and a
  serial echo median below 3 ms (measured 1.0–1.2 ms by the test).

### Invariants established in V0.3 (keep them)

- **Boot order is fixed:**
  `mm_init` (frame allocator → page tables → heap), then
  `mm_run_on_kernel_stack`, then `mm_reclaim_bootloader`, then everything
  else. After reclaim, nothing may touch bootloader memory: Limine
  responses, its stack or its page tables. Debug builds poison it with
  0xA5.
- **The kernel runs on its own page tables.** The direct map uses Limine's
  HHDM offset but covers only usable and bootloader-reclaimable RAM, plus
  the framebuffer (WC). Device MMIO and firmware tables still go through
  `physmap_map`, which is now backed by the kernel virtual area
  (0xffffffffc0000000, 256 MiB).
- **W^X holds.** The kernel image is mapped per section, and its frames are
  deliberately not in the direct map, so no writable alias of its code
  exists. New mappings default to NX; ask for `VM_EXEC` explicitly.
- **Never trust the memory map to be well formed.** Where entries overlap,
  "reserved wins": the direct map and the frame bitmap skip any page a
  non-RAM entry claims (`memmap_next_clear`). `physmap_map(PHYSMAP_MMIO)`
  refuses ranges that overlap RAM (`MEMMAP_RAM_TYPES`), because device
  addresses come from firmware tables. See `docs/security.md`.
- **The PAT is the kernel's:** 0 WB, 3 UC, 5 WC (`mmu.c`). Use the
  `VM_CACHE_*` flags, never raw PCD/PWT bits.
- **Frame 0 is never allocated,** so physical address 0 means "no frame".
  `page_free_phys` panics on a double free or a foreign range.
- **Page-table, frame-bitmap and slab logic stay pure.** `paging.c`,
  `pmm.c`, `slab.c` and `bitmap.c` are host-tested; only `mmu.c`, `mm.c`
  and `vmm.c` touch CR3, the PAT or the direct map.
- **No allocation in interrupt handlers.** No allocator is interrupt-safe
  or SMP-safe until V0.4 adds locking.
- **`kmalloc` always returns 16-byte-aligned memory.** Sizes above 1024
  bytes are page-backed. `kfree` panics on pointers it did not hand out.
- **Stacks come from `vmm_alloc`,** which puts a guard page below. A stack
  overflow becomes a #DF that names the area.
- **Tests:** `memtest` must pass twice in a row with no frame leaked on the
  warm run. The `fault so/wp/nx` checks prove the guard page and W^X.

### Shell edit gotcha (this environment)

- When writing Python edit scripts through a Bash heredoc, `\n` and `\0`
  escapes can lose a level of escaping. Prefer the Edit/Write tools, or
  write the script to a file with raw strings.
- `QemuVM` starts QEMU in `__enter__`. Do not call `start()` again inside a
  `with` block: that launches a second VM. Put scratch probe scripts in the
  session scratchpad, not in `scripts/`.
- `QemuVM.wait_for` is event-driven: the reader thread signals a condition
  variable. Do not reintroduce sleep-polling. A 10 ms poll once made a
  0.6 ms serial echo look like 10 ms (see `docs/benchmarks.md`).

---

**XENON OS — Engineered for Speed.**