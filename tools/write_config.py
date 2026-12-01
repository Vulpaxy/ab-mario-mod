"""Write the default player-setup sheet (1 player, Mario) into the game copy.

The game can't read our files, but it can tell whether a sprite exists, so the
setup is passed as sprite *names* in a tiny sheet the game loads with the
in-game sprites (mod/loadlist_patch.lua):
  CFG_PLAYERS_<n>        number of players (1-4)
  CFG_P<i>_<ID>          character of player i (MARIO LUIGI YTOAD BTOAD)
AB Mario.exe rewrites CONFIG_SHEET.dat before each game start.

Usage: python -I write_config.py <game data/images/base> [IDS...]
"""
import os
import sys

from PIL import Image

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "render"))
from spritedat import write_dat      # noqa: E402


def main():
    out = sys.argv[1]
    ids = sys.argv[2:] or ["MARIO"]
    Image.new("RGBA", (4, 4), (0, 0, 0, 0)).save(os.path.join(out, "CONFIG_SHEET.png"))
    names = [f"CFG_PLAYERS_{len(ids)}"] + [f"CFG_P{i + 1}_{c}" for i, c in enumerate(ids)]
    write_dat(os.path.join(out, "CONFIG_SHEET.dat"), "CONFIG_SHEET.png",
              [(n, 0, 0, 4, 4, 2, 2) for n in names])
    print("config:", ", ".join(names))


if __name__ == "__main__":
    main()
