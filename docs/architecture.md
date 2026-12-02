# XENON OS — Architecture (V0.2)

This describes what exists today. Planned subsystems are listed in
[roadmap.md](roadmap.md) and are deliberately not stubbed out in the tree.

## Boot flow

```
firmware (BIOS or UEFI)
  └─ Limine 12.11.3  ── reads boot/limine/limine.conf from the ISO
       └─ loads boot/xenon.elf (ELF64, linked at 0xffffffff80000000)
            └─ _start                       kernel/arch/x86_64/entry.c
                 └─ kernel_main(entry_tsc)  kernel/core/main.c
                      1. serial_init          COM1 115200 8N1, loopback self-test
                      2. bootinfo_init        validate every Limine response
                      3. GDT + TSS, IDT       exceptions reported from here on
                      4. CPU state check      EFER.LMA, CR0.PG/WP, CR4.PAE, NX
                      5. clock_init           TSC + bootloader-reported frequency
                      6. interrupt hardware   physmap window → ACPI → MADT →
                                              PIC masked → LAPIC → I/O APIC
                      7. LAPIC timer          calibrated against the TSC, 100 Hz
                      8. display              fb_init → splash → fbcon → log replay
                      9. input                i8042 + IRQ 1, COM1 RX + IRQ 4
                     10. STI                  interrupts enabled
                     11. timing report        total + per-phase init time
                     12. shell_run            never returns; idles with HLT
```

Limine enters `_start` in long mode with paging on, interrupts off, a 64 KiB
stack (requested explicitly) and SSE disabled. No assembly stub is needed. The
first instruction reads the TSC, so the reported init time covers everything
the kernel does. Interrupts stay disabled until step 10, so every device's
state is set up before its first interrupt can arrive.

## Source layout and boundaries

| Directory | Contents | May depend on |
|---|---|---|
| `kernel/arch/x86_64/` | Entry point, CPUID, control registers, reset, port I/O, GDT/TSS, IDT and interrupt stubs (`isr.S`), exceptions, 8259 PIC, local APIC + timer, I/O APIC, the physical-mapping window, interrupt bring-up (`include/arch/`) | `lib`, `core` interfaces (`log`, `panic`, `acpi`, `timer`) |
| `kernel/core/` | Init sequence, boot info, logging, panic, clock, timer tick, ACPI table discovery, MADT parser, memory-map model, console multiplexer, splash, shell | everything |
| `kernel/drivers/` | 16550 UART, linear framebuffer, framebuffer text console, PS/2 keyboard | `arch` (port I/O), `lib` |
| `kernel/lib/` | `string`, `format` (printf), `units` (bytes, dates), font data | nothing kernel-specific |
| `kernel/include/xenon/` | Public kernel headers | — |
| `kernel/include/limine.h` | Vendored Limine protocol header (0BSD), unmodified | — |

Rules this layout enforces:

- **Only `kernel/core/bootinfo.c` includes `<limine.h>`.** It turns Limine
  responses into the bootloader-independent `struct boot_info`. Drivers take
  plain descriptors (`struct fb_desc`, `struct memmap_region`), so changing
  bootloaders only means rewriting `bootinfo.c`.
- **Generic code uses `arch_*` functions only** (`arch_read_timestamp`,
  `arch_halt_forever`, `arch_reboot`, …). Port I/O (`inb`/`outb`) is used only
  by the legacy PC drivers (UART, i8042), which are inherently x86.
- **Pure logic is separated from hardware access** so it can be tested on
  the host: `kbd_set1.c` (scancode translation) is separate from `ps2kbd.c`
  (port I/O). Likewise `line_editor.c` from `shell.c`, `memmap.c` from
  `bootinfo.c`, `ticks_to_us` from the TSC reads, `madt.c` and `acpi.c`
  from the interrupt controllers (they reach memory only through
  `physmap_map`, which the host tests replace), the timer calibration maths
  in `timer.c` from `lapic.c`, and the `ringbuf.h` queue from the drivers.
- **Generic code reaches interrupts through `xenon/irq.h`:** drivers ask for
  an ISA IRQ number (`irq_install_isa`), and the x86 code maps it to a GSI,
  an I/O APIC pin and a vector. Nothing outside `arch/` knows about APICs.

## Subsystems

### Boot information (`core/bootinfo.c`)
Bootloader data is treated as untrusted input:

- **Base revision 6 must be honoured.** Otherwise the kernel panics.
- **Pointers must be in the higher half,** at or above the HHDM offset. The
  object they point to must not wrap the address space.
- **Counts are bounded.** The memory map is tracked up to 512 entries (more
  logs a warning). Framebuffers are limited to 64.
