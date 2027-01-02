#!/bin/sh
# Builds W98CHD.VXD, W98CHD.AX, W98FILE.AX (splitter/build.sh) and the test programs (default outdir: build/). Needs clang, i686-w64-mingw32-gcc, python3.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
out=${1:-$here/build}
mkdir -p "$out"
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
clang -target i686-pc-windows-msvc -march=i486 -mno-sse -mno-mmx -O2 -ffreestanding -fno-builtin \
    -fno-stack-protector -fno-asynchronous-unwind-tables -fno-ident -Wall -Wextra \
    -c "$here/driver/w98chd.c" -o "$work/w98chd.obj"
python3 -I "$here/../tools/mkvxd.py" "$work/w98chd.obj" "$out/W98CHD.VXD" W98CHD "W98CHD Crystal HD access VxD" >/dev/null
sub=console opt=-Os
prog() {        # output, sources...
    exe=$1; shift
    i686-w64-mingw32-gcc $opt -march=i586 -mno-sse -mno-mmx -fno-stack-protector -mno-stack-arg-probe \
        -fno-asynchronous-unwind-tables -fno-builtin -Wall -DWINVER=0x0400 -D_WIN32_WINNT=0x0400 \
        -I"$here/flea" -I"$here/driver" -I"$here/test" -o "$out/$exe" "$@" \
        "$here/test/chdio.c" "$here/flea/flea_start.c" "$here/flea/crystalhd_flea_ddr.c" \
        -nostdlib -Wl,--subsystem,$sub:4.0 -Wl,--major-os-version,4 -Wl,--minor-os-version,0 \
        -Wl,--disable-dynamicbase -Wl,--disable-nxcompat -Wl,--no-insert-timestamp -Wl,--strip-all \
        -e _start@0 -lcomdlg32 -lgdi32 -luser32 -lkernel32 -lgcc
}
prog CHDTEST.EXE "$here/test/chdtest.c"
prog CHDDEC.EXE "$here/test/chddec.c"
sub=windows opt=-O2
prog CHDPLAY.EXE "$here/player/chdplay.c" "$here/player/chdvid.c" "$here/player/yuv.c"
# the DirectShow filter
for c in player/chdvid player/yuv test/chdio flea/flea_start flea/crystalhd_flea_ddr; do
    i686-w64-mingw32-gcc -O2 -march=i586 -mno-sse -mno-mmx -mstackrealign -fno-stack-protector -mno-stack-arg-probe \
        -fno-asynchronous-unwind-tables -fno-builtin -w -DWINVER=0x0400 -D_WIN32_WINNT=0x0400 \
        -I"$here/flea" -I"$here/driver" -I"$here/test" -I"$here/player" -c "$here/$c.c" -o "$work/$(basename $c).o"
done
i686-w64-mingw32-g++ -O2 -march=i586 -mno-sse -mno-mmx -mstackrealign -fno-stack-protector -mno-stack-arg-probe \
    -fno-exceptions -fno-rtti -fno-threadsafe-statics -fno-asynchronous-unwind-tables -fno-builtin -Wall -Wno-delete-non-virtual-dtor \
    -I"$here/player" -shared -o "$out/W98CHD.AX" "$here/filter/chdfilt.cpp" "$here/filter/chdfilt.def" "$work"/chdvid.o \
    "$work"/yuv.o "$work"/chdio.o "$work"/flea_start.o "$work"/crystalhd_flea_ddr.o \
    -nostdlib -Wl,--subsystem,windows:4.0 -Wl,--major-os-version,4 -Wl,--minor-os-version,0 \
    -Wl,--disable-dynamicbase -Wl,--disable-nxcompat -Wl,--no-insert-timestamp -Wl,--strip-all -Wl,--image-base,0x1D980000 \
    -e _DllMain@12 -lstrmiids -luuid -lole32 -ladvapi32 -luser32 -lkernel32 -lgcc
"$here/splitter/build.sh" "$out"
ls -l "$out"
