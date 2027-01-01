#!/bin/sh
# Builds W98FILE.AX. $1: an FFmpeg 4.4 source folder, $2: its build folder (made if missing), $3: output folder.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
src=$(cd "$1" && pwd); mkdir -p "$2" "$3"; b=$(cd "$2" && pwd); out=$(cd "$3" && pwd)
if [ ! -f "$b/libavformat/libavformat.a" ]; then
    (cd "$b" && "$src/configure" --arch=x86 --target-os=mingw32 --enable-cross-compile --cross-prefix=i686-w64-mingw32- \
        --cpu=atom --disable-everything --disable-autodetect --disable-programs --disable-doc --disable-network \
        --disable-avdevice --disable-swscale --disable-postproc --disable-avfilter --disable-swresample \
        --disable-pthreads --disable-w32threads --enable-demuxer=mov,matroska \
        --enable-decoder=aac,ac3,eac3,mp3,vorbis,flac,pcm_s16le,pcm_s16be --enable-parser=h264,aac,ac3,mpegaudio \
        --extra-cflags='-mcrtdll=msvcrt-os -mstackrealign -D_WIN32_WINNT=0x0400 -DWINVER=0x0400 -Wno-error=incompatible-pointer-types -Wno-error=int-conversion -Wno-error=implicit-function-declaration' \
        --extra-ldflags='-mcrtdll=msvcrt-os' && make -j4)
fi
work=$(mktemp -d); trap 'rm -rf "$work"' EXIT
f="-O2 -march=i686 -mstackrealign -mcrtdll=msvcrt-os"
i686-w64-mingw32-gcc $f -Wall -Wno-deprecated-declarations -I"$b" -I"$src" -c "$here/media.c" -o "$work/media.o"
i686-w64-mingw32-gcc $f -Wall -Wno-unused-parameter -c "$here/win98.c" -o "$work/win98.o"
i686-w64-mingw32-g++ $f -nostdinc++ -fno-exceptions -fno-rtti -fno-threadsafe-statics -fno-builtin \
    -Wall -Wno-delete-non-virtual-dtor -c "$here/w98file.cpp" -o "$work/w98file.o"
i686-w64-mingw32-gcc $f -shared -static-libgcc -o "$out/W98FILE.AX" "$work/w98file.o" "$here/w98file.def" "$work/media.o" "$work/win98.o" \
    "$b/libavformat/libavformat.a" "$b/libavcodec/libavcodec.a" "$b/libavutil/libavutil.a" \
    -Wl,--subsystem,windows:4.0 -Wl,--major-os-version,4 -Wl,--minor-os-version,0 -Wl,--disable-dynamicbase \
    -Wl,--disable-nxcompat -Wl,--no-insert-timestamp -Wl,--strip-all -Wl,--image-base,0x1E100000 \
    -lstrmiids -luuid -lole32 -ladvapi32 -luser32 -lkernel32
ls -l "$out/W98FILE.AX"
