# XENON OS — Benchmarks

> **Every number below was measured in QEMU on one development laptop.**
> QEMU timings, especially under nested virtualization (QEMU/KVM inside
> WSL2, which itself runs under Hyper-V), do **not** predict physical-hardware
> performance. They are a regression baseline for this setup only.

## Methodology

**Tool:** `make bench` (`scripts/bench.py`). It runs N unattended boots of
the ISO and records:

| Metric | Source | What it covers |
|---|---|---|
| Kernel init | Kernel | TSC at `_start`'s first instruction to just before "successfully booted", converted with Limine's TSC frequency |
| Init phases | Kernel | The same interval, split at phase boundaries (see `kernel/core/main.c`) |
| Bootloader | Limine performance response | `exec_usec − init_usec`: Limine init to kernel entry |
| Wall to prompt | Host | QEMU process start to the shell prompt on serial. Includes QEMU startup, SeaBIOS and Limine |

**Statistics:** median, p90 (nearest-rank), min and max over N boots.

**Size:** sum of the `PT_LOAD` segments of `xenon.elf` (`p_filesz` and
`p_memsz`), plus the size of the ELF file itself.

**Memory:** from the kernel's `meminfo` command, which uses the real Limine
memory map and the linker's section symbols.

## Environment (baseline 2026-12-02)

| Item | Value |
|---|---|
| Host CPU | 12th Gen Intel Core i3-1215U |
| Host OS | Windows 11 (10.0.26200), WSL 2.5.10, WSL kernel 6.6.87.2 |
| Linux | Ubuntu 24.04.5 LTS (WSL2) |
| QEMU | 8.2.2 (Ubuntu 1:8.2.2+ds-0ubuntu1.18), `-accel kvm -cpu host` (nested) |
| VM | q35, 2 vCPU, 512 MiB, SeaBIOS, std VGA 1280×800×32 |
| Bootloader | Limine 12.11.3, base revision 6 |
| Compiler | x86_64-elf-gcc 15.3.0, binutils 2.46.1 |
| Release flags | `-O2`, freestanding, no SSE, `-mcmodel=kernel`, `--gc-sections` |
| Debug flags | `-Og -g`, otherwise identical |

## Baseline: V0.1 (20 boots per configuration)

### Release build

| Metric | Median | p90 | Min | Max |
|---|---:|---:|---:|---:|
| Kernel init | 19.0 ms | 24.6 ms | 15.7 ms | 27.2 ms |
| ↳ early-log (UART init + first 3 log lines) | 3.2 ms | 4.7 ms | 1.9 ms | 7.8 ms |
| ↳ bootinfo (validate all responses) | 0.024 ms | 0.030 ms | 0.018 ms | 0.032 ms |
| ↳ cpu (CPUID, CR/MSR checks, clock, mem summary + log lines) | 7.0 ms | 8.5 ms | 5.2 ms | 11.9 ms |
| ↳ fb-draw (splash + console clear, 1280×800) | 6.1 ms | 6.8 ms | 5.1 ms | 9.5 ms |
| ↳ log-replay (early log onto the screen) | 1.4 ms | 1.6 ms | 1.1 ms | 3.5 ms |
| ↳ input (i8042 detection + log line) | 0.9 ms | 1.2 ms | 0.7 ms | 4.4 ms |
| Bootloader (Limine init → kernel entry) | 161.7 ms | 201.3 ms | 136.7 ms | 270.8 ms |
| Wall time, QEMU start → prompt | 479.5 ms | 590.6 ms | 426.1 ms | 850.6 ms |

### Debug build

| Metric | Median | p90 | Min | Max |
|---|---:|---:|---:|---:|
| Kernel init | 20.6 ms | 31.1 ms | 16.7 ms | 44.2 ms |
| Bootloader | 194.6 ms | 364.6 ms | 140.6 ms | 1265.9 ms |
| Wall time to prompt | 526.2 ms | 742.5 ms | 410.1 ms | 2044.5 ms |

### Image size

| | Release | Debug |
|---|---:|---:|
| `.text` | 21,143 B | 19,891 B |
| `.rodata` | 7,920 B | 7,088 B |
| `.limine_requests` | 720 B | 720 B |
| `.bss` | 65,171 B | 65,171 B |
| Loaded file bytes (`PT_LOAD` filesz) | 29,783 B | 27,699 B |
| Loaded memory (`PT_LOAD` memsz) | 94,954 B | 92,870 B |
| `xenon.elf` on disk | 47,496 B | 146,656 B (debug info) |
| ISO (includes Limine for BIOS and UEFI) | 4,827,136 B | 4,825,088 B |

The release `.text` is larger than debug because `-O2` inlines more. 63.6 KiB
of `.bss` is static console and boot-info state:
- the fbcon cell grid: 47 KiB;
- the memory-map copy: 12 KiB;
- the early log buffer: 4 KiB.

### Initial memory usage (release, from `meminfo`)

| Item | Size |
|---|---:|
| Kernel image as loaded (all sections, page-aligned region) | 99.6 KiB (Limine reports 100 KiB "Kernel and modules") |
| Bootloader-reclaimable (Limine structures, page tables, 64 KiB kernel stack) | 1.0 MiB |
| Dynamic allocations by the kernel | 0 B (no allocator yet) |
| Usable RAM reported | 510.4 MiB of the 512 MiB VM (BIOS) |

## Analysis

- **Serial I/O dominated kernel init in the first baseline.** Every UART port
  access is a VM exit, and nested exits are expensive: about 20 µs per byte
  was observed, at two port accesses per byte.
- **The fb-draw phase is not dominated by pixel writes.** Removing a
  redundant second clear of the console region (≈0.85 M pixel writes) barely
  changed it (5.9 → 5.7 ms median). The remaining cost is probably the first
  touch of the 4 MiB framebuffer mapping under nested virtualization. This is
  an inference, not a measurement.
- **The bootloader phase and wall time are mostly outside the kernel.** They
  are dominated by SeaBIOS and Limine reading the ISO through emulated CD-ROM
  BIOS calls, and they vary widely from run to run.

## Optimization log

### 2026-12-02 — UART FIFO burst transmit; single framebuffer fill

**Change 1: UART burst transmit.**
- Before: poll LSR.THRE before every byte.
- After: when the 16550A FIFO is detected (IIR[7:6] = 11), write up to 16
  bytes per THRE observation. This is valid because THRE in FIFO mode means
  the whole transmit FIFO is empty. Without a FIFO it falls back to one byte
  per poll.

**Change 2: single framebuffer fill.**
- The splash fills only its header band; the console clears the area below
  it.
- Before, the whole screen was filled and then the console region was filled
  again.

Release build, 10 boots each, same environment:

| Metric (median) | Before | After | Δ |
|---|---:|---:|---:|
| Kernel init | 24.9 ms | 18.5 ms | −26 % |
| early-log | 4.0 ms | 2.8 ms | −31 % |
| cpu (mostly log output) | 11.0 ms | 7.2 ms | −35 % |
| fb-draw | 5.9 ms | 5.7 ms | ≈ noise |
| log-replay | 2.0 ms | 1.4 ms | −32 % |
| input | 1.5 ms | 0.9 ms | −36 % |

**Verification:** after the change, all 34 integration checks pass in both
debug and release.

**Not yet measured:** behaviour on physical hardware, where the UART really
transmits at 115200 baud (≈87 µs per byte). There, serial logging would be
wire-limited no matter how it is polled.
