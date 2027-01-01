#!/bin/sh
# Builds the laptop drivers and the probe for a new laptop:
#
#   W98KEYS.VXD   embedded controller and backlight port I/O
#   W98CPU.VXD    processor idle, SpeedStep, thermal sensor
#   LAPPROBE.EXE  reads what a new laptop's machine file needs,
#   W98PROBE.VXD  read only (not installed by Setup)
#   LAPDOS.COM    the same from plain DOS
#
# for the VAIO VPCW11S1E (machine/vaio_vpcw11.h), and in samsung-n150/
# W98KEYS.VXD for the Samsung N150.
#
#   ./build.sh [outdir]       default outdir: ./build
#
# Needs: clang, i686-w64-mingw32-gcc (brew install mingw-w64), python3.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
out=${1:-$here/build}
mkdir -p "$out/samsung-n150"
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
INC="-I$here/machine -I$here/w98keys -I$here/w98cpu"
N150='-DMACHINE_FILE="samsung_n150.h"'

# ---- the layers stay apart
"$here/tools/check_layers.sh"

# ---- the VxDs: clang for i686 COFF, linked to LE by ../tools/mkvxd.py
vxd() {        # source, object, file, name, description, [compiler option]
    # shellcheck disable=SC2086
    clang -target i686-pc-windows-msvc -march=i486 -mno-sse -mno-mmx -O2 \
          -ffreestanding -fno-builtin -fno-stack-protector \
          -fno-asynchronous-unwind-tables -fno-ident -Wall -Wextra $INC ${6:-} \
          -c "$1" -o "$work/$2.obj"
    python3 -I "$here/../tools/mkvxd.py" "$work/$2.obj" "$out/$3" "$4" "$5" >/dev/null
}
vxd "$here/w98keys/w98keys.c" w98keys W98KEYS.VXD W98KEYS "W98KEYS Fn key VxD"
vxd "$here/w98cpu/w98cpu.c" w98cpu W98CPU.VXD W98CPU "W98CPU processor power VxD"
vxd "$here/w98keys/w98keys.c" w98keys_n150 samsung-n150/W98KEYS.VXD W98KEYS "W98KEYS Fn key VxD" "$N150"

# ---- Win32 programs, no C runtime
CC=i686-w64-mingw32-gcc
UCFLAGS="-Os -march=i586 -mno-sse -mno-mmx -fno-stack-protector -fno-asynchronous-unwind-tables
         -mno-stack-arg-probe -fno-builtin -Wall -Wextra -Wno-unused-parameter
         -DWINVER=0x0400 -D_WIN32_WINNT=0x0400 $INC"
W98LINK="-nostdlib -Wl,--major-os-version,4 -Wl,--minor-os-version,0
         -Wl,--disable-dynamicbase -Wl,--disable-nxcompat -Wl,--no-insert-timestamp -Wl,--strip-all"

# ---- the probe: what a machine file for a new laptop is worked out from
P=$here/probe
vxd "$P/w98probe.c" w98probe W98PROBE.VXD W98PROBE "W98PROBE read-only hardware probe VxD"
# shellcheck disable=SC2086
$CC $UCFLAGS -I"$P" -DRT_GUI -o "$out/LAPPROBE.EXE" "$P/lapprobe.c" "$P/rt.c" \
    $W98LINK -mwindows -Wl,--subsystem,windows:4.0 -e _WinMainCRTStartup \
    -lgdi32 -luser32 -lkernel32 -lgcc

"$P/dos/build.sh" "$out" >/dev/null     # LAPDOS.COM: the same from plain DOS

ls -l "$out/W98PROBE.VXD" "$out/LAPPROBE.EXE" "$out/LAPDOS.COM"
ls -l "$out/W98KEYS.VXD" "$out/W98CPU.VXD" "$out/samsung-n150/W98KEYS.VXD"
