#!/bin/sh
# Builds every driver here and runs the host tests. Each folder has its own
# build.sh; its results go to build/<folder>/.
#
#   ./build.sh               everything
#   ./build.sh cards         only the folders named
#
# Needs clang, python3, perl and mingw-w64 (i686-w64-mingw32-gcc).
set -eu
here=$(cd "$(dirname "$0")" && pwd)
[ $# -gt 0 ] || set -- cards camera laptop network bluetooth video
for d in "$@"; do
    echo "==== $d"
    "$here/$d/build.sh" "$here/build/$d"
done
