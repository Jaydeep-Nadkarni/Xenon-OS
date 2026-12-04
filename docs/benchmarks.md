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
| Wall to prompt | Host | QEMU process start to the shell prompt on serial. Includes QEMU startup, SeaBIOS and Limine. Until 2026-12-04 the harness polled serial output every 10 ms, so earlier figures carry 0–10 ms of polling delay (see the optimization log) |
| Serial echo (2026-12-04+) | Host | `qemu_test.py` only, not `bench.py`: one byte written to QEMU's serial stdin until its echo is read back, from the idle (halted) shell; 50 samples per boot |
| Idle host CPU (V0.2+) | Host | QEMU process user+system CPU time (`/proc/<pid>/stat`) over 3 s while the shell sits at its prompt, as a fraction of one core. Separate boots (`--idle-boots`, default 5) |
| INT round trip (V0.2+) | Kernel (`irqbench`) | `INT 0xF0` to an empty handler and back, through the full stub + dispatcher path; interrupts masked; median of 7 rounds × 1000 |
| LAPIC EOI write (V0.2+) | Kernel (`irqbench`) | One write to the EOI register with nothing in service; same method |
| Allocator cost (V0.3+) | Kernel (`membench`) | Per-operation alloc and free cost for each row: a batch of allocations, then frees in the same order, timed with the TSC; median of 9 rounds per boot. Separate boots (`--mem-boots`, default 3) |

**Statistics:** median, p90 (nearest-rank), min and max over N boots.

**Size:** sum of the `PT_LOAD` segments of `xenon.elf` (`p_filesz` and
`p_memsz`), plus the size of the ELF file itself.

**Memory:** from the kernel's `meminfo` command, which uses the real Limine
memory map and the linker's section symbols.

## Environment (V0.1 baseline 2026-12-02; unchanged for V0.2 and V0.3)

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

## Baseline: V0.3 (2026-12-04)

Same environment as V0.1. Commands: `make BUILD=release bench` (20 boots,
5 idle boots, 3 `membench` boots), plus the A/B runs described below.

### The host was slower on this day

The full release bench gave a kernel-init median of **62.1 ms**, against
39.8 ms recorded for V0.2 the day before. Every phase was slower, not just
the new one, and so was the bootloader (155 → 215 ms), which the kernel has
no part in. To separate host drift from real cost, the V0.2 release build
(commit `adc79c8`) was rebuilt and benchmarked alternately with V0.3 in one
session: 10 boots each, V0.2 → V0.3 → V0.2 → V0.3.

| Release, median | V0.2 run 1 | V0.3 run 1 | V0.2 run 2 | V0.3 run 2 |
|---|---:|---:|---:|---:|
| Kernel init | 54.8 ms | 57.8 ms | 47.6 ms | 60.6 ms |
| ↳ early-log | 5.4 ms | 3.6 ms | 3.7 ms | 4.4 ms |
| ↳ cpu | 13.3 ms | 12.4 ms | 10.4 ms | 12.2 ms |
| ↳ **memory (new)** | — | **11.7 ms** | — | **11.8 ms** |
| ↳ interrupts | 8.3 ms | 8.6 ms | 8.4 ms | 7.6 ms |
| ↳ timer | 7.9 ms | 8.5 ms | 8.2 ms | 8.1 ms |
| ↳ fb-draw | 8.2 ms | 7.2 ms | 8.1 ms | 8.4 ms |
| ↳ log-replay | 1.9 ms | 2.0 ms | 1.8 ms | 2.3 ms |
| ↳ input | 6.1 ms | 4.0 ms | 4.4 ms | 4.1 ms |
| Bootloader | 192.3 ms | 208.4 ms | 162.3 ms | 250.8 ms |

**Reading:** V0.3 adds the memory phase, about 12 ms. The other phases match
V0.2 within run-to-run noise, which is several ms under nested KVM. The rest
of the gap to the 2026-12-03 numbers is the host, since V0.2 itself measured
47.6–54.8 ms on this day.

### Release build (full bench, 20 boots)

