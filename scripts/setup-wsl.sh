#!/usr/bin/env bash
# XENON OS — host package setup for WSL2 Ubuntu 24.04 (also works on native Ubuntu/Debian).
#
# Installs everything needed to build the cross toolchain, the kernel, the
# bootable ISO, and to run/debug it in QEMU. Must run as root (or via sudo).
set -euo pipefail

if [[ $EUID -ne 0 ]]; then
    echo "setup-wsl.sh: must be run as root (try: sudo $0)" >&2
    exit 1
fi

export DEBIAN_FRONTEND=noninteractive

PACKAGES=(
    # Cross-toolchain build dependencies (binutils + GCC from source)
    build-essential bison flex texinfo
    libgmp-dev libmpc-dev libmpfr-dev
    # Fetching sources and Limine
    curl ca-certificates git xz-utils
    # Image creation
    xorriso mtools
    # Emulation and debugging (qemu-system-gui provides the GTK display used
    # through WSLg; ovmf provides UEFI firmware)
    qemu-system-x86 qemu-system-gui qemu-utils ovmf gdb
    # Test/benchmark scripts and font generation
    python3
    # Misc build utilities
    make file
)

apt-get update
apt-get install -y --no-install-recommends "${PACKAGES[@]}"

echo "setup-wsl.sh: host packages installed."
