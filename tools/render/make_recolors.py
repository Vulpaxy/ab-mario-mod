"""Make extra characters by recolouring rendered ones (sheets from make_sheet.py).

Usage: python -I make_recolors.py <game data/images/base>

  RTOAD OTOAD GTOAD PTOAD   red, orange, green, purple Toad   (from BTOAD)
  YMARIO                    Yellow Mario: yellow cap/shirt, purple overalls (from MARIO)
  PLUIGI                    Purple Luigi: purple cap/shirt, dark overalls  (from LUIGI)
  RWARIO GWALUIGI           Red Wario / Green Waluigi, coloured like Mario / Luigi (from
                            WARIO / WALUIGI - KTH's optional mod; skipped if not installed)

Each is written like the source: <ID>_SHEET_<n>.png (premultiplied alpha, like the
game's own) and .dat with the sprites renamed <SRC>_* -> <ID>_*. Only the listed
colours change (by hue and saturation); skin, eyes' whites, hair and shoes stay.
They're renders of the user's own disc: keep them local, never commit.
"""
import os
import sys

import numpy as np
from PIL import Image

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from spritedat import read_dat, write_dat  # noqa: E402

# hue bands (degrees; lo > hi wraps through 0) and the minimum saturation that
# counts as that colour
BLUE_TOAD = ((185, 265), 0.25)     # Blue Toad's cap spots and vest
RED = ((335, 12), 0.40)            # Mario's cap and shirt (skin/hair are hue 14-30)
GREEN = ((80, 160), 0.35)          # Luigi's cap and shirt
OVERALLS = ((214, 250), 0.35)      # the brothers' blue overalls (their eyes are ~204)
# KTH's Wario / Waluigi (optional mod, see README "Bonus characters")
WARIO_YELLOW = ((41, 72), 0.85)    # cap, shirt, propeller suit (skin ~15-30, sat ~0.5)
WARIO_PURPLE = ((300, 330), 0.70)  # overalls (his pink nose is ~339, sat ~0.55)
WARIO_GREEN = ((90, 160), 0.60)    # shoes
W_EMBLEM = ((200, 290), 0.20)      # the blue W
WALUIGI_PURPLE = ((250, 296), 0.85)  # cap, shirt, propeller suit
WALUIGI_SHOES = ((12, 34), 0.92)   # orange shoes (his skin is the same hue, sat 0.5-0.77)
GAMMA_EMBLEM = ((38, 72), 0.20)    # the yellow symbol on his cap

def EMBLEM(band):
    """That colour, but only inside a white circle (the M/L on the cap)."""
    # inside the circle even a pale tint is the letter (on the small cap it's
    # only a few pixels, blended with the white)
    return (band[0], 0.12, "emblem")


def NOT_IN_WHITE(band):
    """That colour, except where it's surrounded by white (the brothers' blue eyes)."""
    return (band[0], band[1], "outside")


# new id: (source id, [(band, (target hue, saturation factor, brightness factor)), ...]);
# swaps apply in order and each pixel changes once
RECOLORS = {
    "RTOAD": ("BTOAD", [(BLUE_TOAD, (358, 1.05, 1.05))]),
    "OTOAD": ("BTOAD", [(BLUE_TOAD, (26, 1.10, 1.25))]),
    "GTOAD": ("BTOAD", [(BLUE_TOAD, (125, 1.00, 1.00))]),
    "PTOAD": ("BTOAD", [(BLUE_TOAD, (282, 0.95, 1.05))]),
    # the cap letter (EMBLEM: the colour inside the white circle) gets its own colour
    "YMARIO": ("MARIO", [(EMBLEM(RED), (222, 0.90, 1.10)), (RED, (52, 0.95, 1.55)), (NOT_IN_WHITE(OVERALLS), (282, 0.85, 0.95))]),
    "PLUIGI": ("LUIGI", [(EMBLEM(GREEN), (52, 0.95, 1.55)), (GREEN, (278, 0.90, 0.85)), (NOT_IN_WHITE(OVERALLS), (240, 0.75, 0.45))]),
    # Mario- and Luigi-coloured versions of KTH's Wario and Waluigi
    "RWARIO": ("WARIO", [(EMBLEM(W_EMBLEM), (0, 0.95, 1.0)), (WARIO_YELLOW, (0, 0.95, 0.8)),
                         (WARIO_PURPLE, (224, 0.95, 1.05)), (WARIO_GREEN, (24, 0.65, 1.1))]),
    "GWALUIGI": ("WALUIGI", [(EMBLEM(GAMMA_EMBLEM), (118, 0.9, 0.7)), (WALUIGI_PURPLE, (118, 0.9, 0.85)),
                             (WALUIGI_SHOES, (24, 0.65, 0.6))]),
}
OPTIONAL = {"RWARIO", "GWALUIGI"}   # only when the source mod's characters are installed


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