| Metric | Median | p90 | Min | Max |
|---|---:|---:|---:|---:|
| Kernel init | 62.1 ms | 69.7 ms | 52.5 ms | 85.0 ms |
| ↳ early-log | 3.4 ms | 6.1 ms | 2.7 ms | 9.2 ms |
| ↳ bootinfo | 0.035 ms | 0.062 ms | 0.022 ms | 0.139 ms |
| ↳ cpu | 12.3 ms | 16.1 ms | 8.6 ms | 27.6 ms |
| ↳ memory (frame allocator, page tables, PAT, CR3 switch, heap, stack switch, reclaim + 6 log lines) | 12.1 ms | 13.9 ms | 9.5 ms | 18.4 ms |
| ↳ interrupts | 8.9 ms | 11.2 ms | 6.7 ms | 12.9 ms |
| ↳ timer | 8.6 ms | 9.7 ms | 7.5 ms | 10.2 ms |
| ↳ fb-draw | 7.7 ms | 9.0 ms | 6.5 ms | 10.4 ms |
| ↳ log-replay | 1.9 ms | 2.7 ms | 1.6 ms | 5.8 ms |
| ↳ input | 4.0 ms | 6.0 ms | 3.0 ms | 10.2 ms |
| Bootloader | 215.0 ms | 249.5 ms | 187.6 ms | 439.7 ms |
| Wall time to prompt | 576.0 ms | 677.3 ms | 499.6 ms | 804.3 ms |
| Idle host CPU (5 boots × 3 s) | 2.7 % | 2.7 % | 2.3 % | 2.7 % |
| INT round trip, `irqbench` | 302 ns | 439 ns | 263 ns | 439 ns |
| LAPIC EOI write, `irqbench` | 7633 ns | 18178 ns | 6086 ns | 18178 ns |

### Allocator cost, `membench` (release, 3 boots)

Per operation, in ns. "med", "min" and "max" are taken over the three boots'
medians.

| Operation | Batch | Alloc med | min | max | Free med | min | max |
|---|---:|---:|---:|---:|---:|---:|---:|
| frame 4 KiB | 4096 | 10.2 | 9.5 | 11.4 | 16.9 | 16.2 | 23.6 |
| frames 2 MiB aligned | 32 | 170.4 | 123.2 | 214.4 | 87.5 | 62.2 | 118.5 |
| kmalloc 16 | 4096 | 5.2 | 5.2 | 7.4 | 5.7 | 5.7 | 10.2 |
| kmalloc 64 | 4096 | 5.7 | 5.6 | 10.4 | 6.6 | 6.4 | 11.6 |
| kmalloc 256 | 4096 | 6.9 | 6.8 | 13.6 | 7.9 | 7.8 | 13.4 |
| kmalloc 1024 | 4096 | 14.9 | 9.8 | 21.9 | 20.8 | 12.7 | 26.4 |
| kmalloc 4000 (whole pages) | 1024 | 18.7 | 15.0 | 20.0 | 29.6 | 19.7 | 52.6 |
| vmm_alloc 16 pages | 16 | 28,904 | 27,849 | 32,176 | 2,337 | 2,270 | 2,461 |

Debug builds are much slower on free, by design: they poison every freed
object and walk the slab's free list to catch double frees.

### Memory overhead (release, fresh boot, from `meminfo`)

| Item | Value |
|---|---:|
| Frames managed | 130,889 (511.3 MiB) |
| Frames in use after boot | 32: 12 page-table frames, 4 frame-bitmap frames (16 KiB), 16 kernel-stack frames (64 KiB) |
| Frame bitmap | 16 KiB for 511 MiB (1 bit per 4 KiB frame, 0.003 %) |
| Direct map | 515.2 MiB with 255 × 2 MiB pages; the rest in 4 KiB pages |
| Bootloader memory reclaimed | 279 frames (1.1 MiB) |
| Kernel virtual area | 20 of 65,536 pages reserved: kernel stack 16 + guard 1, firmware/MMIO 3 |

Slab payload efficiency (one 4 KiB page per slab, header on the page):

| Class | 16 | 32 | 64 | 128 | 256 | 512 | 1024 |
|---|---:|---:|---:|---:|---:|---:|---:|
| Objects per slab | 253 | 126 | 63 | 31 | 15 | 7 | 3 |
| Payload | 98.8 % | 98.4 % | 98.4 % | 96.9 % | 93.8 % | 87.5 % | 75.0 % |

