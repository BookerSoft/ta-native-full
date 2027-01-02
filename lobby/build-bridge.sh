#!/bin/sh
# Builds TA Forever's own bridge (gpgnet4ta) and map tool for this computer, from their source.
# usage: lobby/build-bridge.sh <gpgnet4ta source> <taftoolbox source> <output folder>
#   Sources: https://github.com/ta-forever/gpgnet4ta (MIT) and https://github.com/ta-forever/taftoolbox (GPL 3).
#   They are copied first, so your copies stay as they are. Needs cmake, a C++ compiler, zlib and Qt 5
#   (Debian: qtbase5-dev zlib1g-dev, Arch: qt5-base zlib, Mac: brew install qt@5).
#   Mac, for the other processor: TA_BRIDGE_ARCH=x86_64 and TA_BRIDGE_QT=<a Qt 5 for it, such as qt.io's clang_64 folder>.
set -e
[ $# = 3 ] || { sed -n 2,7p "$0"; exit 1; }
HERE=$(cd "$(dirname "$0")" && pwd); GP=$(cd "$1" && pwd); TB=$(cd "$2" && pwd); mkdir -p "$3"; OUT=$(cd "$3" && pwd); W=${TA_BRIDGE_BUILD:-$HERE/../build/bridge}
rm -rf "$W/gpgnet4ta"; mkdir -p "$W/gpgnet4ta"
(cd "$GP" && tar cf - --exclude .git --exclude libcommuni .) | tar xf - -C "$W/gpgnet4ta"
patch -s -d "$W/gpgnet4ta" -p1 < "$HERE/gpgnet4ta.patch"
set -- -DCMAKE_BUILD_TYPE=Release -DCMAKE_POLICY_VERSION_MINIMUM=3.5
if [ "$(uname)" = Darwin ]; then set -- "$@" "-DCMAKE_OSX_ARCHITECTURES=${TA_BRIDGE_ARCH:-$(uname -m)}" "-DCMAKE_PREFIX_PATH=${TA_BRIDGE_QT:-$(brew --prefix qt@5)}" "-DCMAKE_OSX_DEPLOYMENT_TARGET=${MACOSX_DEPLOYMENT_TARGET:-}"; fi
cmake -S "$W/gpgnet4ta" -B "$W/b1" "$@" > "$W/configure.log" 2>&1 || { tail -20 "$W/configure.log"; exit 1; }
cmake --build "$W/b1" --target gpgnet4ta --parallel 4 > "$W/build1.log" 2>&1 & p=$!
cmake -S "$HERE/maptool" -B "$W/b2" "-DTB=$TB" "$@" > "$W/configure2.log" 2>&1 && cmake --build "$W/b2" --parallel 4 > "$W/build2.log" 2>&1 || { tail -20 "$W"/*2.log; exit 1; }
wait $p || { grep -A3 -E 'error|FAILED' "$W/build1.log" | head -30; exit 1; }
cp "$W/b1/apps/gpgnet4ta/gpgnet4ta" "$W/b2/maptool" "$GP/taforever.ini.template" "$GP/online.dll" "$OUT/"
echo "gpgnet4ta and maptool are in $OUT. Put ta-native and talauncher beside them."
