# XENON OS — Security review

## Review of 2026-12-04 (V0.3, branch `V1.3/Security`)

### Scope and threat model

At V0.3 there is no user mode, no network and no storage. The kernel's
untrusted inputs are:

| Input | Where it enters |
|---|---|
| Limine responses: memory map, HHDM, framebuffer, kernel address, RSDP, strings | `kernel/core/bootinfo.c` |
| ACPI tables (RSDP, RSDT/XSDT, MADT) from firmware | `kernel/core/acpi.c`, `kernel/core/madt.c` |
| Device addresses taken from those tables | `ioapic.c`, `lapic.c` via `physmap_map` |
| Bytes typed on COM1 and the PS/2 keyboard | IRQ handlers → rings → `line_editor.c` → `shell.c` |
| Downloaded build inputs (Limine, binutils, GCC) | `scripts/fetch-limine.sh`, `scripts/build-toolchain.sh` |

The review also covered the size and overflow arithmetic of the V0.3
allocators (`pmm.c`, `vmm.c`, `slab.c`, `mm.c`), the formatter used for
every log line (`format.c`), and the exception dump path.

### Findings fixed

| # | Severity | Finding | Fix |
|---|---|---|---|
| 1 | High | `physmap_map(PHYSMAP_MMIO)` mapped any physical address as writable and uncached. The I/O APIC address comes from the firmware's MADT, so a bad table could make the kernel create a writable alias of its own code or page tables (bypassing W^X), with a memory type that conflicts with the direct map. `ioapic_init` then writes through that mapping. | Device mappings that overlap RAM in the memory map (`MEMMAP_RAM_TYPES`) are refused with a warning; the caller panics with a specific message. `vmm.c` |
| 2 | Medium | `pmm_plan` put the frame bitmap in the first usable region large enough, without checking whether another entry overlapped it. `pmm_init` fills the bitmap before marking any region, so on a memory map whose usable entry overlaps the kernel image the bitmap landed on the kernel (demonstrated by a unit test: `0x100000`). | The bitmap is placed only where no other entry claims a frame. `pmm.c` |
| 3 | Medium | `map_direct` mapped every usable range in full. On such a malformed map, frames of the kernel image got a writable direct-map alias, breaking W^X. | Pages any non-RAM entry claims are left out of the direct map ("reserved wins", as in the frame allocator). `vmm.c` |
| 4 | Low | `pmm_free` refused frame 0 and the bitmap's own frames only in strict (debug) mode. In release builds a stray free succeeded and could later hand out frame 0 (the "no frame" value) or the bitmap. | That O(1) check now runs in every build. `pmm.c` |
| 5 | Low | `ksnprintf` negated a `*` width of `INT_MIN` (signed overflow, undefined behaviour) and did not bound `*` widths. | `*` widths are clamped like literal widths. `format.c` |

Findings 2–4 need a malformed memory map or a kernel bug to trigger; the
memory map is still treated as untrusted (CLAUDE.md §10), and bootinfo only
warns about overlapping entries, so the allocators must not assume a
well-formed map.

The range checks behind fixes 1–3 are two pure helpers in
`kernel/core/memmap.c`, `memmap_overlaps()` and `memmap_next_clear()`, so
they are unit-tested on the host under ASan and UBSan.

### Verification

- Unit tests: memmap 29 → 62 checks, pmm 97 → 118, format 88 → 96; all
  suites pass.
- The new tests fail against the code before the fixes: 12 failures in
  `test_pmm` (bitmap placed on the kernel image; frame 0 and the bitmap
  freed), and a UBSan abort in `test_format` (`INT_MIN` negation).
- No change on well-formed maps: the release builds before the fixes
  (`76892b7`) and after were booted in the same QEMU configuration. The
  direct map and the frame counts are identical (BIOS: 515.2 MiB in
  255 × 2 MiB pages, 130,889 frames managed and 130,857 free; UEFI:
  509.5 MiB in 246 × 2 MiB pages, 129,419 managed and 129,378 free), and no
  device mapping is refused. Under UEFI the count of frames reclaimed from
  the bootloader varies from boot to boot in both builds (9,743–9,746),
  because the firmware's memory map shifts by a page; the managed and free
  counts do not.
- Verification gate passed: `make clean && make`, `make test` (unit and
  108/108 integration checks), and the release build with 108/108
  integration checks.
- **Not tested end to end:** QEMU cannot be given a malformed MADT or
  memory map without a custom firmware, so fixes 1 and 3 are covered by
  unit tests of their helpers and by review, not by an integration test.

### Reviewed and found sound

- **Bootloader data** (`bootinfo.c`): every response pointer is checked
  against the higher half and HHDM, counts are bounded, sizes are
  overflow-checked, strings are copied with a length limit and made
  printable.
- **ACPI and MADT parsing**: every table length is bounded before mapping,
  checksums are verified, entries are length-checked against the table and
  must be at least 2 bytes (so parsing always advances), and result arrays
  report truncation instead of overflowing.
- **Framebuffer**: dimensions are bounded, `pitch >= width * 4` is
  required, the size is overflow-checked, and every draw is clipped.
- **Input path**: the interrupt handlers only push into fixed rings that
  drop and count on overflow; the line editor accepts printable ASCII only
  and checks capacity before every write; the tokenizer bounds `argv`.
- **Allocators**: `kmalloc` sizes are bounded by `KMALLOC_MAX` before any
  arithmetic; `vmm_alloc`, `vmm_free`, `physmap_unmap` and `pmm_free`
  validate ranges and panic on foreign pointers; slab frees validate the
  page magic, owning cache and object boundary.
- **Build inputs**: Limine and the toolchain sources are verified against
  pinned SHA-256 checksums before extraction; downloads go to a `.part`
  file first, and a mismatch deletes the cached file.

### Recommendations (not done: later milestones or need measurement)

- **Before user mode (V0.6):** enable SMEP, SMAP and UMIP (CR4 is `0x20`
  today); zero frames and heap memory before they can reach user space
  (frees do not scrub); set the global bit only on kernel mappings.
- **Stack protector:** the kernel builds with `-fno-stack-protector`.
  `-fstack-protector-strong` needs a `__stack_chk_guard` seeded at boot and
  a `__stack_chk_fail` that panics; measure its cost with `membench` and
  the boot benchmark first.
- **Slab free-list hardening:** free-list links are stored in plain form
  inside free objects. Encoding them (for example XOR with a per-cache
  secret and the address) would make heap corruption harder to exploit.
  This matters once untrusted code can influence kernel allocations.
- **Diagnostic shell commands:** `panic`, `fault` and `reboot` let anyone
  at the console stop the machine, in release builds too. That is fine for
  a development kernel on a serial console; gate them before any
  multi-user use.
- **KASLR:** the kernel and HHDM sit at fixed, printed addresses (`info`).
  Irrelevant without user mode; revisit with V0.6.
