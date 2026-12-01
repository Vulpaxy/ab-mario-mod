# AB Mario Mod

Play **New Super Mario Bros. Wii**-style platforming inside **Angry Birds (PC)**
levels — as Mario, Luigi, Yellow Toad or Blue Toad, with up to 4 players.

Run, sprint, triple-jump, spin-jump, twirl, wall-jump, ground-pound, crouch, stomp
pigs, bump blocks from below, pick up and throw birds like Koopa shells, and fly
with the propeller suit — through the pig towers, with the original physics.

**No game files are included.** Everything the mod shows or plays (character
sprites, animations, voices and sound effects) is generated on your machine from
*your own* copies of both games by the tools in this repo.

## Features

- **Characters:** Mario, Luigi, Yellow Toad, Blue Toad — rendered from the NSMBW
  models and animations (including propeller-suit versions), with each
  character's own voice lines.
- **Movement:** NSMBW's real walk/run/dash speeds and accelerations (read from the
  game's player speed table), variable-height jumps, triple jump with the
  somersault, spin jump, repeatable mid-air twirl with a stall, wall slide and
  wall jump, ground pound, crouch, skid, slopes up to 50°.
- **Propeller suit:** launch, slow drift, spin-hover, drill.
- **Interaction:** stomp pigs (combo sounds climb like NSMBW), ground-pound or
  head-bump blocks to damage them, carry and throw birds, birds pass through you.
- **Multiplayer:** 1-4 local players, each with their own character, device
  (keyboard and/or controller, listed by name) and control mapping. The camera
  follows player 1.
- **Launcher (`AB Mario.exe`):** players, characters, devices and controls;
  remaps anything; controllers also drive the menus (cursor + click).
- **Controllers:** Xbox (XInput) and DirectInput pads (Switch Pro, DualShock,
  DualSense, generic USB) at the same time.

## Default controls

| Action | Keyboard (player 1) | Xbox | Switch Pro / PlayStation |
|---|---|---|---|
| Move | Arrows / A-D | Left stick / D-pad | Left stick / D-pad |
| Jump (hold = higher) | Space / W / Up | A | A / Cross |
| Spin jump / twirl | E | RT | ZR / R2 |
| Run / sprint | Shift / X | B, X, Y, RB | B, Y, X, R / Square, Circle, Triangle, R1 |
| Propeller suit | V | LT | ZL / L2 |
| Ground pound / crouch | Down | Down | Down |
| Pause | Esc | Start | + / Options |

Everything can be remapped per player in the launcher.

## What you need

- **Angry Birds** for PC, version **4.0.0** (Rovio).
- A dump of **New Super Mario Bros. Wii** (USA Rev 2 tested) from your own disc,
  e.g. `.wbfs`, and **Dolphin** (for `DolphinTool.exe`).
- **Python 3** with `cryptography`, `numpy`, `pillow`.
- A **MinGW** toolchain (e.g. llvm-mingw): a 32-bit C compiler for `luac` and a
  64-bit C++ compiler for the launcher. Run the `.sh` scripts from Git Bash/MSYS.
- The **Lua 5.1.5** source (`lua-5.1.5.tar.gz` from lua.org) unpacked to
  `thirdparty/src/lua-5.1.5`.
- Optional, only to read the game's scripts: Java + [unluac](https://sourceforge.net/projects/unluac/).

## Setup

All paths below are examples. Machine-specific paths can go in
`tools/local.env` (sourced by the build scripts, not committed):

```sh
GAME="/c/Games/AB Mario"                      # your COPY of the Angry Birds folder
CC="/path/to/llvm-mingw/bin/i686-w64-mingw32-clang"
CXX="/path/to/llvm-mingw/bin/x86_64-w64-mingw32-clang++"
```

1. **Copy the game.** Copy your Angry Birds install folder somewhere writable
   (that copy is `$GAME`). Never mod the original install.
   Note: the copy shares its save folder (`%APPDATA%\Rovio\Angry Birds`) with the
   original — back it up first.

2. **Decrypt the game's scripts** (needed to build the mod):
   ```sh
   python -I tools/decrypt_data.py "$GAME/data" extracted
   ```

3. **Extract NSMBW files** from your dump with Dolphin's tool, then unpack the
   player archives:
   ```sh
   DolphinTool.exe extract -i nsmbw.wbfs -g -o nsmbw_disc
   for a in Mario Luigi Kinopio P_rcha; do
     python -I tools/u8_extract.py nsmbw_disc/DATA/files/Object/$a.arc nsmbw/$a
   done
   ```

4. **Build `luac`** matching the game's bytecode format:
   ```sh
   sh tools/build_luac.sh
   ```

5. **Render the character sprite sheets and sounds** into the game copy:
   ```sh
   python -I tools/render/make_sheet.py nsmbw nsmbw/P_rcha/g3d/model.brres "$GAME/data/images/base" mod/mario_frames.lua
   python -I tools/sound/make_sounds.py nsmbw_disc/DATA/files/Sound/wii_mj2d_sound.brsar "$GAME/data/audio/sfx"
   python -I tools/write_config.py "$GAME/data/images/base"
   ```

6. **Build and install the mod and the launcher:**
   ```sh
   sh tools/build_mod.sh mod/mario_frames.lua mod/mario.lua
   sh tools/build_pad.sh
   ```

7. Start **`AB Mario.exe`** in `$GAME`, choose players/characters/controls, press **Play**.

## How it works (short version)

- Angry Birds' data `.lua` files are AES-encrypted 7z/LZMA archives of Lua 5.1
  bytecode (32-bit, float numbers). `tools/decrypt_data.py` reads and writes them.
- The game only accepts *stripped bytecode*, so `tools/build_mod.sh` compiles the
  game's original `gamelogic` bytecode together with `mod/*.lua` in one chunk
  with a matching `luac`. The mod hooks the physics step, collisions and camera.
- Characters are rendered by a small software renderer for NSMBW's model formats
  (`tools/render`: BRRES, MDL0, TEX0, CHR0) into sprite sheets in the game's own
  format. Sounds come from NSMBW's BRSAR via a small sequence player (`tools/sound`).
- The launcher maps every player's keyboard/controller to a per-player set of
  internal game keys, and passes the player setup to the mod as sprite names in
  a tiny generated sprite sheet (`CONFIG_SHEET`).

## Disclaimer

Fan project, not affiliated with or endorsed by Nintendo or Rovio. No game
assets are distributed; you need your own legally obtained copies of both games.
Mario, Luigi, Toad and New Super Mario Bros. Wii are trademarks of Nintendo;
Angry Birds is a trademark of Rovio Entertainment.
