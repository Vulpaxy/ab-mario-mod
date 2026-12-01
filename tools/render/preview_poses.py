"""Render a contact sheet of animation poses (for checking the renderer).

Usage: python -I preview_poses.py <Mario model.brres> <P_rcha model.brres> <out.png> [anim:frame ...]
"""
import os
import sys

from PIL import Image, ImageDraw

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from brres import open_brres          # noqa: E402
from chr0 import Chr0                  # noqa: E402
from render import Mario, srt          # noqa: E402

DEFAULT = ["wait:0", "walk:10", "run:0", "run:15", "b_dash:0", "jump:6", "jumped:0", "spin_jump:0",
           "hipat:0", "hiped:0", "wall_wait:0", "w_jump1:0", "turn:0", "slip:0"]


def pose(anim, frame, mario):
    return {b.name: srt(*anim.bones[b.name].srt(frame, b)) for b in mario.body.bones if b.name in anim.bones}


def main():
    model, anims_path, out = sys.argv[1:4]
    wanted = sys.argv[4:] or DEFAULT
    mario = Mario(model)
    r, f = open_brres(anims_path)
    A = f["AnmChr(NW4R)"]
    size, cols = 160, 7
    rows = (len(wanted) + cols - 1) // cols
    sheet = Image.new("RGBA", (cols * size, rows * (size + 14)), (90, 140, 200, 255))
    d = ImageDraw.Draw(sheet)
    scale = center = None
    for i, spec in enumerate(wanted):
        name, frame = spec.split(":")
        anim = Chr0(r, A[name])
        img, c, s = mario.render(local=pose(anim, float(frame), mario), size=size, yaw=25,
                                 scale=scale, center=center)
        if scale is None:
            scale, center = s * 0.8, c          # same framing for every pose
            img, _, _ = mario.render(local=pose(anim, float(frame), mario), size=size, yaw=25,
                                     scale=scale, center=center)
        x, y = (i % cols) * size, (i // cols) * (size + 14)
        sheet.alpha_composite(img, (x, y + 14))
        d.text((x + 4, y + 1), f"{name} {frame}/{anim.frames}", fill=(255, 255, 255, 255))
    sheet.save(out)
    print("saved", out)


if __name__ == "__main__":
    main()
