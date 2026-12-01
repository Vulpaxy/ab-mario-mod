"""Make the launcher's title art from the user's own copies of both games.

Usage: python -I make_logo.py <NSMBW openingTitle.arc> <game data dir> [<out dir>]

  <NSMBW openingTitle.arc>  DATA/files/US/Layout/openingTitle/openingTitle.arc
                            (or another region's) from the disc extract
  <game data dir>           the Angry Birds copy's data folder (its menu sprite
                            sheet MENU_ELEMENTS_2 holds the Angry Birds logo)
  <out dir>                 default: <game data dir>/images/base

Writes (straight-alpha PNGs, read only by AB Mario.exe):
  LAUNCHER_AB_A.png, LAUNCHER_AB_B.png   the A and B of the Angry Birds logo
  LAUNCHER_MARIO.png                     "MARIO" from the NSMBW logo
  LAUNCHER_AB_LOGO.png                   the whole Angry Birds logo
  LAUNCHER_NSMBW_LOGO.png                the whole NSMBW logo

The letters' black outlines touch, so letters are cut out by their white fill
(found by columns), then every visible pixel goes to the nearest fill and only
the wanted letters' pixels are kept.
"""
import os
import struct
import sys
import tempfile

import numpy as np
from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.dirname(HERE))
import spritedat  # noqa: E402
import tex0  # noqa: E402
import u8_extract  # noqa: E402


def game_sprite(data_dir, sheet, name, folders=("1024x768_pc", "base", "pc")):
    """RGBA array of one sprite from an Angry Birds sheet (.dat + RGBA4444/8888 .pvr or .png)."""
    for res in folders:
        base = os.path.join(data_dir, "images", res, sheet)
        if not os.path.exists(base + ".dat"):
            continue
        tex, sprites, _ = spritedat.read_dat(base + ".dat")
        if name not in sprites:
            continue
        x, y, w, h = sprites[name][:4]
        if tex.lower().endswith(".png"):
            img = np.asarray(Image.open(os.path.join(os.path.dirname(base), tex)).convert("RGBA"))
            return img[y:y + h, x:x + w].copy()
        d = open(base + ".pvr", "rb").read()
        th, tw = struct.unpack_from("<II", d, 24)
        meta = struct.unpack_from("<I", d, 48)[0]
        if d[:4] == b"PVR\x03" and d[8:16] == b"rgba\x04\x04\x04\x04":
            px = np.frombuffer(d, dtype="<u2", offset=52 + meta, count=tw * th).reshape(th, tw)
            img = (np.stack([(px >> 12) & 15, (px >> 8) & 15, (px >> 4) & 15, px & 15], -1) * 17).astype(np.uint8)
        elif d[:4] == b"PVR\x03" and d[8:16] == b"rgba\x08\x08\x08\x08":
            img = np.frombuffer(d, dtype=np.uint8, offset=52 + meta, count=tw * th * 4).reshape(th, tw, 4)
        else:
            sys.exit(base + ".pvr: unexpected texture format")
        return img[y:y + h, x:x + w].copy()
    sys.exit(f"{name} ({sheet}) not found under {data_dir}")


def load_ab_logo(data_dir):
    return game_sprite(data_dir, "MENU_ELEMENTS_2", "MENU_LOGO")


def load_nsmbw_logo(arc):
    with tempfile.TemporaryDirectory() as tmp:
        u8_extract.extract(arc, tmp)
        tpl = None
        for root, _dirs, files in os.walk(tmp):
            for f in files:
                if f.endswith(".tpl") and "logo" in f.lower():
                    tpl = os.path.join(root, f)
        if not tpl:
            sys.exit(arc + ": no logo texture found")
        d = open(tpl, "rb").read()
    table = struct.unpack_from(">I", d, 8)[0]
    img_off = struct.unpack_from(">I", d, table)[0]
    h, w, fmt, data_off = struct.unpack_from(">HHII", d, img_off)
    return np.asarray(tex0.decode(fmt, w, h, d[data_off:])).astype(np.uint8)


def grow(lab, visible):
    """Spread labels over all visible pixels (nearest label, step by step)."""
    lab = lab.copy()
    while True:
        todo = visible & (lab == 0)
        if not todo.any():
            return lab
        grown = lab.copy()
        for dy, dx in ((1, 0), (-1, 0), (0, 1), (0, -1)):
            src = np.roll(np.roll(lab, dy, 0), dx, 1)
            take = todo & (grown == 0) & (src > 0)
            grown[take] = src[take]
        if (grown == lab).all():
            return lab
        lab = grown


def white_fill(img):
    return (img[..., :3].min(2) >= 200) & (img[..., 3] > 200)


def runs(mask1d):
    out, start = [], None
    for i, v in enumerate(mask1d):
        if v and start is None:
            start = i
        if not v and start is not None:
            out.append((start, i - 1))
            start = None
    if start is not None:
        out.append((start, len(mask1d) - 1))
    return out