- **Size arithmetic is overflow-checked:** `pitch * height`, `base + length`.
- **Strings are copied with a length bound** and forced printable.
- **Required data:** base revision, HHDM and memory map. If any is missing or
  invalid, the kernel panics.
- **Optional data:** framebuffer, bootloader info, firmware type, kernel
  address, boot date, TSC frequency and loader timing. If any is missing, the
  kernel logs a warning and carries on.
- **Required later:** the ACPI RSDP, the kernel's physical base and the TSC
  frequency are optional to `bootinfo.c`, but interrupt setup cannot work
  without them. The interrupt code panics with a specific message if any is
  missing.

### Output: console multiplexer, logging, panic
- `console.c` fans output to serial and the framebuffer console. It merges
  input from serial and the PS/2 keyboard. `kprintf` batches output in 128-byte
  runs.
- `log.c` prefixes every line with `[XENON] `. Serial stays plain text (easy to
  grep in tests); the screen gets colours. Lines logged before the screen
  exists go into a 4 KiB early buffer and are replayed once the console
  attaches, so the screen shows the full log in order. If that buffer
  overflows, the kernel says so in the log.
- `panic.c` masks interrupts, then writes the message and `file:line` to
  serial first (the most robust path), then to the screen, then halts. A
  nested panic writes to serial only.

### Framebuffer and text console (`drivers/framebuffer.c`, `drivers/fbcon.c`)
- Only 32 bpp direct-RGB layouts are accepted. The channel masks and shifts
  from the bootloader are honoured, so BGR and RGB both work. Anything else is
  rejected with a logged reason, and the kernel continues on serial only.
- Framebuffer memory is write-combining and is **never read back**.
- The console keeps a cell grid (`char` + colour attribute) in ordinary
  memory. Scrolling shifts the grid and redraws **only the cells whose content
  changes**, so sparse text scrolls cheaply without a 4 MiB shadow buffer. The
  grid is static (240×100 cells, about 47 KiB of `.bss`) because there is no
  allocator yet. Larger displays use the top-left portion.

### CPU tables and exceptions (`arch/x86_64/gdt.c`, `idt.c`, `isr.S`, `exceptions.c`)
- **GDT:** null, 64-bit kernel code (0x08), kernel data (0x10), TSS (0x18).
  User segments arrive with ring 3 in V0.6.
- **TSS:** used only for its Interrupt Stack Table: #DF on IST1 (16 KiB),
  NMI on IST2 (8 KiB), #MC on IST3 (8 KiB). These exceptions can arrive
  with a broken stack or at any instruction, so they always switch to a
  known-good one.
- **IDT:** all 256 vectors have a 64-bit interrupt gate (IF cleared on
  entry, so handlers never nest). Each vector has a 16-byte stub in
  `isr.S`; the assembler refuses to build if one outgrows its slot. The
  common path saves all 15 general-purpose registers into a
  `struct interrupt_frame` and calls `interrupt_dispatch`.
