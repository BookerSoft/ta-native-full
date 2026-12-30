#!/bin/sh
# Builds a universal (Intel + Apple Silicon) Mac program with SDL3 beside it, in dist/macos.
# usage: ./build-mac.sh <x86_64 SDL3 dylib> <arm64 SDL3 dylib> <SDL3 include dir>
#   A universal SDL3 (for example the one inside SDL's official SDL3.framework) can be given for both.
# Run build.sh or recomp/recomp.py first so that gen/ exists.
set -e
cd "$(dirname "$0")"
[ $# = 3 ] || { sed -n 2,5p "$0"; exit 1; }
B=$(pwd)/build; mkdir -p "$B/sdl-mac" dist/macos
one() { # arch, dylib, oldest macOS
    lipo "$2" -thin "$1" -output "$B/sdl-mac/$1.dylib" 2>/dev/null || cp "$2" "$B/sdl-mac/$1.dylib"
    chmod u+w "$B/sdl-mac/$1.dylib"
    install_name_tool -id @executable_path/libSDL3.0.dylib "$B/sdl-mac/$1.dylib" 2>/dev/null
    codesign -f -s - "$B/sdl-mac/$1.dylib" 2>/dev/null
    cmake -S . -B "$B/mac-$1" -DCMAKE_OSX_ARCHITECTURES="$1" -DCMAKE_OSX_DEPLOYMENT_TARGET="$3" \
        -DTA_SDL3_LIB="$B/sdl-mac/$1.dylib" -DTA_SDL3_INCLUDE="$SDLINC" >/dev/null
    cmake --build "$B/mac-$1" --parallel 5
}
SDLINC=$3
one x86_64 "$1" 10.13 & p=$!
one arm64 "$2" 11.0
wait $p
for f in ta-native talauncher; do lipo -create "$B/mac-x86_64/$f" "$B/mac-arm64/$f" -output dist/macos/$f; done
lipo -create "$B/sdl-mac/x86_64.dylib" "$B/sdl-mac/arm64.dylib" -output dist/macos/libSDL3.0.dylib
codesign -f -s - dist/macos/libSDL3.0.dylib dist/macos/ta-native dist/macos/talauncher
lipo -info dist/macos/ta-native; lipo -info dist/macos/libSDL3.0.dylib
