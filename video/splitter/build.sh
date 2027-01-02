#!/bin/sh
# Builds W98FILE.AX into $1, and runs the tests of its file reading on this computer.
# FFmpeg's files are in ffmpeg/, unchanged; ffmpeg.txt lists the ones to compile, config/ is
# what its configure script made. Needs i686-w64-mingw32-gcc and, for the tests, clang.
set -eu
here=$(cd "$(dirname "$0")" && pwd); ff=$here/ffmpeg; cfg=$here/config
mkdir -p "$1"; out=$(cd "$1" && pwd)
work=$(mktemp -d); trap 'rm -rf "$work"' EXIT
jobs=$(getconf _NPROCESSORS_ONLN 2>/dev/null || echo 4)
compile() {     # objects folder, files without x86/ ("no") or all ("x86"), compiler and its options...
    o=$1; skip=/x86/; [ "$2" = no ] || skip=^$; shift 2
    mkdir -p "$o"
    grep -v "$skip" "$here/ffmpeg.txt" | xargs -P "$jobs" -I{} sh -c '
        src=$1/$2; obj=$3/$(echo "$2" | tr / _).o; shift 3; exec "$@" -c "$src" -o "$obj"' sh "$ff" {} "$o" "$@"
}
inc="-I$cfg/common -I$ff -DHAVE_AV_CONFIG_H"
lang="-std=c11 -fomit-frame-pointer -fno-math-errno -fno-signed-zeros -w"
posix="-D_ISOC99_SOURCE -D_FILE_OFFSET_BITS=64 -D_LARGEFILE_SOURCE -D_POSIX_C_SOURCE=200112 -D_XOPEN_SOURCE=600"

# --- the filter
cc=i686-w64-mingw32-gcc
base="-march=pentium-m -mfpmath=sse -mstackrealign -mcrtdll=msvcrt-os -fmacro-prefix-map=$here=splitter"     # the same file wherever it is built
compile "$work/o" x86 $cc $base -O2 $lang $posix -fno-tree-vectorize -U__STRICT_ANSI__ -D__USE_MINGW_ANSI_STDIO=1 \
    -D__printf__=__gnu_printf__ -D_WIN32_WINNT=0x0400 -DWINVER=0x0400 -I"$cfg/win98" $inc
$cc $base -O2 -Wall -Wno-deprecated-declarations -I"$cfg/win98" -I"$cfg/common" -I"$ff" -c "$here/media.c" -o "$work/media.o"
$cc $base -O2 -Wall -Wno-unused-parameter -c "$here/win98.c" -o "$work/win98.o"
i686-w64-mingw32-g++ $base -O2 -nostdinc++ -fno-exceptions -fno-rtti -fno-threadsafe-statics -fno-builtin \
    -Wall -Wno-delete-non-virtual-dtor -c "$here/w98file.cpp" -o "$work/w98file.o"
$cc $base -shared -static-libgcc -o "$out/W98FILE.AX" "$work/w98file.o" "$here/w98file.def" "$work/media.o" "$work/win98.o" "$work"/o/*.o \
    -Wl,--subsystem,windows:4.0 -Wl,--major-os-version,4 -Wl,--minor-os-version,0 -Wl,--disable-dynamicbase \
    -Wl,--disable-nxcompat -Wl,--no-insert-timestamp -Wl,--strip-all -Wl,--image-base,0x1E100000 \
    -lstrmiids -luuid -lole32 -ladvapi32 -luser32 -lkernel32

# --- the tests, with the address checker
san="-fsanitize=address -g -O1"
compile "$work/t" no clang $san $lang $posix -I"$cfg/test" $inc
clang $san -fsanitize=undefined -fno-sanitize-recover=undefined -Wall -Wno-deprecated-declarations -D_FILE_OFFSET_BITS=64 \
    -I"$cfg/test" -I"$cfg/common" -I"$ff" -o "$work/mediatest" "$here/mediatest.c" "$here/media.c" "$work"/t/*.o -lm
python3 -I "$here/tests/run.py" "$work/mediatest" "$here/tests"
ls -l "$out/W98FILE.AX"
