"""Make the launcher's icon from the user's own copies of both games: Mario
(rendered from the NSMBW models) and the red bird (Angry Birds' art) in a
rounded sky-and-grass tile.

Usage: python -I make_icon.py <NSMBW extract dir> <P_rcha model.brres> <game data dir> [<out dir>]

(the first two arguments are the same as for make_sheet.py)

Writes <out dir>/LAUNCHER_ICON.ico (16-256 px) and LAUNCHER_ICON.png; default
<out dir> is <game data dir>/images/base. AB Mario.exe shows it as its window
and taskbar icon; point a shortcut's icon at the .ico for the desktop. Keep it
local: it is made of both games' art.
"""
import os
import sys

import numpy as np
from PIL import Image, ImageDraw

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import make_sheet  # noqa: E402
from make_logo import game_sprite  # noqa: E402

S = 256


def crop_visible(img):
    a = np.asarray(img)[..., 3]
    ys, xs = np.nonzero(a > 8)
    return img.crop((xs.min(), ys.min(), xs.max() + 1, ys.max() + 1))


def render_mario(extract, anims):
    r, f = make_sheet.open_brres(anims)
    A = f["AnmChr(NW4R)"]
    mario = make_sheet.Mario.character(extract, "MARIO")
    make_sheet.REF = mario
    img, _, _ = mario.render(make_sheet.pose(make_sheet.Chr0(r, A["wait"]), 0, mario), size=768, yaw=make_sheet.YAW)
    return crop_visible(img.convert("RGBA"))


def straight(img):
    """The renderer's output is premultiplied (for the game); un-premultiply for compositing."""
    a = np.asarray(img).astype(np.float32)
    al = a[..., 3:4] / 255.0
    rgb = np.where(al > 0, a[..., :3] / np.maximum(al, 1e-6), 0)
    return Image.fromarray(np.concatenate([np.clip(rgb, 0, 255), a[..., 3:4]], -1).astype(np.uint8))


def tile():
    big = 4 * S                                              # draw large, then smooth down
    bg = Image.new("RGBA", (big, big))
    top, bot = np.array([70, 160, 236]), np.array([176, 226, 255])
    t = np.linspace(0, 1, big)[:, None, None]
    grad = (top * (1 - t) + bot * t) * np.ones((1, big, 1))
    bg = Image.fromarray(np.concatenate([grad, np.full((big, big, 1), 255)], -1).astype(np.uint8))
    d = ImageDraw.Draw(bg)
    gy = int(big * 0.80)
    d.ellipse((-big * 0.2, gy - big * 0.22, big * 0.62, gy + big * 0.3), fill=(84, 182, 70, 255), outline=(36, 100, 34, 255), width=10)
    d.rectangle((0, gy, big, big), fill=(160, 98, 44, 255))          # dirt
    d.rectangle((0, gy, big, gy + big * 0.05), fill=(96, 196, 64, 255))   # grass
    d.line((0, gy, big, gy), fill=(36, 100, 34, 255), width=10)
    for x in range(0, big, big // 8):                              # ground blocks
        d.line((x, gy + big * 0.05, x, big), fill=(120, 70, 28, 255), width=6)
    mask = Image.new("L", (big, big), 0)
    ImageDraw.Draw(mask).rounded_rectangle((0, 0, big - 1, big - 1), radius=int(big * 0.2), fill=255)
    out = Image.new("RGBA", (big, big), (0, 0, 0, 0))
    out.paste(bg, (0, 0), mask)
    ImageDraw.Draw(out).rounded_rectangle((4, 4, big - 5, big - 5), radius=int(big * 0.2), outline=(30, 60, 110, 255), width=14)
    return out.resize((S, S), Image.LANCZOS)


def place(canvas, img, height, left=None, right=None, feet_y=None):
    w = round(img.width * height / img.height)
    im = img.resize((w, height), Image.LANCZOS)
    x = left if left is not None else right - w
    canvas.alpha_composite(im, (x, feet_y - height))


def main():
    if len(sys.argv) < 4:
        sys.exit(__doc__)
    extract, anims, data_dir = sys.argv[1:4]
    out = sys.argv[4] if len(sys.argv) > 4 else os.path.join(data_dir, "images", "base")
    os.makedirs(out, exist_ok=True)
    mario = straight(render_mario(extract, anims))
    bird = crop_visible(Image.fromarray(game_sprite(data_dir, "MENU_PC_ACTIVATE_POPUP_2", "ACTIVATE_POPUP_RED_BIRD")))
    bird = bird.transpose(Image.FLIP_LEFT_RIGHT)               # facing Mario
    icon = tile()
    feet = int(S * 0.86)
    place(icon, mario, int(S * 0.80), left=int(S * 0.10), feet_y=feet)
    place(icon, bird, int(S * 0.46), right=int(S * 0.95), feet_y=int(S * 0.94))
    icon.save(os.path.join(out, "LAUNCHER_ICON.png"))
    icon.save(os.path.join(out, "LAUNCHER_ICON.ico"), sizes=[(16, 16), (24, 24), (32, 32), (48, 48), (64, 64), (128, 128), (256, 256)])
    print("wrote", os.path.join(out, "LAUNCHER_ICON.ico"))


if __name__ == "__main__":
    main()
