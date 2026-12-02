# AB Mario Mod

<p align="center">
  <img src="docs/launcher.png" alt="The AB Mario launcher with Mario, Luigi, Yellow Toad and Blue Toad selected" width="826">
</p>

Play **New Super Mario Bros. Wii**-style platforming inside **Angry Birds (PC)**
levels — as Mario, Luigi, Yellow Mario, Purple Luigi or one of six Toads, with up
to 4 players.

Run, sprint, triple-jump, spin-jump, twirl, wall-jump, ground-pound, crouch, stomp
pigs, bump blocks from below, pick up and throw birds like Koopa shells, and fly
with the propeller suit — through the pig towers, with the original physics.

**No game files are included.** Everything the mod shows or plays (character
sprites, animations, voices and sound effects) is generated on your machine from
*your own* copies of both games by the tools in this repo.

## Characters

<p align="center">
  <img src="docs/characters.png" alt="Mario, Luigi, Yellow Mario, Purple Luigi, and Red, Orange, Yellow, Green, Blue and Purple Toad" width="100%">
</p>

## Features

- **Characters:** Mario, Luigi, Yellow Mario, Purple Luigi, and Red, Orange,
  Yellow, Green, Blue and Purple Toad (the recolours are made from Mario, Luigi
  and Blue Toad) — rendered from the NSMBW
  models and animations (including propeller-suit versions), with each
  character's own voice lines.
- **Movement:** NSMBW's real walk/run/dash speeds and accelerations (read from the
  game's player speed table), variable-height jumps, triple jump with the
  somersault, spin jump, repeatable mid-air twirl with a stall, wall slide and
  wall jump, ground pound, crouch, skid, slopes up to 50°.
