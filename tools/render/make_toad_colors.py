"""Make extra Toads by recolouring Blue Toad's sprite sheets (from make_sheet.py).

Usage: python -I make_toad_colors.py <game data/images/base>

Reads BTOAD_SHEET_1/2 (.png + .dat) and writes RTOAD, OTOAD, GTOAD and PTOAD
(red, orange, green, purple) the same way: <ID>_SHEET_<n>.png (premultiplied
alpha, like the game's own) and .dat with the sprites renamed BTOAD_* -> <ID>_*.
Only Blue Toad's blue (cap spots, vest) changes; skin, eyes and shoes stay.
They're renders of the user's own disc: keep them local, never commit.
"""
import os
import sys

import numpy as np
from PIL import Image

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from spritedat import read_dat, write_dat  # noqa: E402

# id: (hue in degrees, saturation factor, brightness factor)
COLORS = {
    "RTOAD": (358, 1.05, 1.05),
    "OTOAD": (26, 1.10, 1.25),
    "GTOAD": (125, 1.00, 1.00),
    "PTOAD": (282, 0.95, 1.05),
}
BLUE = (185, 265)          # Blue Toad's hue band
MIN_SAT = 0.25


def rgb_to_hsv(rgb):
    r, g, b = rgb[..., 0], rgb[..., 1], rgb[..., 2]
    mx, mn = rgb.max(-1), rgb.min(-1)
    d = mx - mn
    safe = np.maximum(d, 1e-6)
    h = np.zeros_like(mx)
    h = np.where(mx == r, ((g - b) / safe) % 6, h)
    h = np.where(mx == g, (b - r) / safe + 2, h)
    h = np.where(mx == b, (r - g) / safe + 4, h)
    h = np.where(d > 1e-6, h * 60, 0)
    s = np.where(mx > 0, d / np.maximum(mx, 1e-6), 0)
    return h, s, mx


def hsv_to_rgb(h, s, v):
    c = v * s
    hp = (h % 360) / 60
    x = c * (1 - np.abs(hp % 2 - 1))
    z = np.zeros_like(h)
    conds = [hp < 1, hp < 2, hp < 3, hp < 4, hp < 5, hp >= 5]
    rs = [c, x, z, z, x, c]
    gs = [x, c, c, x, z, z]
    bs = [z, z, x, c, c, x]
    r = np.select(conds, rs); g = np.select(conds, gs); b = np.select(conds, bs)
    m = v - c
    return np.stack([r + m, g + m, b + m], -1)


def recolor(png, hue, sat_k, val_k):
    im = np.asarray(Image.open(png).convert("RGBA")).astype(np.float32) / 255.0
    a = im[..., 3:4]
    rgb = np.where(a > 0, im[..., :3] / np.maximum(a, 1e-6), 0)          # un-premultiply
    h, s, v = rgb_to_hsv(rgb)
    mask = (h > BLUE[0]) & (h < BLUE[1]) & (s > MIN_SAT) & (im[..., 3] > 0)
    new = hsv_to_rgb(np.full_like(h, hue), np.clip(s * sat_k, 0, 1), np.clip(v * val_k, 0, 1))
    rgb = np.where(mask[..., None], new, rgb)
    out = np.concatenate([np.clip(rgb, 0, 1) * a, a], -1)                # premultiply again
    return Image.fromarray((out * 255 + 0.5).astype(np.uint8))


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    d = sys.argv[1]
    for n in (1, 2):
        src = os.path.join(d, f"BTOAD_SHEET_{n}")
        if not os.path.exists(src + ".dat"):
            sys.exit(src + ".dat missing - run make_sheet.py first")
        _tex, sprites, _ = read_dat(src + ".dat")
        for cid, (hue, sk, vk) in COLORS.items():
            sheet = f"{cid}_SHEET_{n}"
            recolor(src + ".png", hue, sk, vk).save(os.path.join(d, sheet + ".png"))
            renamed = [(cid + name[len("BTOAD"):], *rect) for name, rect in sprites.items()]
            write_dat(os.path.join(d, sheet + ".dat"), sheet + ".png", renamed)
            print("wrote", sheet)


if __name__ == "__main__":
    main()
