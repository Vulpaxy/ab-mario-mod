"""Pin the crouch / ground-pound frames of already-made character sheets for the
mod's half-height body (same as make_sheet.py does for new sheets).

Usage: python -I low_pivots.py <game data/images/base>

Rewrites the pivots of <ID>_CROUCH/POUNDHANG/POUND/POUNDLAND_* in every
<ID>_SHEET_1.dat to the standing pivot + a quarter of the body height. Safe to
run more than once.
"""
import glob
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from spritedat import read_dat, write_dat          # noqa: E402
import make_sheet                                  # noqa: E402

STAND_PIVOT_Y = make_sheet.CELL_H // 2 - 10        # build(): pivot = (CELL_W // 2, CELL_H // 2 - 10)


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    for dat in sorted(glob.glob(os.path.join(sys.argv[1], "*_SHEET_1.dat"))):
        tex, sprites, _ = read_dat(dat)
        changed = 0
        out = []
        for name, (x, y, w, h, px, py) in sprites.items():
            if name.count("_") >= 3 and name.split("_")[-3] in make_sheet.LOW_STATES:
                want = STAND_PIVOT_Y + make_sheet.low_pivot_shift("X_" + name.split("_")[-3])
                changed += py != want
                py = want
            out.append((name, x, y, w, h, px, py))
        if changed:
            write_dat(dat, tex, out)
        print(f"{os.path.basename(dat)}: {changed} pivots updated")


if __name__ == "__main__":
    main()
