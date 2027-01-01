#!/bin/sh
# Builds the network drivers and runs their host tests:
#
#   wifi/       W98ATH.SYS + .INF   Wi-Fi, Atheros AR9285
#   ethernet/   W98ALC.SYS + .INF   Ethernet, Atheros AR8132
#   vxd/        W98WIFI.VXD         how a program reaches them
#
#   ./build.sh [outdir]       default outdir: ./build
#
# Needs: clang, i686-w64-mingw32-gcc (brew install mingw-w64), python3, perl.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
out=${1:-$here/build}
mkdir -p "$out/wifi" "$out/ethernet"
logs=$(mktemp -d)
trap 'rm -rf "$logs"' EXIT
# the two drivers do not depend on each other: built at the same time, what
# each says shown when it is done
"$here/wifi/atheros/build.sh" "$out/wifi" > "$logs/wifi" 2>&1 & wifi=$!
"$here/ethernet/atheros/build.sh" "$out/ethernet" > "$logs/ethernet" 2>&1 & ethernet=$!
bad=0
wait "$ethernet" || bad=1
echo "== Ethernet: Atheros AR8132"; cat "$logs/ethernet"
wait "$wifi" || bad=1
echo "== Wi-Fi: Atheros AR9285"; cat "$logs/wifi"
[ "$bad" = 0 ] || { echo "a network driver did not build, see above" >&2; exit 1; }
echo "== W98WIFI.VXD"
"$here/vxd/build.sh" "$out"
ls -l "$out/W98WIFI.VXD"
