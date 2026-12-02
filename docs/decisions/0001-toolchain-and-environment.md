# 0001 — Toolchain and development environment

**Status:** accepted (V0.1, 2026-12-02)

## Context
XENON OS is developed on Windows 11. The project guidelines call for an
x86_64-elf GCC cross-compiler, GNU Make, QEMU and GDB inside WSL2 Ubuntu. The
build has to be reproducible.

## Decision

- **WSL2 distribution: Ubuntu 24.04 LTS.** It is installed with
  `wsl --install -d Ubuntu-24.04 --no-launch` and provisioned as root, so no
  interactive account setup is needed. Host packages are listed in
  `scripts/setup-wsl.sh`.
- **Cross toolchain: binutils 2.46.1 and GCC 15.3.0, built from source** by
  `scripts/build-toolchain.sh`.
  - The source tarballs were GPG-verified against the GNU keyring when the
    pins were chosen. Their SHA-256 sums are pinned in
    `scripts/toolchain.sha256` and checked on every build.
  - GCC is built for C only, `--without-headers`.
  - libgcc gets an extra `no-red-zone` multilib (the standard OSDev
    `t-x86_64-elf` patch), so libgcc is safe to link into a kernel that takes
    interrupts on its own stack.
  - Default install prefix: `$HOME/opt/xenon-cross`.
- **Point releases over the newest series.** binutils 2.47 and GCC 16.2 were
  available, but the pins are mature point releases of the previous series.
- **Builds run inside WSL against the Windows-drive checkout**
  (`/mnt/d/...`). The kernel is small enough that drvfs overhead does not
  matter. The toolchain build itself runs on the Linux filesystem for speed.
- **Make uses relative paths only,** because the repository path contains a
  space.

## Consequences

- **First-time setup takes a while.** It needs network access and roughly
  15–30 minutes for the toolchain build.
- **The toolchain belongs to root.** It lives under `/root`. Building as a
  different WSL user means rebuilding the toolchain or setting
  `TOOLCHAIN_DIR`.
- **QEMU windows go through WSLg** (the `qemu-system-gui` package provides
  the GTK UI). Headless runs and tests need no display.