def in_band(h, band):
    lo, hi = band
    return (h > lo) & (h < hi) if lo < hi else (h > lo) | (h < hi)


def grow(mask, r):
    out = mask.copy()
    for dy in range(-r, r + 1):
        for dx in range(-r, r + 1):
            if dy * dy + dx * dx <= r * r:
                out |= np.roll(np.roll(mask, dy, 0), dx, 1)
    return out


def enclosed_by_white(white, r=3):
    """The cap's white circle with everything inside it (the M/L): white grown
    by r px to close the gaps where the letter touches the circle's edge, holes
    filled (whatever the transparent background can't reach), shrunk back by r."""
    from PIL import ImageDraw
    sealed = grow(white, r)
    img = Image.fromarray(np.where(sealed, 255, 0).astype(np.uint8)).copy()   # writable
    ImageDraw.floodfill(img, (0, 0), 128, thresh=0)
    disc = np.asarray(img) != 128                       # sealed white + its holes
    return ~grow(~disc, r)                              # shrink back


def recolor(png, swaps):
    im = np.asarray(Image.open(png).convert("RGBA")).astype(np.float32) / 255.0
    a = im[..., 3:4]
    rgb = np.where(a > 0, im[..., :3] / np.maximum(a, 1e-6), 0)          # un-premultiply
    h, s, v = rgb_to_hsv(rgb)
    visible = im[..., 3] > 0
    # solid white-ish pixels, incl. the circle's grey shading (not the faint
    # anti-aliased outline, which would wall in the whole character)
    white = (im[..., 3] > 0.9) & (s < 0.22) & (v > 0.45)
    inside = None
    out = rgb.copy()
    done = np.zeros(h.shape, bool)
    for spec, (hue, sat_k, val_k) in swaps:
        band, min_sat = spec[0], spec[1]
        mask = in_band(h, band) & (s > min_sat) & visible & ~done
        if len(spec) > 2:
            if inside is None:
                inside = enclosed_by_white(white)
            mask &= inside if spec[2] == "emblem" else ~inside
        new = hsv_to_rgb(np.full_like(h, hue), np.clip(s * sat_k, 0, 1), np.clip(v * val_k, 0, 1))
        out = np.where(mask[..., None], new, out)
        done |= mask
    out = np.concatenate([np.clip(out, 0, 1) * a, a], -1)               # premultiply again
    return Image.fromarray((out * 255 + 0.5).astype(np.uint8))


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    d = sys.argv[1]
    for cid, (src_id, swaps) in RECOLORS.items():
        for n in (1, 2):
            src = os.path.join(d, f"{src_id}_SHEET_{n}")
            if not os.path.exists(src + ".dat"):
                if cid in OPTIONAL:
                    print(f"skipped {cid}: {src_id} isn't installed (optional mod)")
                    break
                sys.exit(src + ".dat missing - run make_sheet.py first")
            _tex, sprites, _ = read_dat(src + ".dat")
            sheet = f"{cid}_SHEET_{n}"
            recolor(src + ".png", swaps).save(os.path.join(d, sheet + ".png"))
            renamed = [(cid + name[len(src_id):], *rect) for name, rect in sprites.items()]
            write_dat(os.path.join(d, sheet + ".dat"), sheet + ".png", renamed)
            print("wrote", sheet)


if __name__ == "__main__":
    main()