def cut_columns(img, fill, x0, x1):
    """The letters whose white fill lies in columns x0..x1 (fill = mask limited
    to the wanted row band), with their own outline/shadow."""
    rgb = img[..., :3].astype(int)
    colored = (rgb.max(2) - rgb.min(2) > 80) & (img[..., 3] > 0)   # e.g. NSMBW's red "New" star
    for _ in range(7):                                         # plus its white rim and outline
        colored = colored | np.roll(colored, 1, 0) | np.roll(colored, -1, 0) | np.roll(colored, 1, 1) | np.roll(colored, -1, 1)
    fill = fill & ~colored
    lab = np.where(fill, 2, 0).astype(np.int32)              # 2 = other letters
    lab[:, x0:x1 + 1][fill[:, x0:x1 + 1]] = 1                  # 1 = wanted
    lab[(white_fill(img) | colored) & (lab == 0)] = 2          # white elsewhere, the star
    full = grow(lab, img[..., 3] > 0)
    # stay near the wanted fill (its outline/3D shadow reach right and down)
    ys, xs = np.nonzero(lab == 1)
    box = np.zeros_like(fill)
    box[max(0, ys.min() - 6):, max(0, xs.min() - 10):xs.max() + 32] = True
    out = img.copy()
    out[..., 3] = np.where((full == 1) & box, out[..., 3], 0)
    # where something else overlapped the letters (the star), redraw their outline:
    # black around the white fill, as thick as the outline elsewhere
    if (colored & box).any():
        mine = lab == 1
        # outline thickness: dark pixels left of the first letter's fill, mid-height
        y_mid = int(np.median(ys))
        row = out[y_mid]
        x_fill = int(np.nonzero(mine[y_mid])[0][0])
        r = 0
        while x_fill - r - 1 >= 0 and row[x_fill - r - 1, 3] > 128 and row[x_fill - r - 1, :3].max() < 90:
            r += 1
        r = max(3, min(r, 12))
        ring = np.zeros_like(mine)                              # the fill grown by a disc of radius r
        for dy in range(-r, r + 1):
            for dx in range(-r, r + 1):
                if dy * dy + dx * dx <= r * r:
                    ring |= np.roll(np.roll(mine, dy, 0), dx, 1)
        # above each letter's top only the redrawn outline remains
        top = np.full(mine.shape[1], ys.min())
        cols = np.nonzero(mine.any(0))[0]
        top[cols] = mine[:, cols].argmax(0)
        above = np.arange(mine.shape[0])[:, None] < top[None, :]
        above &= box
        out[..., 3][above] = 0
        out[above & ring] = (24, 12, 10, 255)
    ys, xs = np.nonzero(out[..., 3] > 0)
    return out[ys.min():ys.max() + 1, xs.min():xs.max() + 1]


def main():
    if len(sys.argv) < 3:
        sys.exit(__doc__)
    arc, data_dir = sys.argv[1], sys.argv[2]
    out = sys.argv[3] if len(sys.argv) > 3 else os.path.join(data_dir, "images", "base")
    os.makedirs(out, exist_ok=True)

    ab = load_ab_logo(data_dir)
    Image.fromarray(ab).save(os.path.join(out, "LAUNCHER_AB_LOGO.png"))
    fill = white_fill(ab)
    col = fill.sum(0)
    w = ab.shape[1]
    # A: from the first white column to the narrowest point where it meets the n
    a0 = int(np.nonzero(col)[0][0])
    lo, hi = int(w * 0.08), int(w * 0.2)
    a1 = lo + int(np.argmin(col[lo:hi]))
    # B: the first letter after the widest blank gap (the space in ANGRY BIRDS)
    letters = runs(col > 0)
    gap_after = max(range(len(letters) - 1), key=lambda k: letters[k + 1][0] - letters[k][1])
    b0, b1 = letters[gap_after + 1]
    Image.fromarray(cut_columns(ab, fill, a0, a1)).save(os.path.join(out, "LAUNCHER_AB_A.png"))
    Image.fromarray(cut_columns(ab, fill, b0, b1)).save(os.path.join(out, "LAUNCHER_AB_B.png"))

    nl = load_nsmbw_logo(arc)
    Image.fromarray(nl).save(os.path.join(out, "LAUNCHER_NSMBW_LOGO.png"))
    # bottom row (MARIO BROS.Wii): white fill below 45% of the height; MARIO is
    # every letter before the widest gap in the left half (the space before BROS)
    band = white_fill(nl)
    band[: int(nl.shape[0] * 0.45)] = False
    letters = runs(band.sum(0) > 0)
    half = [k for k in range(len(letters) - 1) if letters[k][1] < nl.shape[1] / 2]
    k = max(half, key=lambda k: letters[k + 1][0] - letters[k][1])
    # the row really starts where MARIO's fill is solid (bits of SUPER dip lower)
    rows = band[:, letters[0][0]:letters[k][1] + 1].sum(1)
    band[: int(np.argmax(rows > 0.3 * rows.max()))] = False
    Image.fromarray(cut_columns(nl, band, letters[0][0], letters[k][1])).save(os.path.join(out, "LAUNCHER_MARIO.png"))
    print("wrote launcher title art to", out)


if __name__ == "__main__":
    main()
