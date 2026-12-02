#!/usr/bin/env bash
# XENON OS — build the pinned x86_64-elf cross toolchain (binutils + GCC, C only).
#
# Usage: scripts/build-toolchain.sh [PREFIX]
#   PREFIX defaults to $HOME/opt/xenon-cross. Add $PREFIX/bin to PATH afterwards,
#   or pass CROSS_PREFIX=$PREFIX/bin/x86_64-elf- to make.
#
# Sources are downloaded from ftp.gnu.org and verified against the pinned
# SHA-256 checksums below. The build happens outside the repository (in
# $PREFIX/../xenon-cross-build) so it stays fast on WSL (avoid /mnt/* paths).
set -euo pipefail

BINUTILS_VERSION=2.46.1
GCC_VERSION=15.3.0
TARGET=x86_64-elf

PREFIX="${1:-$HOME/opt/xenon-cross}"
BUILD_ROOT="$(dirname "$PREFIX")/xenon-cross-build"
JOBS="$(nproc)"

BINUTILS_TARBALL="binutils-${BINUTILS_VERSION}.tar.xz"
GCC_TARBALL="gcc-${GCC_VERSION}.tar.xz"
BINUTILS_URL="https://ftp.gnu.org/gnu/binutils/${BINUTILS_TARBALL}"
GCC_URL="https://ftp.gnu.org/gnu/gcc/gcc-${GCC_VERSION}/${GCC_TARBALL}"

# shellcheck source=toolchain.sha256
SUMS_FILE="$(cd "$(dirname "$0")" && pwd)/toolchain.sha256"

die() { echo "build-toolchain.sh: error: $*" >&2; exit 1; }

for tool in curl tar make gcc g++ sha256sum bison flex makeinfo; do
    command -v "$tool" >/dev/null || die "missing host tool '$tool' (run scripts/setup-wsl.sh)"
done
[[ -f "$SUMS_FILE" ]] || die "checksum file not found: $SUMS_FILE"

mkdir -p "$BUILD_ROOT" "$PREFIX"
cd "$BUILD_ROOT"

fetch() {
    local url="$1" file="$2"
    if [[ ! -f "$file" ]]; then
        echo ">> downloading $file"
        curl -fL --retry 3 -o "$file.part" "$url"
        mv "$file.part" "$file"
    fi
}

fetch "$BINUTILS_URL" "$BINUTILS_TARBALL"
fetch "$GCC_URL" "$GCC_TARBALL"

echo ">> verifying checksums"
sed 's/\r$//' "$SUMS_FILE" | sha256sum -c - || die "checksum mismatch"

export PATH="$PREFIX/bin:$PATH"

if [[ ! -x "$PREFIX/bin/${TARGET}-ld" ]]; then
    echo ">> building binutils ${BINUTILS_VERSION}"
    rm -rf "binutils-${BINUTILS_VERSION}" build-binutils
    tar xf "$BINUTILS_TARBALL"
    mkdir build-binutils
    (cd build-binutils &&
        "../binutils-${BINUTILS_VERSION}/configure" \
            --target="$TARGET" --prefix="$PREFIX" \
            --with-sysroot --disable-nls --disable-werror \
            --disable-gdb --disable-sim &&
        make -j"$JOBS" && make install)
fi

if [[ ! -x "$PREFIX/bin/${TARGET}-gcc" ]]; then
    echo ">> building gcc ${GCC_VERSION} (C only)"
    rm -rf "gcc-${GCC_VERSION}" build-gcc
    tar xf "$GCC_TARBALL"
    mkdir build-gcc
    # libgcc is built with -mno-red-zone so it is safe to link into a kernel
    # that takes interrupts on the kernel stack. The multilib config file
    # t-x86_64-elf adds an m64/no-red-zone variant (standard OSDev procedure).
    cat > "gcc-${GCC_VERSION}/gcc/config/i386/t-x86_64-elf" <<'EOF'
MULTILIB_OPTIONS += mno-red-zone
MULTILIB_DIRNAMES += no-red-zone
EOF
    sed -i '/^x86_64-\*-elf\*)/{n;s|tm_file="\${tm_file}|tmake_file="${tmake_file} i386/t-x86_64-elf"\n\ttm_file="${tm_file}|}' \
        "gcc-${GCC_VERSION}/gcc/config.gcc"
    grep -q 'i386/t-x86_64-elf' "gcc-${GCC_VERSION}/gcc/config.gcc" ||
        die "failed to patch config.gcc for the no-red-zone multilib"
    (cd build-gcc &&
        "../gcc-${GCC_VERSION}/configure" \
            --target="$TARGET" --prefix="$PREFIX" \
            --disable-nls --enable-languages=c --without-headers \
            --disable-hosted-libstdcxx --disable-libssp &&
        make -j"$JOBS" all-gcc && make -j"$JOBS" all-target-libgcc &&
        make install-gcc && make install-target-libgcc)
fi

"$PREFIX/bin/${TARGET}-gcc" --version | head -n1
"$PREFIX/bin/${TARGET}-ld" --version | head -n1
echo ">> toolchain ready in $PREFIX/bin"
