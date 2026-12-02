# 0002 — Limine 12.11.3, base revision 6

**Status:** accepted (V0.1, 2026-12-02)

## Context
The project uses the Limine bootloader. Limine's development moved back from
Codeberg to GitHub in April 2026, and the Codeberg repositories are stale:
their newest binary release is 11.2.1. Since 12.x, binary releases ship as
GitHub release assets (`limine-binary.tar.xz`) rather than `-binary` git
branches. The protocol header now lives in its own repository,
`limine-protocol`.

## Decision

- **Bootloader:** Limine **12.11.3**, the latest point release, published
  2026-11-28. `scripts/fetch-limine.sh` downloads `limine-binary.tar.xz` from
  the GitHub release and verifies the release asset's SHA-256
  (`db529e27…6d30e6`). It then builds the bundled `limine` host tool, which
  `bios-install` needs.
- **Protocol header:** `kernel/include/limine.h` is vendored, unmodified, from
  `Limine-Bootloader/limine-protocol` commit `877c2d4c` (2026-11-14). It is
  0BSD-licensed.
- **Base revision 6,** the newest. The kernel panics if the bootloader does
  not honour it. Among the guarantees it relies on:
  - restrictive HHDM, with only RAM-like regions mapped;
  - defined CR0, CR4 and EFER state, with SSE off and NX on;
  - masked LAPIC LVT entries and I/O APIC redirection entries;
  - IOMMUs disabled.
- **Image:** a hybrid BIOS+UEFI ISO built with `xorriso` plus
  `limine bios-install`, following Limine's USAGE.md.
  - `limine.conf` sets `timeout: 0` (no menu) and `quiet: yes`.
  - `BOOTX64.EFI` and `BOOTIA32.EFI` are both included.
- **Requests used:**
  - stack size (64 KiB)
  - bootloader info
  - firmware type
  - HHDM
  - framebuffer
  - memory map
  - executable address
  - date at boot
  - bootloader performance
  - TSC frequency

## Consequences

- **First build needs network access.** The binary release is downloaded
  then, and cached under `~/.cache/xenon`.
- **Upgrading Limine** means bumping the version and hash in
  `fetch-limine.sh` and `Makefile`, re-vendoring `limine.h`, and re-running
  `make test`.
- **The Limine dependency is contained.** Only `kernel/core/bootinfo.c`
  includes `limine.h`.
