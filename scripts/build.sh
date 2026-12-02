#!/bin/sh
# Cross-compile build/orbitplay in the build container.
set -e
. "$(dirname "$0")/lib.sh"
in_sdk "cmake -S . -B build -G Ninja -DCMAKE_TOOLCHAIN_FILE=cmake/webos-toolchain.cmake >/dev/null &&
        cmake --build build --target orbitplay &&
        \$CROSS-strip -o build/orbitplay.stripped build/orbitplay"
