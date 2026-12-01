#!/bin/sh
# Compile the mod and install it (encrypted) into the private test copy of the game:
#   gamelogic.lua  = original bytecode + mod files given as arguments
#   images/base/loadlist.lua = original bytecode + mod/loadlist_patch.lua (character + config sheets)
# Stripping (-s) is required: the game refuses bytecode that has debug info.
# Character sprite sheets/sounds (<ID>_SHEET_1/2, <id>_*.wav) come from tools/render/make_sheet.py
# and tools/sound/make_sounds.py; AB Mario.exe writes the player setup (CONFIG_SHEET).
set -e
cd "$(dirname "$0")/.."
# machine-specific paths (GAME, CC, CXX) can live in tools/local.env (not committed)
[ -f tools/local.env ] && . tools/local.env
GAME="${GAME:?set GAME to your Angry Birds test copy (see README)}"
[ -x thirdparty/luac_ab.exe ] || sh tools/build_luac.sh
mkdir -p build
thirdparty/luac_ab.exe -s -o build/gamelogic.luac extracted/scripts_common/gamelogic.lua "$@"
python -I tools/decrypt_data.py --encrypt build/gamelogic.luac "$GAME/data/scripts_common/gamelogic.lua"
thirdparty/luac_ab.exe -s -o build/loadlist_base.luac extracted/images/base/loadlist.lua mod/loadlist_patch.lua
python -I tools/decrypt_data.py --encrypt build/loadlist_base.luac "$GAME/data/images/base/loadlist.lua"
[ -f "$GAME/data/images/base/MARIO_SHEET_1.png" ] || echo "warning: character sheets missing - run tools/render/make_sheet.py, tools/sound/make_sounds.py, tools/write_config.py"
