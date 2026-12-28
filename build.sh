#!/bin/sh
# Build the 32-bit dsound.dll proxy.
#
# Requires an i686 MinGW-w64 cross toolchain (or native MSYS2 MinGW32).
# Override the toolchain prefix with CROSS=... if your compiler is named
# differently (must include the trailing dash, e.g. CROSS="i686-w64-mingw32-").
set -eu
cd "$(dirname "$0")"

OUT="${OUT:-dist}"
CROSS="${CROSS:-i686-w64-mingw32-}"
mkdir -p "$OUT"

"${CROSS}gcc" -O2 -Wall -shared \
    -o "$OUT/dsound.dll" \
    proxy.c dsound.def \
    -Wl,--enable-stdcall-fixup -Wl,--kill-at

ls -la "$OUT/dsound.dll"