### Image size

| | Release | Debug | V0.2 release |
|---|---:|---:|---:|
| `.text` | 60,331 B | 58,139 B | 38,653 B |
| `.rodata` | 18,520 B | 17,240 B | 13,552 B |
| `.limine_requests` | 784 B | 784 B | 784 B |
| `.data` | 40 B | 40 B | — |
| `.bss` | 124,184 B | 124,312 B | 124,624 B |
| Loaded file bytes (`PT_LOAD` filesz) | 79,675 B | 76,203 B | 52,989 B |
| Loaded memory (`PT_LOAD` memsz) | 203,883 B | 200,539 B | 177,613 B |
| `xenon.elf` on disk | 111,248 B | 376,080 B | 74,592 B |
| ISO | 4,886,528 B | 4,888,576 B | 4,853,760 B |

`.text` grew by 21.7 KiB for the frame allocator, paging, VMM, slab
allocator and the memory diagnostics. `.bss` shrank slightly: the V0.2
mapping window's 8 KiB of page tables is gone, and the kernel virtual area's
8 KiB bitmap took its place.

### Analysis

- **The memory phase costs about 12 ms, not the 1–2 ms first estimated.**
  It prints 6 log lines totalling 520 bytes. At the 10–20 µs per serial
  byte seen in earlier baselines, that is roughly 5–10 ms. This is an
  estimate from the per-byte cost, not a separate measurement. The rest
  is not broken down yet: building the page tables, programming the PAT
  (two `WBINVD` and a `WRMSR`, all VM exits), the pre-switch translation
  check, the CR3 switch and the reclaim. A per-step breakdown is the first
  thing to measure if boot time becomes a target.
- **Allocation is cheap where it matters.** A 4 KiB frame costs about 10 ns
  and a small `kmalloc` 5–7 ns. Both stay well below one nested VM exit
  (several µs).
- **`vmm_alloc` is dominated by zeroing.** 16 pages take about 29 µs, or
  1.8 µs per page. `memset` in `kernel/lib/string.c` stores one byte at a
  time, so zeroing 64 KiB is 65,536 stores, roughly 26 µs at 2.5 GHz. That
  is an inference from the code and the totals, not a separate measurement.
  A word-sized or `rep stosq` `memset` (no SSE in the kernel) is the obvious
  candidate. Benchmark it before changing it.
- **Aligned 2 MiB runs are the slowest frame path,** at 123–214 ns per
  run. The bitmap search rounds each candidate up to the alignment, scans
  the 512-frame run for a used frame, and resumes after the first one it
  finds, so the cost depends on where free memory lies. This is the case a
  buddy allocator would improve, if a workload needs it.
- **Idle CPU, INT round trip and EOI cost are unchanged** from V0.2 within
  noise.

## Baseline: V0.2 (2026-12-03; 20 boots + 5 idle boots per configuration)

Same environment as V0.1 (below). Commands: `make BUILD=release bench`,
`make bench`.

### Release build

| Metric | Median | p90 | Min | Max | V0.1 median |
|---|---:|---:|---:|---:|---:|
| Kernel init | 39.8 ms | 42.6 ms | 33.7 ms | 45.7 ms | 19.0 ms |
| ↳ early-log | 2.7 ms | 3.5 ms | 2.2 ms | 4.9 ms | 3.2 ms |
| ↳ bootinfo | 0.023 ms | 0.030 ms | 0.018 ms | 0.044 ms | 0.024 ms |
| ↳ cpu (GDT/TSS/IDT, CPU checks, clock, memory summary + log lines) | 10.0 ms | 11.4 ms | 7.6 ms | 13.0 ms | 7.0 ms |
| ↳ interrupts (window, ACPI, MADT, PIC, LAPIC, I/O APIC + log lines) | 7.2 ms | 8.2 ms | 5.4 ms | 10.4 ms | — |
| ↳ timer (LAPIC calibration, 3 × 2 ms, + log line) | 8.0 ms | 8.6 ms | 7.4 ms | 9.5 ms | — |
| ↳ fb-draw | 5.9 ms | 6.6 ms | 5.4 ms | 7.6 ms | 6.1 ms |
| ↳ log-replay | 1.5 ms | 1.6 ms | 1.1 ms | 3.1 ms | 1.4 ms |
| ↳ input (i8042 config, IRQ 1 + IRQ 4 routing + log lines) | 3.2 ms | 3.8 ms | 2.8 ms | 4.9 ms | 0.9 ms |
| Bootloader | 155.4 ms | 164.5 ms | 132.1 ms | 364.3 ms | 161.7 ms |
| Wall time to prompt | 486.8 ms | 508.8 ms | 440.2 ms | 678.6 ms | 479.5 ms |
| **Idle host CPU** (5 boots × 3 s) | **2.7 %** | 3.0 % | 2.0 % | 3.0 % | **100 %** |
| INT round trip, `irqbench` (5 boots) | 326 ns | 444 ns | 213 ns | 444 ns | — |
| LAPIC EOI write, `irqbench` (5 boots) | 6409 ns | 7359 ns | 5700 ns | 7359 ns | — |

