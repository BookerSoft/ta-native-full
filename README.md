# ta-native-full

Total Annihilation as a native program for macOS, Linux and Windows, on the way to an engine written entirely in C++ with the
same screens and menus.

Graphics, sound, input, scaling, music, movies, files and network play are our own code (`runtime/`). The game's own rules are still
translated from your copy of the game while building. They are being replaced by handwritten C++ part by part; that work is not in
this repository yet, so leave the build option `TA_RE` off. **There is no code or data of the game in this repository, and it does not run without your own copy.**

`recomp/` translates every x86 function in your own `TotalA.exe` into C. `runtime/` replaces what
Windows provided. Both are compiled into one ordinary executable for the target machine.

    ./build.sh ../TotalA.exe
    build/native/ta-native --game /path/to/game-folder

The build only accepts the exact exe it was made from; rebuild for a different patch. `TotalA.exe`
is still needed at run time for its data section, along with the game's archives.

| Part | File |
|---|---|
| x86 to C recompiler | `recomp/recomp.py`, `recomp/lift.py` |
| Memory, threads, loader, crash reports | `runtime/core.c` |
| Files, registry, sync, locale | `runtime/kernel32.c` |
| Window, input, DirectDraw, GDI | `runtime/video.c` |
| DirectSound mixer | `runtime/audio.c` |
| DirectPlay (Microsoft's network protocol) | `runtime/dplay.c` |
| Lobby start, data shared with the bridge | `runtime/lobby.c` |
| Launch server, bridge build | `lobby/` |
| Smacker movies | `runtime/smack.c` |
| Music | `runtime/music.c`, `runtime/mp3.c` |
| Interpreter for code patched at run time | `runtime/interp.c` |
| Recompiler and interpreter vs x86 test | `tests/difftest.py` |

## Using it
- Options: `--game DIR`, `--user DIR`, `--no-dlls`, `--window`, `-v` (log API use), `-v -v` (log network messages).
- The game opens full screen. Alt+Enter (Option+Return on a Mac) switches to a window and back; `--window` or
  `TA_FULLSCREEN=0` starts in a window.
- The game folder is never written to. Saves, settings (`registry.txt`) and `ta-native.log` go to the
  user folder, which overrides files of the same name in the game folder.

## Multiplayer
Pick the TCP/IP connection. Leave the address blank to search the LAN, or enter the host's address.
`runtime/dplay.c` speaks Microsoft's DirectPlay 4 network protocol, so native players and players with the original game
on Windows or Wine can be in one match. Everybody needs the same game version and DLLs.
- The host needs TCP and UDP 47624 open, and every player TCP 2300-2399 and UDP 2350-2399. `TA_DP_PORT` changes 47624, for tests.
- Players send to each other directly, as with the original. Traffic is not encrypted.
- Only one DirectPlay host can use port 47624 on a computer, so close the original game before hosting.

## TA Forever lobby launch
The lobby client starts `gpgnet4ta` (the bridge), and the bridge asks a launch server, `talauncher`, to start the game.
Here all three are native:

| Program | What it is |
|---|---|
| `talauncher` | `lobby/talauncher.c`: takes the same options and commands as TA Forever's (port 48684), starts `ta-native` |
| `gpgnet4ta`, `maptool` | TA Forever's own, built from their source by `lobby/build-bridge.sh`; `lobby/gpgnet4ta.patch` has the changes |

Keep `ta-native`, `talauncher`, `gpgnet4ta` and `maptool` in one folder, register the game once, then start the server:

    ./talauncher --registerdplay --gamemod PROTA --gamepath /path/to/game --gameexe TotalA.exe --gameargs "-c TAForever.ini"
    ./talauncher --bindport 48684 --logfile launcher.log

- The Mac client (taf-arm64) uses `ta-native` when it is in the game folder. Unrated games then start natively;
  rated games and replays use the `TotalA.exe` beside it through Wine. The client looks for `talauncher`, `gpgnet4ta` and
  `maptool` beside `ta-native`, then in its own `natives/bin/ta-native` (`make-app.sh --native-launch-dir dist/macos`).
- The bridge is built from public source v2026.8.1; TA Forever ships v2026.11.25. The two together have not been tested.
- `lobby/gpgnet4ta.patch` also replaces the bridge's watchdog. The original posts several Qt events per game packet, and Qt 5's
  lock can lose a wake-up on a Mac: the bridge then freezes for good and the game loses sync (seen once, after 48 minutes).
- `-c TAForever.ini` makes `online.dll` apply the lobby's map, name and options. It must be in the game folder when building.
- `TA_NATIVE` names another `ta-native`, `TA_NATIVE_ARGS` adds options to it (`--window`, `-v`), `TA_LAUNCHER_DIR` moves
  the list of games, `TA_LOBBY_DIR` the folder shared by bridge and game.
- Without the launcher: `ta-native --lobby-host {GUID} NAME` and `ta-native --lobby-join {GUID} NAME ADDRESS`.
- **Not done on purpose:** TA Forever's launcher reports checksums of the running game files to its server. This is not the
  original program, so the native launcher reports nothing rather than claim it is. Ranked games may be refused or not
  counted; ask TA Forever's admins before using it there.
- The Community Patch's own check between players (VERCHECK REPORT) runs unchanged and passes against the original game.
- Live player status (`PLAYER_STATUS`) needs a `tdraw.dll` that provides `TAFGameState`; the one this was tested with does not.
- Build the bridge with `lobby/build-bridge.sh`; `lobby/universal-helpers.sh` joins an Intel and an Apple Silicon build for Macs. It needs Qt 5 (`brew install qt@5`; Debian: `libqt5network5t64 libqt5widgets5t64`).

## Community Patch / ProTA DLLs
If `dplayx.dll`, `tdraw.dll`, `tplayx.dll` and `online.dll` lie beside `TotalA.exe`, `build.sh` translates them too and the game
uses them as on Windows: `dplayx.dll` applies its patches and picks the settings file (`ProTA.ini` in ProTA's case).
- Rebuild when the exe or one of these DLLs is replaced. The files themselves must stay in the game folder.
- The DLLs patch the exe in memory. `build.sh` records the patched code and compiles that as well; whatever is patched
  or generated later is run by a small interpreter (`runtime/interp.c`).
- `--no-dlls` starts the plain game. All players of a multiplayer game need the same choice and version.
- `tplayx.dll` cannot read its own version number, so its log shows an empty recorder version.

## Mouse buttons and Cmd+P
`runtime/keymap.c` turns the middle and side buttons, and side button + click, into keys, and Cmd+P into Pause. It reads the
settings of the client's "Mouse buttons" window (`~/.taforever/mac-fixes/pausekey/taf-input.ini`; `TA_INPUT_INI` names another
file; without the client's file it is `input.ini` in the user folder) and notices changes while the game runs. It needs no Accessibility permission, unlike the client's TA Mouse Remap.

Ctrl+M (or Cmd+M) opens a window for these settings, in the menus and in battles (which go on behind it). Click a box, or press the
mouse button itself (or a side button with a click), then press the key, also with Ctrl, Alt or Shift; Esc leaves it as it is. `x` or
Backspace clears a row, Space chooses the marked one, Enter is OK. It is saved in the same file and works at once. Letters, digits, F1 to
F12 and the named keys can be used, the ones the client's window knows. See `runtime/mousemenu.c`.

In a `TA_SCRIPT`, `btn <2|4|5> <1|0>` presses a button, `cmdp` is Cmd+P, `ctrl 109` is Ctrl+M, `hold` and `let` press and release a key.

## Music
`runtime/music.c` replaces `wgmus.dll`. It reads `wgmus.ini` and plays the MP3 or WAV files of the music folder.

## Not supported
- Other DLLs that patch the game (`cnc-ddraw`'s `ddraw.dll` is not needed).
- AVX and other newer instructions: the DLLs are told that the processor does not have them.

## Mac build
`./build-mac.sh <x86_64 SDL3> <arm64 SDL3> <folder that holds SDL3/SDL.h>`, after `build.sh`, makes a program for Intel and Apple
Silicon in `dist/macos`. Keep `libSDL3.0.dylib` next to it. Built with SDL's official 3.4.22
package; that `libSDL3.0.dylib` can be given for both SDL3 arguments again. Homebrew's fits only the Mac it was installed on. It is signed for local use only, so a copy that was
downloaded has to be allowed in System Settings > Privacy & Security.

## Linux
Tested on Debian 13 (Clang 19 and GCC 14, X11). `dist/linux-x64` and `dist/linux-arm64` need glibc 2.38 or
newer and SDL2, as they were built before the move to SDL3; new builds need SDL3 (Arch: `sdl3`, Debian: `libsdl3-0`). `build.sh` lists the packages for building.
Listings of the game folder are cached, so restart the game after adding files to it. A `native` folder
holding this project is hidden from the game, which otherwise reads all of its files at startup.

## Windows cross-build
`cmake-mingw64.cmake` builds the Windows exe from macOS or Linux; point `SDL3_DIR` at SDL3's mingw
development package and ship `SDL3.dll` next to the exe.

## Scaling
Ctrl+S (or Cmd+S) in the menus opens a window that sets how large three things are in battles, from the next one on. Arrow keys,
Enter and Esc work too. At 2560 x 1440 "Auto" means:
- **Map and units, 1.5x** (from 1440 lines, otherwise 1x): everything on the battlefield is magnified, so less of the map is seen at once.
- **Side panel, 1.5x** (from 1080 lines): minimap, build pictures, orders, in-game menu, and the option and save windows that open out of it.
- **Text and bars, 2x** (1.5x from 1080 lines): chat, resource bar, unit information bar. A bar returns to the size of the map while the
  mouse is at it.

Besides the usual sizes, the options menu offers the real pixels of every connected screen (on a Retina screen, and on a MacBook with a
camera housing also the area below it). From 2000 lines "Auto" means 2x, 2x and 3x. Above 2560 x 1440 the map has a smallest size (1.8x
at 3456 x 2160), because the original game crashes on maps that are smaller than its view.

The numbers (1 to 3, or `auto`) are kept in `map-scale.txt`, `panel-scale.txt` and `text-scale.txt` in the user folder (on a Mac
`~/Library/Application Support/ta-native`); `TA_MAP_SCALE`, `TA_PANEL_SCALE` and `TA_TEXT_SCALE` come first. The game itself runs a
battle in a smaller display mode, at least 1024 x 720, and the chosen mode is what gets saved; nothing in the simulation changes.
See `runtime/textscale.c`, `runtime/scaling.c`, and `pointed`, `side` and `draw` in `runtime/video.c`.

## Scripted runs
`TA_SCRIPT=file` replays lines of `<ms> move|down|up|rdown|rup|key|text|shot|quit <args>`;
add `SDL_VIDEODRIVER=dummy` for no window, or `TA_HIDDEN=1 SDL_MAC_BACKGROUND_APP=1` with `--window` for a hidden one that uses
the real graphics path. `ctrl 115` is Ctrl+S; mouse positions are those of the shown picture.

The files in `gen/` and the built executables contain the game's code. Keep them to yourself: git ignores them here, and it should stay so.
