#!/usr/bin/env bash
set -euo pipefail

LLVM_VERSION="${LLVM_VERSION:-23.1.6}"
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
DEPS="${DEPS_DIR:-$ROOT/build/deps}"
NDK="${ANDROID_NDK:-${ANDROID_NDK_HOME:-}}"
TBLGEN="${LLVM_TBLGEN:-$(command -v llvm-tblgen || true)}"

if [[ -z "$NDK" || ! -d "$NDK" ]]; then
    echo "set ANDROID_NDK to an NDK r28 directory" >&2
    exit 1
fi
if [[ -z "$TBLGEN" || ! -x "$TBLGEN" ]]; then
    echo "set LLVM_TBLGEN to a host llvm-tblgen of version $LLVM_VERSION" >&2
    exit 1
fi

SRC="$DEPS/llvm-project-$LLVM_VERSION"
BUILD="$DEPS/llvm-android-build-$LLVM_VERSION"
PREFIX="$DEPS/llvm-android-$LLVM_VERSION"
mkdir -p "$DEPS"

if [[ ! -d "$SRC/llvm" ]]; then
    git clone --depth 1 --branch "llvmorg-$LLVM_VERSION" https://github.com/llvm/llvm-project.git "$SRC"
fi

cmake -S "$SRC/llvm" -B "$BUILD" -G Ninja \
    -DCMAKE_TOOLCHAIN_FILE="$NDK/build/cmake/android.toolchain.cmake" \
    -DANDROID_ABI=arm64-v8a \
    -DANDROID_PLATFORM=android-29 \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_INSTALL_PREFIX="$PREFIX" \
    -DLLVM_TARGETS_TO_BUILD=AArch64 \
    -DLLVM_HOST_TRIPLE=aarch64-linux-android29 \
    -DLLVM_DEFAULT_TARGET_TRIPLE=aarch64-linux-android29 \
    -DLLVM_TABLEGEN="$TBLGEN" \
    -DLLVM_BUILD_TOOLS=OFF \
    -DLLVM_INCLUDE_TOOLS=OFF \
    -DLLVM_BUILD_UTILS=OFF \
    -DLLVM_INCLUDE_UTILS=OFF \
    -DLLVM_INCLUDE_TESTS=OFF \
    -DLLVM_INCLUDE_EXAMPLES=OFF \
    -DLLVM_INCLUDE_BENCHMARKS=OFF \
    -DLLVM_INCLUDE_DOCS=OFF \
    -DLLVM_ENABLE_ZLIB=OFF \
    -DLLVM_ENABLE_ZSTD=OFF \
    -DLLVM_ENABLE_LIBXML2=OFF \
    -DLLVM_ENABLE_LIBEDIT=OFF \
    -DLLVM_ENABLE_TERMINFO=OFF \
    -DLLVM_ENABLE_BINDINGS=OFF \
    -DLLVM_ENABLE_RTTI=ON \
    -DLLVM_ENABLE_PIC=ON

cmake --build "$BUILD"
cmake --install "$BUILD"
echo "LLVM for Android installed to $PREFIX"
