#!/bin/sh
# Joins the Apple Silicon and the Intel build of talauncher, gpgnet4ta and maptool, with the Qt each of them needs,
# into one folder that runs on both kinds of Mac without Homebrew.
# usage: lobby/universal-helpers.sh <arm64 folder> <x86_64 folder> <output folder>
#   The two folders are made by the client's packaging/macos/bundle-native-helpers.py (programs, lib, platforms).
set -e
[ $# = 3 ] || { sed -n 2,5p "$0"; exit 1; }
A=$(cd "$1" && pwd); X=$(cd "$2" && pwd); mkdir -p "$3"; O=$(cd "$3" && pwd)
for f in talauncher gpgnet4ta maptool lib platforms; do
  [ -e "$A/$f" ] && [ -e "$X/$f" ] || { echo "$f is missing in $A or $X" >&2; exit 1; }
  rm -rf "${O:?}/$f"; ditto "$A/$f" "$O/$f"
done
has() { case " $(lipo -archs "$1" 2>/dev/null) " in *" $2 "*) return 0;; esac; return 1; }
# the Intel half of every program and library; a library only one half needs stays as it is
(cd "$X" && find talauncher gpgnet4ta maptool lib platforms -type f) | while read -r f; do
  lipo -archs "$X/$f" >/dev/null 2>&1 || continue
  if [ ! -e "$O/$f" ]; then mkdir -p "$(dirname "$O/$f")"; cp "$X/$f" "$O/$f"; continue; fi
  has "$O/$f" x86_64 && continue
  lipo -create "$O/$f" "$X/$f" -output "$O/$f.new"; mv "$O/$f.new" "$O/$f"
done
chmod 755 "$O/talauncher" "$O/gpgnet4ta" "$O/maptool"
for f in "$O"/lib/*.dylib "$O"/lib/*.framework "$O"/platforms/*.dylib "$O/talauncher" "$O/gpgnet4ta" "$O/maptool"; do
  [ ! -e "$f" ] || codesign -f -s - "$f" 2>/dev/null
done
for f in talauncher gpgnet4ta maptool; do for a in arm64 x86_64; do has "$O/$f" $a || { echo "$f has no $a half" >&2; exit 1; }; done; done
echo "talauncher, gpgnet4ta and maptool for both kinds of Mac are in $O"
