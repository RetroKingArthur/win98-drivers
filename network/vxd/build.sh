#!/bin/sh
# Build W98NET.VXD (dynamic NDIS protocol VxD for Windows 98) and run the
# host test of its bookkeeping (net.c).
#
#   ./build.sh [outdir]       default outdir: ./build
#
# Needs: clang, python3.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
out=${1:-$here/build}
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
mkdir -p "$out"

# ---- the VxD is for every card: it may not know one
if grep -niE 'atheros|marvell|1969|168c|11ab|0xCF8|mdio|W98ATH|W98ALC' "$here"/*.c "$here"/*.h; then
    echo "network/vxd must not know a chip (above): what a card can do is its driver's to say" >&2
    exit 1
fi

# ---- host test, with the address and undefined-behaviour sanitizers
clang -O1 -g -Wall -Wextra -fsanitize=address,undefined -fno-sanitize-recover=undefined \
      -I"$here" -o "$work/test_net" "$here/tests/test_net.c" "$here/net.c"
"$work/test_net"

clang -target i686-pc-windows-msvc -march=i486 -mno-sse -mno-mmx -O2 \
      -ffreestanding -fno-builtin -fno-stack-protector \
      -fno-asynchronous-unwind-tables -fno-ident -Wall -Wextra \
      -c "$here/w98net.c" -o "$work/w98net.obj"
python3 -I "$here/../../tools/mkvxd.py" "$work/w98net.obj" "$out/W98NET.VXD" W98NET "W98NET network driver access VxD"