- **Exceptions:** #BP is logged and resumed. Every other exception panics
  with the vector name, error code and a register dump (GPRs, RIP, RSP,
  RFLAGS, CS/SS, CR0/2/3/4, plus a decoded #PF error code), on serial and
  screen. An unexpected vector also panics instead of being ignored.

### Interrupt controllers and timer (`arch/x86_64/`)
- **Vector map** (`arch/interrupts.h`): 0x00–0x1F exceptions, 0x20–0x2F the
  remapped (masked) 8259 PIC, 0x30–0x3F ISA IRQs via the I/O APIC, 0xE0 LAPIC
  timer, 0xF0 `irqbench` self-test, 0xFE LAPIC error, 0xFF spurious.
- **Physical-mapping window** (`fixmap.c`, `xenon/physmap.h`): under Limine
  base revision 6 the HHDM does not cover device MMIO or firmware tables in
  reserved memory. A 2 MiB window at 0xffffffffc0000000 (512 × 4 KiB slots,
  page tables in `.bss`) maps them. MMIO is UC, tables are read-only, both
  are NX. The PAT layout is checked rather than assumed. The VMM (V0.3)
  replaces this.
- **ACPI** (`core/acpi.c`, `core/madt.c`): RSDP → RSDT/XSDT → MADT. Every
  signature, length and checksum is validated, and MADT entries are bounds-
  checked. ISA interrupt source overrides give each IRQ's GSI, polarity and
  trigger mode.
- **8259 PIC:** remapped to 0x20 and fully masked (when the MADT reports
  PC-AT compatibility), so it can never fire on exception vectors.
- **Local APIC** (`lapic.c`): xAPIC mode over MMIO. Spurious vector 0xFF,
  LINT0 masked, LINT1 as NMI per the MADT, error interrupt enabled, TPR 0.
  The kernel panics if the firmware left it in x2APIC mode.
- **I/O APIC** (`ioapic.c`): all pins masked at init; a pin is unmasked only
  when a driver routes it (fixed delivery, physical destination = BSP).
- **Timer:** LAPIC periodic mode at 100 Hz, divider 16. Its input clock is
  measured against the TSC: three 2 ms samples, median taken, each sample
  bracketed by TSC reads so MMIO cost does not bias it. `timer_tick()`
  counts ticks; wall time still comes from the TSC.
- See [decision 0004](decisions/0004-interrupt-architecture.md) for the
  reasoning.

### Input and shell
- **Input is interrupt-driven.** The COM1 receive interrupt (IRQ 4) and the
  keyboard interrupt (IRQ 1) push bytes into lock-free single-producer
  rings (`xenon/ringbuf.h`). The shell drains them in normal context. A
  full ring drops the byte and counts it (`irqinfo` shows the count).
- **Interrupt handlers are minimal.** They move bytes and count; they never
  log or print, because the console is not interrupt-safe.
- **Idle uses HLT.** When no ring holds unconsumed bytes, the shell runs
  `CLI; check; STI; HLT`. STI's one-instruction delay means an interrupt
  arriving after the check still wakes the HLT.
- **i8042 setup:** the mouse port is disabled, because an unread mouse byte
  would block the shared output buffer. Keyboard IRQ and scancode
  translation are enabled in the configuration byte. Any byte that arrived
  before IRQ 1 was unmasked is drained, since an edge-triggered line would
  never signal it.
- **Serial input** goes through the same line editor as the keyboard, so the
  shell is fully scriptable over serial. That is how the integration tests
  drive it. The editor discards terminal escape sequences and treats `\r\n` as
  a single Enter.
- **Commands:**

  | Command | What it does |
  |---|---|
  | `help` | List the commands |
  | `clear` | Clear the screen |
  | `info` | CPU, firmware, display and boot information |
  | `version` | Kernel version and build |
  | `meminfo` | The real Limine memory map and the kernel's section sizes |
  | `irqinfo` | Interrupt controllers, timer, per-vector counts, timer vs TSC uptime, dropped input |
  | `irqbench` | Software-interrupt round trip and LAPIC EOI write cost |
  | `reboot` | Reset via i8042 → 0xCF9 → triple fault |
  | `panic [msg]` | Deliberate panic, used to test panic handling |
  | `fault <kind>` | Raise #BP (resumes), #DE, #UD, #GP, #PF or #DF (panic with register dump) |

### Time (`core/clock.c`, `core/timer.c`)
Wall time comes from the TSC, converted using the frequency Limine reports.
The 100 Hz LAPIC tick is a heartbeat counter, for the scheduler in V0.4. The
conversion is split so it cannot overflow 64 bits. On QEMU/KVM, the TSC is
reported as not invariant, and the kernel warns about that.

## Memory layout

| Region | Virtual address | Permissions |
|---|---|---|
| `.limine_requests` | 0xffffffff80000000 | R |
| `.text` | next page | R-X |
| `.rodata` | next page | R |
| `.data` + `.bss` | next page | RW |
| HHDM (Limine) | `hhdm_offset` (0xffff800000000000 in QEMU) | RW, WC for the framebuffer |
| Physical-mapping window | 0xffffffffc0000000 – 0xffffffffc01fffff | MMIO: RW, UC, NX; tables: R, NX |

Segment permissions are set explicitly in `linker.ld` (W^X); Limine applies
them, and NX is enabled when the CPU supports it. Nothing allocates memory
yet; all kernel state is static. The largest `.bss` items are the fbcon grid
(47 KiB), the IST stacks (32 KiB), the memory-map copy (12 KiB), the window's
page tables (8 KiB) and the vector table (8 KiB).

## Build configurations

| | Debug (`BUILD=debug`, default) | Release (`BUILD=release`) |
|---|---|---|
| Optimization | `-Og -g` | `-O2` |
| `XENON_DEBUG` | 1 (`log_debug` enabled) | 0 |
| Output | `build/debug/` | `build/release/` |

Common flags: `-ffreestanding`, no FP/SIMD (`-mno-sse -mno-mmx -mno-80387`),
`-mno-red-zone`, `-mcmodel=kernel`, `-fno-stack-protector`, `-fno-pie`,
`-ffunction-sections` + `--gc-sections`, and `-Wall -Wextra -Werror` plus
extra warnings. libgcc comes from the toolchain's `no-red-zone` multilib. The
ISO carries a `--strip-debug` copy of the kernel; GDB uses the unstripped ELF.
`kernel/lib/string.c` is compiled with `-fno-tree-loop-distribute-patterns`,
so GCC cannot turn `memset`'s loop into a call to `memset`.