The V0.1 idle figure was measured the same way on the saved V0.1 release
ISO: 100.0 %, 100.0 % and 99.6 % on three boots. V0.2 on the same three-boot
method gave 2.3 % each time.

### Debug build

| Metric | Median | p90 | Min | Max |
|---|---:|---:|---:|---:|
| Kernel init | 39.8 ms | 44.2 ms | 37.7 ms | 47.9 ms |
| Bootloader | 159.2 ms | 188.6 ms | 139.9 ms | 207.7 ms |
| Wall time to prompt | 493.0 ms | 552.4 ms | 455.5 ms | 609.9 ms |
| Idle host CPU | 2.3 % | 2.7 % | 2.3 % | 2.7 % |
| INT round trip | 233 ns | 308 ns | 217 ns | 308 ns |
| LAPIC EOI write | 5918 ns | 6592 ns | 5048 ns | 6592 ns |

### Timer accuracy

- **Calibrated rate:** KVM's LAPIC timer runs from a nominal 1 GHz clock, so
  62,500 kHz after the divide-by-16. Eight release boots with 2 ms windows
  measured 62,508–62,521 kHz on seven boots and 62,892 kHz (+0.6 %) on one.
  Sample spreads were 104–5,967 ppm.
- **Window size experiment.** The same eight-boot test with 1 ms windows gave
  62,382–62,617 kHz, with spreads up to 15,955 ppm. Hence the 2 ms windows,
  at a cost of 3 ms more boot time.
- **Tick rate against the TSC** (integration test, ticks over about 4 s
  compared with TSC time):

  | Build | BIOS | UEFI |
  |---|---:|---:|
  | Release | 0.9967 | 0.9934 |
  | Debug | 1.0000 | 0.9918 |

  Wall time comes from the TSC, so this affects only the tick heartbeat.

### Image size

| | Release | Debug | V0.1 release |
|---|---:|---:|---:|
| `.text` | 38,653 B | 37,597 B | 21,143 B |
| `.rodata` | 13,552 B | 12,496 B | 7,920 B |
| `.limine_requests` | 784 B | 784 B | 720 B |
| `.bss` | 124,624 B | 124,752 B | 65,171 B |
| Loaded file bytes (`PT_LOAD` filesz) | 52,989 B | 50,877 B | 29,783 B |
| Loaded memory (`PT_LOAD` memsz) | 177,613 B | 175,629 B | 94,954 B |
| `xenon.elf` on disk | 74,592 B | 253,160 B | 47,496 B |
| ISO | 4,853,760 B | 4,855,808 B | 4,827,136 B |

**Text growth.** `.text` includes 4 KiB of interrupt stubs (256 × 16 B).

**`.bss` growth (+59 KiB):**
- IST stacks: 32 KiB.
- Physical-mapping window page tables: 8 KiB.
- Vector table: 8 KiB.
- IDT: 4 KiB.
- MADT copy: about 1.5 KiB.
- Exception dump buffer and input rings: about 1.5 KiB.

### Analysis

