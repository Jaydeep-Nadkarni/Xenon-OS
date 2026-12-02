# XENON OS — Architecture (V0.1)

This describes what exists today. Planned subsystems are listed in
[roadmap.md](roadmap.md) and are deliberately not stubbed out in the tree.

## Boot flow

```
firmware (BIOS or UEFI)
  └─ Limine 12.11.3  ── reads boot/limine/limine.conf from the ISO
       └─ loads boot/xenon.elf (ELF64, linked at 0xffffffff80000000)
            └─ _start                       kernel/arch/x86_64/entry.c
                 └─ kernel_main(entry_tsc)  kernel/core/main.c
                      1. serial_init         COM1 115200 8N1, loopback self-test
                      2. bootinfo_init       validate every Limine response
                      3. CPU state check     EFER.LMA, CR0.PG/WP, CR4.PAE, NX
                      4. clock_init          TSC + bootloader-reported frequency
                      5. display             fb_init → splash → fbcon → log replay
                      6. ps2kbd_init         i8042 detection
                      7. timing report       total + per-phase init time
                      8. shell_run           never returns
```

Limine enters `_start` in long mode with paging on, interrupts off, a 64 KiB
stack (requested explicitly) and SSE disabled. No assembly stub is needed. The
first instruction reads the TSC, so the reported init time covers everything
the kernel does.

## Source layout and boundaries

| Directory | Contents | May depend on |
|---|---|---|
| `kernel/arch/x86_64/` | Entry point, CPUID, control registers, reset, port I/O (`include/arch/`) | `lib`, `include/xenon/compiler.h` |
| `kernel/core/` | Init sequence, boot info, logging, panic, clock, memory-map model, console multiplexer, splash, shell | everything |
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
  `bootinfo.c`, and `ticks_to_us` from the TSC reads.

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

### Input and shell
- **No interrupts exist in V0.1.** The serial port and the i8042 are polled
  in the shell loop, with `PAUSE` in between. See
  [decision 0003](decisions/0003-polled-io-for-v0.1.md).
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
  | `reboot` | Reset via i8042 → 0xCF9 → triple fault |
  | `panic [msg]` | Deliberate panic, used to test panic handling |

### Time (`core/clock.c`)
Time comes from the TSC, converted using the frequency Limine reports. The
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

Segment permissions are set explicitly in `linker.ld` (W^X); Limine applies
them, and NX is enabled when the CPU supports it. Nothing allocates memory
yet; all kernel state is static.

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