- **Propeller suit:** launch, slow drift, spin-hover, drill.
- **Interaction:** stomp pigs (combo sounds climb like NSMBW), ground-pound or
  head-bump blocks to damage them, carry and throw birds, birds pass through you.
  Balloons that hold things up pop on touch (bouncy ones don't); spin jumps,
  ground pounds, propeller launches and drills snap ropes.
- **Multiplayer:** 1-4 players (local, or online via Parsec), each with their own character, device
  (the keyboard or a controller, listed by name) and control mapping. The camera
  follows player 1. Players interact like in NSMBW: bounce off each other's
  heads, ground pound or drill each other over, pick each other up (run + spin)
  and throw each other (somersaulting), fly both of you on the carried player's
  propeller, break free with spin or your own propeller - and thrown birds
  knock players over too. Respawning players appear next to player 1.
- **Launcher (`AB Mario.exe`):** players, characters, devices and controls;
  remaps anything; controllers also drive the menus (cursor + click). **Play
  online** starts Parsec (or opens its download page if it isn't installed).
  Themed Angry Birds x Mario look: title from the Angry Birds and NSMBW logos,
  the game's red bird, the chosen characters, and its own icon (all made from
  your games by the tools, never shipped). For the desktop, point a shortcut's
  icon at `Game/data/images/base/LAUNCHER_ICON.ico`. **Check for updates**
  installs the latest release of the launcher and the mod (never the game);
  **What's new** lists every release and what it added.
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

Everything lives in one folder, with only the launcher on top:

```
AB Mario/
  AB Mario.exe            the launcher
  Game/                   your copy of Angry Birds ($GAME below)
  Bonus Characters/       optional characters' folders (see "Bonus characters")
  Settings/               mario_controls.ini: players, characters, controls
```

The launcher makes `Bonus Characters` and `Settings` itself. (Older installs
with the game and launcher in one folder still work.)

All paths below are examples. Machine-specific paths can go in
`tools/local.env` (sourced by the build scripts, not committed):

```sh
GAME="/c/Games/AB Mario/Game"                 # your COPY of the Angry Birds folder
CC="/path/to/llvm-mingw/bin/i686-w64-mingw32-clang"
CXX="/path/to/llvm-mingw/bin/x86_64-w64-mingw32-clang++"
```

1. **Copy the game.** Copy your Angry Birds install folder's contents into a
   `Game` folder inside a new `AB Mario` folder (that copy is `$GAME`). Never mod
   the original install.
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
   python -I tools/render/make_recolors.py "$GAME/data/images/base"
   python -I tools/sound/make_sounds.py nsmbw_disc/DATA/files/Sound/wii_mj2d_sound.brsar "$GAME/data/audio/sfx"
   python -I tools/write_config.py "$GAME/data/images/base"
   # launcher title art (logo letters) and icon, from both games
   python -I tools/render/make_logo.py nsmbw_disc/DATA/files/US/Layout/openingTitle/openingTitle.arc "$GAME/data"
   python -I tools/render/make_icon.py nsmbw nsmbw/P_rcha/g3d/model.brres "$GAME/data"
   ```

6. **Build and install the mod and the launcher:**
   ```sh
   sh tools/build_mod.sh mod/mario_frames.lua mod/mario.lua
   sh tools/build_pad.sh
   ```

7. Start **`AB Mario.exe`** (step 6 put it in the `AB Mario` folder, above `Game`),
   choose players/characters/controls, press **Play**.

## Bonus characters (optional)

More characters come from fan mods for NSMBW. The mods aren't included here -
their authors ask that they're downloaded from their own pages - so you get them
there, put them in their folder in `Bonus Characters`, and render them on your
machine. Nothing made from them is shared. Peach, Daisy and Rosalina speak with
the voice clips their mods ship; Wario and Waluigi's mod has none, so they use
the plain sound effects without voice clips. Toadette keeps Yellow Toad's voice,
as in her mod.

| Folder (in `Bonus Characters`) | Characters | Mod, by |
|---|---|---|
| `Wario and Waluigi` | Wario, Waluigi, Red Wario, Green Waluigi (the last two recoloured to look like Mario and Luigi) | [Wario & Waluigi over Yellow/Blue Toad](https://gamebanana.com/mods/250282) by **KTH**, with help from LJSTAR and Insidious_NX. Its Wario and Waluigi models are ported from Nintendo / Square Enix games. License: CC BY-NC-ND 4.0. |
| `Peach` | Peach | **Peach & Daisy** by **StupidMarioBros1Fan**, who reworked the model and animated the dress for every animation. Download the *NSMBW Version* from the link in the [release video](https://www.youtube.com/watch?v=w7DS45UM2og). Only its Peach is used. |
| `Rosalina and Daisy` | Daisy, Rosalina | [Rosalina & Daisy for New & Newer SMBW](https://gamebanana.com/mods/671397) by **Acht05** (emblems by MikeSelcouth; based on StupidMarioBros1Fan's Peach & Daisy, Penguin Suit concept by Kei, character-change code by mkwcat). Get the *New SMBWii* download. License: CC BY-NC-ND 4.0. |
| `Toadette` | Toadette | [Toadette replaces Yellow Toad](https://gamebanana.com/mods/715623) by **Gary mame**, an edit of Acht05's [Toad & Toadette for New & Newer SMBW](https://gamebanana.com/mods/669383) (emblems by MikeSelcouth). It's a `.rar`: extract it with 7-Zip, WinRAR or Windows' own *Extract all*. License: CC BY-NC-ND 4.0. |

Peach, Daisy and Rosalina move with their mods' own animations (the dresses are
animated), scaled to stay a little taller than Luigi.

1. Start `AB Mario.exe` once: it makes the four folders in `Bonus Characters`
   (next to itself), each with a `README.txt` saying where to get its mod.
2. Download a mod from its page, unzip it, and put everything from it in its
   folder. The tools find the files they need (`Kinopio.arc`, and `P_rcha.arc`
   for the princesses) in any subfolder. The game's own Toads aren't touched.
3. Render the characters you've added, make the recoloured Wario/Waluigi pair,
   and the sounds (the plain set, plus the princesses' voices, which the sound
   tool takes from their mods' folders by itself) - list only the characters
   whose mods you have:
   ```sh
   python -I tools/render/make_sheet.py nsmbw nsmbw/P_rcha/g3d/model.brres "$GAME/data/images/base" mod/mario_frames.lua WARIO WALUIGI PEACH DAISY ROSALINA TOADETTE
   python -I tools/render/make_recolors.py "$GAME/data/images/base"
   python -I tools/sound/make_sounds.py nsmbw_disc/DATA/files/Sound/wii_mj2d_sound.brsar "$GAME/data/audio/sfx"
   ```
4. Restart the launcher: the new characters appear at the end of the list
   (Wario, Waluigi, Red Wario, Green Waluigi, Peach, Daisy, Rosalina, Toadette). Characters
   whose files aren't there simply aren't listed.

## Updating

Press **Check for updates** in the launcher. If a newer release exists, it
downloads that release's launcher (`AB-Mario-Launcher.exe`) and mod
(`mario_mod.lua`, only this project's code) into your game copy, shows what's
new, and restarts. Restart the game afterwards if it was running.

Installs from before v1.3.0 had the mod built into `gamelogic.lua`. Run step 6
once with the current repo so the game loads the mod from `mario_mod.lua`. After
that, updates work from the launcher.

## Playing online

Online play requires **[Parsec](https://parsec.app)** (free). The mod has no
netcode. Instead, one person hosts the game and friends stream it with Parsec,
getting video, sound and their own controller on the host's PC. Friends don't
need either game or the mod.

1. Everyone installs Parsec and makes an account. The host sets everything up as
   above and presses **Play online** in the launcher, which starts Parsec.
2. The host invites friends (Parsec: *Share* → invite link, or add them as
   friends). Once a friend has joined, the host makes sure the friend's
   **Gamepad** permission is on.
3. Each friend's controller now shows up on the host's PC as an Xbox controller.
   In the launcher, set each friend's player (2-4) to *Plays with* → that
   controller, then press **Play**.

Tips:
- Friends should use **controllers**. Keyboard input from Parsec guests goes
  into the host's keyboard, so it would control player 1.
- Windows supports at most 4 Xbox-style controllers at once, counting the
  host's own.
- Connect the friends first and pick their controllers after, because the
  launcher only lists controllers that are plugged in (or connected through Parsec).

Steam Remote Play Together works the same way. Add `AB Mario.exe` to Steam as a
non-Steam game, then invite friends from the Steam overlay.

## How it works (short version)

- Angry Birds' data `.lua` files are AES-encrypted 7z/LZMA archives of Lua 5.1
  bytecode (32-bit, float numbers). `tools/decrypt_data.py` reads and writes them.
- The game only accepts *stripped bytecode*. `tools/build_mod.sh` compiles the
  game's original `gamelogic` bytecode together with a tiny loader
  (`mod/loader.lua`) using a matching `luac`. The mod itself is compiled
  separately into `data/scripts_common/mario_mod.lua`, which the loader runs and
  the launcher's updater can replace. The mod hooks the physics step, collisions
  and camera.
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
