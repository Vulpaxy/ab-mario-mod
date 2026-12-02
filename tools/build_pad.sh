#!/bin/sh
# Build "AB Mario.exe" (launcher + controls menu + input mapper) and copy it
# into the test copy of the game. Bindings are saved to <game>/mario_controls.ini.
set -e
cd "$(dirname "$0")/.."
# machine-specific paths (GAME, CC, CXX) can live in tools/local.env (not committed)
[ -f tools/local.env ] && . tools/local.env
GAME="${GAME:?set GAME to your Angry Birds test copy (see README)}"
CXX="${CXX:-x86_64-w64-mingw32-clang++}"
# the launcher sits above the game copy when that's in a "Game" folder
if [ "$(basename "$GAME")" = "Game" ]; then LAUNCHER_DIR="$(dirname "$GAME")"; else LAUNCHER_DIR="$GAME"; fi
mkdir -p dist
"$CXX" -std=c++17 -O2 -Wall -static -municode -mwindows -o "dist/AB Mario.exe" \
    tools/mario_pad/mario_pad.cpp -lwinmm -ladvapi32 -lshell32 -lgdiplus -lole32 -lwinhttp
cp "dist/AB Mario.exe" "$LAUNCHER_DIR/"
echo "built dist/AB Mario.exe -> $LAUNCHER_DIR"
