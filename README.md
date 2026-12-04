# XENON OS

> Engineered for Speed.

XENON OS is an independent x86_64 operating system written from scratch in
freestanding C11. It has its own kernel and is not based on Linux or any
other existing OS. Booting is handled by the Limine bootloader.

**Status: V0.2 (CPU and Interrupts), complete.** The kernel:
- boots in QEMU under both BIOS and UEFI;
- validates everything the bootloader hands it;
- logs to the serial port and to the framebuffer;
- draws a startup screen;
- has its own GDT, TSS and IDT, and reports any CPU exception with a register dump;
- routes interrupts through the local APIC and I/O APIC, which it discovers from ACPI;
- runs a 100 Hz timer calibrated against the TSC;
- runs an interactive kernel shell with interrupt-driven input that halts the CPU when idle.

![XENON OS boot screen](docs/images/boot-screen.png)

## What works

| Feature | Notes |
|---|---|
| Limine boot (BIOS and UEFI) | Hybrid ISO; Limine 12.11.3, protocol base revision 6 |
| Boot-info validation | Pointers, counts and sizes checked; required data enforced, optional data warns |
| CPU state verification | Long mode, paging, WP and NX confirmed at entry |
| Serial console | COM1 at 115200 8N1, loopback-tested, FIFO-burst transmit |
| Framebuffer | 32 bpp RGB in any channel order; startup header plus a text console with diff-redraw scrolling |
| Logging | `[XENON]` lines; early lines are replayed onto the screen once it is up |
| Panic | Message and `file:line` on serial and screen, then the CPU halts |
| GDT, TSS, IDT | Kernel-owned; #DF, NMI and #MC run on dedicated IST stacks |
| CPU exceptions | Name, error code and full register dump (CR2 and a decoded #PF), then halt; `#BP` resumes |
| ACPI | RSDP → RSDT/XSDT → MADT, with checksum, length and entry validation |
| Interrupt controllers | 8259 PIC remapped and masked; local APIC (xAPIC); I/O APIC with ISA overrides |
| Timer | LAPIC periodic at 100 Hz, calibrated against the TSC |
| Kernel shell | Interrupt-driven input from serial (IRQ 4) and the PS/2 keyboard (IRQ 1); idles with `HLT`; Backspace, Ctrl+U, Ctrl+C and Ctrl+L |
| Shell: `help`, `clear`, `version` | |
| Shell: `info` | CPU, firmware, bootloader, framebuffer, TSC, uptime |
| Shell: `meminfo` | The real memory map and kernel section sizes |
| Shell: `irqinfo` | Controllers, timer, per-vector interrupt counts, tick vs TSC uptime |
| Shell: `irqbench` | Software-interrupt round trip and LAPIC EOI cost |
| Shell: `reboot` | Resets via i8042 → 0xCF9 → triple fault |
| Shell: `panic [msg]` | Deliberate panic, for diagnostics |
| Shell: `fault <kind>` | Raise `bp`, `de`, `ud`, `gp`, `pf` or `df`, for diagnostics |
| Timing | Kernel init time measured with the TSC; bootloader time comes from Limine |

## Quick start (Windows 11 + WSL2)

**1. Install the WSL distribution** (once). From PowerShell:

```powershell
wsl --install -d Ubuntu-24.04 --no-launch
```

**2. Install host packages and build the cross-compiler** (once, about
15–30 minutes). Run these inside WSL as root, from the repository directory:

```powershell
wsl -d Ubuntu-24.04 -u root --cd "D:\Programming\Projects\Xenon OS" -- bash scripts/setup-wsl.sh
```

```powershell
wsl -d Ubuntu-24.04 -u root --cd "D:\Programming\Projects\Xenon OS" -- bash scripts/build-toolchain.sh
```

**3. Build, run and test** through the PowerShell wrapper, which forwards to
`make` inside WSL:

```powershell
.\scripts\xenon.ps1
```

```powershell
.\scripts\xenon.ps1 run
```

```powershell
.\scripts\xenon.ps1 test
```

`make run` opens a QEMU window through WSLg. The serial console is attached
to the terminal you ran it from, so you can type shell commands in either
place.

Inside a WSL shell you can use `make` directly.

## Build targets

| Command | Result |
|---|---|
| `make` | Debug ISO at `build/debug/xenon.iso` (default `BUILD=debug`) |
| `make BUILD=release` | Release ISO at `build/release/xenon.iso` |
| `make run` | Boot in QEMU (BIOS, q35, 2 vCPUs, 512 MiB, serial on stdio) |
| `make run-uefi` | Boot with OVMF (UEFI) |
| `make run-headless` | Boot with no window, serial only |
| `make debug`, then `make gdb` | QEMU paused with a GDB stub on :1234 (TCG); GDB attaches and breaks at `kernel_main` |
| `make test` | Host unit tests (ASan/UBSan) and QEMU integration tests |
| `make test-unit` | Unit tests only |
| `make test-integration` | Integration tests only |
| `make bench` | 20-boot timing and size baseline, plus idle CPU and `irqbench` on 5 boots (see [docs/benchmarks.md](docs/benchmarks.md)) |
| `make size` | Kernel section sizes |
| `make clean` | Remove `build/` |
| `make distclean` | Also remove the downloaded Limine |

You can override any variable on the command line:

| Variable | Meaning |
|---|---|
| `TOOLCHAIN_DIR` | Toolchain location (default `~/opt/xenon-cross`) |
| `CROSS` | Compiler prefix |
| `QEMU_ACCEL` | `kvm` if `/dev/kvm` exists, otherwise `tcg` |
| `QEMU_EXTRA` | Extra QEMU flags |

On the first build, the pinned Limine release is downloaded and its checksum
verified.

## Pinned dependencies

| Component | Version | Verification |
|---|---|---|
| binutils | 2.46.1 | SHA-256 in `scripts/toolchain.sha256` (GPG-verified against the GNU keyring when pinned) |
| GCC | 15.3.0 (C only, no-red-zone libgcc multilib) | Same as binutils |
| Limine | 12.11.3 binary release | SHA-256 of the GitHub release asset, in `scripts/fetch-limine.sh` |
| limine.h | limine-protocol commit `877c2d4c` | Vendored in `kernel/include/limine.h` |
| Host OS | Ubuntu 24.04 LTS (WSL2) | |
| Host tools | QEMU 8.2.2, GDB 15.1, xorriso 1.5.6, GNU Make 4.3 | Installed by `setup-wsl.sh` |

## Testing

- **Unit tests** (`tests/unit/`) compile the portable kernel components with
  the host GCC under ASan and UBSan. The components are:
  - the printf formatter, checked differentially against glibc's `snprintf`;
  - the string functions;
  - byte and date formatting;
  - scancode translation;
  - the line editor and tokenizer;
  - memory-map validation;
  - tick conversion;
  - ACPI table discovery (RSDT and XSDT, over simulated physical memory) and
    MADT parsing, including malformed tables;
  - timer calibration arithmetic, checked differentially against 128-bit
    maths;
  - the interrupt-to-shell ring buffer.
- **Integration tests** (`scripts/qemu_test.py`) boot the ISO in QEMU and
  check:
  - the boot log, for both content and order;
  - the framebuffer, by taking screendumps over QMP and checking pixels;
  - every shell command, over serial;
  - PS/2 keyboard input, by injecting keys over QMP;
  - reboot;
  - panic, including that the CPU stays halted afterwards;
  - each CPU exception kind (#DE, #UD, #GP, #PF, #DF): name, register dump,
    IST stack and halt; #BP resumes;
  - interrupts: tick rate against the TSC, keyboard and serial IRQ counts,
    no LAPIC errors, idle host CPU below 25 % of a core;
  - UEFI boot, including PS/2 input and the interrupt checks;
  - 5 repeated unattended boots.
- **Artefacts:** screenshots and serial logs go to `build/<config>/test/`.

## Repository layout

```text
boot/limine.conf          Limine configuration (boot/limine/ = fetched binaries)
kernel/arch/x86_64/       entry, CPUID/CR/MSR, reset, port I/O, GDT/TSS, IDT + stubs,
                          exceptions, PIC, LAPIC + timer, I/O APIC, physmap window
kernel/core/              init sequence, boot info, log, panic, clock, timer tick,
                          ACPI + MADT, memmap, shell
kernel/drivers/           serial, framebuffer, fbcon, PS/2 keyboard
kernel/lib/               string, printf, units, 8x16 font
kernel/include/           kernel headers (xenon/), limine.h
tests/unit/               host unit tests
scripts/                  setup, toolchain, Limine fetch, QEMU tests, bench, psf2c
docs/                     architecture, roadmap, benchmarks, decisions/
linker.ld, Makefile
```

## Known limitations (V0.2)

- **Every exception except #BP is fatal.** Nothing can be recovered yet;
  there is no demand paging and no user mode.
- **No memory management.** There are no physical or virtual allocators;
  `meminfo` only reports the map. Device MMIO and ACPI tables go through a
  small fixed mapping window until the V0.3 VMM.
- **Single core.** The second vCPU is never started, and interrupts go to
  the boot CPU only.
- **xAPIC only.** If the firmware left the local APIC in x2APIC mode, the
  kernel panics with an explicit message. ACPI with a MADT, an I/O APIC
  and a bootloader-reported TSC frequency are required.
- **The timer is periodic at 100 Hz.** Calibration under nested
  virtualization can be off by up to about 1 %. Wall time is unaffected,
  because it comes from the TSC.
- **Kernel init is slower: 40 ms against 19 ms in V0.1** (nested KVM). The
  timer calibration and the longer serial boot log account for most of it
  (see [benchmarks](docs/benchmarks.md)).
- **Keyboard support is narrow.** It is a PS/2 US-QWERTY layout. The i8042
  is configured but not reset or self-tested, and the mouse port is
  disabled. There is no USB keyboard support. Arrow keys, function keys,
  the numeric keypad digits and non-ASCII input are ignored.
- **Display support is narrow.** Only 32 bpp framebuffers are supported, and
  only the first framebuffer is used. The console grid is capped at
  240×100 cells.
- **Reboot does not use ACPI.** ACPI reset (FADT) is not implemented.
- **Timings come from the TSC.** QEMU/KVM reports the TSC as not invariant,
  and the kernel warns about it.
- **Tested in QEMU only.** It has not been tested on physical hardware.
- **The toolchain is per-user.** It is built under `/root` in the WSL
  distribution, which is used as root. A non-root user needs to rebuild it or
  point `TOOLCHAIN_DIR` at a copy they can read.

## Documentation

- [docs/architecture.md](docs/architecture.md): subsystems, boundaries, memory layout
- [docs/roadmap.md](docs/roadmap.md): milestone status
- [docs/benchmarks.md](docs/benchmarks.md): methodology and baseline results
- [docs/decisions/](docs/decisions/): architecture decision records
- [CLAUDE.md](Claude.md): engineering guidelines
