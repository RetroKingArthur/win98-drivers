#!/bin/sh
# Builds both card reader drivers and runs the host tests.
#
#   ./build.sh [outdir]      default outdir: ./build
#
# Needs clang, python3, perl and mingw-w64 (i686-w64-mingw32-gcc).
set -eu
here=$(cd "$(dirname "$0")" && pwd)
out=${1:-$here/build}
mkdir -p "$out/sd" "$out/memstick"
echo "== layers"
"$here/tools/check_layers.sh"
echo "== transfers in pieces"
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
clang -O1 -Wall -Wextra -o "$work/test_rwslice" "$here/windows/test_rwslice.c"
"$work/test_rwslice"
echo "== SD card reader"
"$here/sd/build.sh" "$out/sd"
echo "== Memory Stick reader"
"$here/memstick/build.sh" "$out/memstick"
