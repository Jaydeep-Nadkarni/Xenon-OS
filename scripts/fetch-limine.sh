#!/usr/bin/env bash
# XENON OS — fetch the pinned Limine binary release and build its host tool.
#
# Usage: scripts/fetch-limine.sh <destination-dir>
#
# Downloads limine-binary.tar.xz for the pinned version from the official
# GitHub release, verifies its SHA-256 (as published by GitHub for the release
# asset), extracts it into <destination-dir> and builds the `limine` host
# utility (needed for `limine bios-install`).
set -euo pipefail

LIMINE_VERSION=12.11.3
LIMINE_SHA256=db529e27919dfac716e59992fedc7930271debc86eb584461ebea59c6ad07b7b
LIMINE_URL="https://github.com/Limine-Bootloader/Limine/releases/download/v${LIMINE_VERSION}/limine-binary.tar.xz"

die() { echo "fetch-limine.sh: error: $*" >&2; exit 1; }

[[ $# -eq 1 ]] || die "usage: $0 <destination-dir>"
DEST="$1"

for tool in curl tar sha256sum make cc; do
    command -v "$tool" >/dev/null || die "missing host tool '$tool' (run scripts/setup-wsl.sh)"
done

CACHE="${XENON_CACHE:-$HOME/.cache/xenon}"
TARBALL="$CACHE/limine-binary-${LIMINE_VERSION}.tar.xz"
mkdir -p "$CACHE"

if [[ ! -f "$TARBALL" ]]; then
    echo ">> downloading Limine ${LIMINE_VERSION}"
    curl -fL --retry 3 -o "$TARBALL.part" "$LIMINE_URL"
    mv "$TARBALL.part" "$TARBALL"
fi

echo "${LIMINE_SHA256}  ${TARBALL}" | sha256sum -c --quiet - ||
    { rm -f "$TARBALL"; die "checksum mismatch for $TARBALL (deleted; re-run to retry)"; }

rm -rf "$DEST"
mkdir -p "$DEST"
tar -xJf "$TARBALL" -C "$DEST" --strip-components=1

for f in limine-bios.sys limine-bios-cd.bin limine-uefi-cd.bin BOOTX64.EFI BOOTIA32.EFI limine.c; do
    [[ -f "$DEST/$f" ]] || die "Limine release is missing expected file '$f'"
done

echo ">> building limine host utility"
make -C "$DEST" >/dev/null
[[ -x "$DEST/limine" ]] || die "failed to build the limine host utility"

echo "$LIMINE_VERSION" > "$DEST/.xenon-limine-version"
echo ">> Limine ${LIMINE_VERSION} ready in $DEST"
