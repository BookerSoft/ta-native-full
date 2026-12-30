#!/bin/sh
# One-step build: ./build.sh [path/to/TotalA.exe] [extra cmake args]
# Needs: python3, cmake, clang or gcc, SDL3 development files.
#   Arch:   sudo pacman -S --needed base-devel clang cmake python sdl3
#   Debian: sudo apt install clang cmake python3-venv libsdl3-dev
#   macOS:  brew install cmake sdl3
set -e
cd "$(dirname "$0")"
exe=${1:-../TotalA.exe}
if [ $# -gt 0 ]; then shift; fi
if [ ! -x build/venv/bin/python ]; then
    python3 -m venv build/venv
    build/venv/bin/pip -q install capstone
fi
# Translate the game and, if they are beside it, the add-on DLLs of the Community Patch / TA Forever. The DLLs are given
# addresses of their own so that none of them has to be moved while running.
dir=$(dirname "$exe"); work=build/gen
rm -rf $work; mkdir -p $work gen
rec() { build/venv/bin/python recomp/recomp.py "$@"; }
rec "$exe" $work 40 & p1=$!; p2=; p3=; p4=; p5=
if [ -f "$dir/tdraw.dll" ]; then rec "$dir/tdraw.dll" $work 16 --base=0x900000 & p2=$!; fi
if [ -f "$dir/tplayx.dll" ]; then rec "$dir/tplayx.dll" $work 12 & p3=$!; fi
if [ -f "$dir/dplayx.dll" ]; then rec "$dir/dplayx.dll" $work 4 --base=0x800000 & p4=$!; fi
if [ -f "$dir/online.dll" ]; then rec "$dir/online.dll" $work 2 --base=0x880000 & p5=$!; fi # reads the lobby's settings file (-c)
for p in $p1 $p2 $p3 $p4 $p5; do wait $p; done
# Keep unchanged files as they are, so that only what differs is compiled again.
sync_gen() {
    for f in gen/*.c gen/*.h; do [ -e "$work/$(basename "$f")" ] || rm -f "$f"; done
    for f in $work/*; do cmp -s "$f" "gen/$(basename "$f")" || cp "$f" gen/; done
}
sync_gen
if [ "$(uname)" = Darwin ]; then
    if [ "$(sysctl -n hw.optional.arm64 2>/dev/null)" = 1 ]; then arch=arm64; else arch=x86_64; fi
    set -- "-DCMAKE_OSX_ARCHITECTURES=$arch" -DCMAKE_PREFIX_PATH=/opt/homebrew "$@"
fi
cmake -S . -B build/native "$@"
cmake --build build/native --parallel 8
# The DLLs patch the game in memory. Take a snapshot of the patched code and compile that as well, for speed.
# patches.bin (written by "ta-native --learn patches.bin" at the end of a game) also covers what is patched later on.
if ls gen/tdraw_table.c gen/tplayx_table.c >/dev/null 2>&1; then
    snap=patches.bin
    if [ ! -f $snap ]; then snap=build/patches.bin; build/native/ta-native --game "$dir" --user build/user --dump-patches $snap; fi
    rec "$exe" $work 40 --patches=$snap
    sync_gen
    cmake -S . -B build/native "$@" >/dev/null
    cmake --build build/native --parallel 8
fi
echo "Built: $(pwd)/build/native/ta-native"