- **Idle CPU is the intended win.** The polled V0.1 shell kept one host core
  at 100 %. V0.2 halts between interrupts. What remains, about 2–3 % of a
  core, is QEMU's own overhead plus 100 timer interrupts per second.
- **Kernel init doubled (+20.8 ms median),** for two causes:
  - The timer calibration takes 6 ms by design (3 × 2 ms).
  - The boot log grew by 12 lines, 758 bytes, about 710 of them new. At
    about 10 µs per serial byte under nested KVM (V0.1 analysis), that
    accounts for roughly 7 ms. This is an estimate from the measured
    per-byte cost, not a separate measurement.
  - The remainder is the framebuffer drawing those lines, i8042
    configuration polling, and port I/O to the PIC.
  
  On real hardware the serial cost is wire-bound instead (about 87 µs per
  byte at 115200 baud).
- **The EOI write is about 20× a whole software-interrupt round trip.** An
  xAPIC EOI is an MMIO write, so every one is a nested VM exit (5–7 µs). At
  100 Hz this costs about 0.06 % of a CPU. It matters only once interrupt
  rates are high. It makes x2APIC (an MSR write, often accelerated) the first
  candidate to measure, not to assume.
- **Not measured:** hardware interrupt latency (device assertion → handler).
  It needs an external reference, such as a self-IPI or a timestamped
  one-shot timer, and is planned with the scheduler work.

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

### 2026-12-04 — Serial input "latency" was a harness artefact

**Observation.** During V0.3, typed serial input seemed to be echoed about
10 ms late, one timer tick, on both V0.2 and V0.3 builds. That would mean
the COM1 interrupt was not waking the halted CPU, and input was picked up
only on the next tick.

**Method.** A probe timestamped each chunk of QEMU's serial output as the
reader thread received it. It sent single bytes to the idle shell and timed
their echo: `a` echoes 1 byte, DEL echoes `\b \b`. Arrival times were spread
across the 10 ms tick. In the same VM it also timed the `a` echo through
`QemuVM.wait_for`, the way the original observation was made. It also timed
PS/2 input through QMP `send-key`, and a bare QMP round trip as a host floor.

| Build | Serial `a` → echo (200) | Serial DEL → `\b \b` (200) | Same `a`, via `wait_for` (40) | PS/2 `a` via QMP (60) | QMP round trip alone (50) |
|---|---:|---:|---:|---:|---:|
| Release | 0.57 ms (p90 1.36, max 2.01) | 0.75 ms | **10.38 ms** (min 10.20) | 1.05 ms | 0.29 ms |
| Debug | 0.51 ms (p90 1.29, max 1.99) | 0.65 ms | **10.36 ms** (min 10.18) | 2.12 ms | 0.61 ms |

Values are medians unless noted; the sample count is in brackets. An earlier
release run gave 0.71 ms for serial. `irqinfo` counted about one COM1
interrupt per byte sent (405 for about 408 bytes).

**Cause.** The cause was `QemuVM.wait_for` in `scripts/xenon_qemu.py`. It
checked the output, then slept 10 ms between checks. The echo takes about
0.6 ms, so the first check always missed it and the second came 10 ms
later. The kernel was never involved: the COM1 IRQ wakes the halted CPU at
once.

**Change (test harness only, no kernel change).**
- The reader thread now signals a condition variable on every chunk and at
  EOF, and `wait_for` waits on it.
- A latency measured through `wait_for` now includes only the wake-up of a
  Python thread.
- Every `vm.command()` in the test suite also returns up to 10 ms sooner.
- `bench.py`'s "wall to prompt" loses the same 0–10 ms polling delay, so it
  reads about 5 ms lower on average than in earlier baselines.

**Regression check.** `qemu_test.py` now measures the serial echo on BIOS
and UEFI, with 50 samples each, and fails if the median is 3 ms or more. If
input were noticed only on timer ticks, the latency would spread over 0–10
ms, with a median of about 5 ms. On the first run it measured 0.96 ms (BIOS)
and 1.16 ms (UEFI) in release, and 1.19 ms (UEFI) in debug. These are higher
than the probe's figures because they include the harness's own thread
wake-up and regex match.

**Not measured:** latency on physical hardware, where one byte at 115200
baud takes about 87 µs on the wire each way.
