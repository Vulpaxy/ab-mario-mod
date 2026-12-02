"""Add the player-vs-player frames to character sheets: "squashed" (jumped on)
and "knocked over" (ground pounded) - both made from the standing frame.

Usage: python -I squish.py <game data/images/base>

For every <ID>_SHEET_1 it takes the standing frame (<ID>_IDLE_R_0) and stores in
free cells: <ID>_SQUISH_R_0 / _L_0 (shorter, a little wider, feet on the ground,
standing pivot) and <ID>_KNOCKED_R_0 / _L_0 (tipped over backwards, lying on the
ground, pivot of the half-height body the mod uses then). make_sheet.py does the
same for sheets it makes. Safe to run more than once.
"""
import glob
import os
import sys

from PIL import Image

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from spritedat import read_dat, write_dat          # noqa: E402

SQUASH_Y, STRETCH_X = 0.62, 1.15


def squashed(cell, feet_y):
    """Squash a cell image towards its feet line (premultiplied RGBA, kept as is)."""
    w, h = cell.size
    nw, nh = int(round(w * STRETCH_X)), int(round(h * SQUASH_Y))
    small = cell.resize((nw, nh), Image.LANCZOS)
    out = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    # keep the feet where they were: the feet line scales to feet_y * SQUASH_Y
    out.alpha_composite(small.crop(((nw - w) // 2, 0, (nw - w) // 2 + w, nh)) if nw > w else small,
                        ((w - min(nw, w)) // 2, int(round(feet_y - feet_y * SQUASH_Y))))
    return out


def knocked(cell, pivot_x, feet_y):
    """The standing figure tipped onto its back (head behind, facing right)."""
    w, h = cell.size
    fig = cell.crop(cell.getbbox())
    lying = fig.rotate(90, expand=True)                 # counter-clockwise: head to the left
    out = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    x = int(round(pivot_x - lying.width / 2))
    out.alpha_composite(lying.crop((max(0, -x), 0, lying.width - max(0, x + lying.width - w), lying.height)),
                        (max(0, x), int(round(feet_y - lying.height))))
    return out


def add_squish(png, dat):
    tex, sprites, _ = read_dat(dat)
    ids = {n.split("_")[0] for n in sprites if n.endswith("_IDLE_R_0")}
    if len(ids) != 1:
        return False
    cid = ids.pop()
    if f"{cid}_SQUISH_R_0" in sprites and f"{cid}_KNOCKED_R_0" in sprites:
        return False
    x, y, w, h, px, py = sprites[f"{cid}_IDLE_R_0"]
    sheet = Image.open(png).convert("RGBA")
    # the feet: lowest visible row of the standing frame
    cell = sheet.crop((x, y, x + w, y + h))
    bbox = cell.getbbox()
    feet = bbox[3] if bbox else py
    # free cells (cells are laid out in a grid of w x h)
    used = {(sx, sy) for sx, sy, *_ in sprites.values()}
    free = [(cx, cy) for cy in range(0, sheet.height - h + 1, h) for cx in range(0, sheet.width - w + 1, w)
            if (cx, cy) not in used]
    low_py = py + round(4.3 * 20 / 4)                  # the half-height body's centre (make_sheet)
    frames = []
    if f"{cid}_SQUISH_R_0" not in sprites:
        frames.append(("SQUISH", squashed(cell, feet), py))
    if f"{cid}_KNOCKED_R_0" not in sprites:
        frames.append(("KNOCKED", knocked(cell, px, feet), low_py))
    if len(free) < 2 * len(frames):
        print(f"{os.path.basename(dat)}: no free cells")
        return False
    entries = [(n, *v) for n, v in sprites.items()]
    for k, (state, img, piv_y) in enumerate(frames):
        (rx, ry), (lx, ly) = free[2 * k], free[2 * k + 1]
        sheet.paste(img, (rx, ry))
        sheet.paste(img.transpose(Image.FLIP_LEFT_RIGHT), (lx, ly))
        entries.append((f"{cid}_{state}_R_0", rx, ry, w, h, px, piv_y))
        entries.append((f"{cid}_{state}_L_0", lx, ly, w, h, w - px, piv_y))
    sheet.save(png)
    write_dat(dat, tex, entries)
    return True


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    for dat in sorted(glob.glob(os.path.join(sys.argv[1], "*_SHEET_1.dat"))):
        name = os.path.basename(dat)
        if name.startswith(("SLOT", "CONFIG", "POPUPS", "ROVIO")):
            continue
        png = dat[:-4] + ".png"
        if os.path.exists(png):
            print(f"{name}: {'added' if add_squish(png, dat) else 'unchanged'}")


if __name__ == "__main__":
    main()
