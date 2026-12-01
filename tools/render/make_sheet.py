"""Render the player characters' animation frames into sprite sheets the game can load.

Usage: python -I make_sheet.py <NSMBW extract dir> <P_rcha model.brres> <game data/images/base> <frames.lua> [IDS...]

For each character (MARIO LUIGI YTOAD BTOAD by default) writes <ID>_SHEET_1
(moves) and <ID>_SHEET_2 (propeller suit) .png + .dat into the game's
data/images/base. Sprites are named <ID>_<STATE>_<R|L>_<n>; all characters stay
installed so up to 4 players can each be someone different.
<frames.lua> holds the frame counts and physics box the mod reads.

Every frame shares one framing: the pivot is the centre of the physics box
(BOX_W x BOX_H units, feet on its bottom edge). All characters use Mario's
pixel scale, so Luigi is taller and the Toads shorter, as in NSMBW.
The PNG/DAT are renders of the user's own disc: keep them local, never commit.
"""
import os
import sys

import numpy as np
from PIL import Image

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from brres import open_brres          # noqa: E402
from chr0 import Chr0                  # noqa: E402
from render import Mario, srt          # noqa: E402
from spritedat import write_dat        # noqa: E402

PX_PER_UNIT = 20          # physicsToWorld in the level files
# Scale: a red bird (45 px, ~2.25 units) stands in for a Super Mushroom, and big
# Mario is about twice a mushroom's height in NSMBW.
HEIGHT_UNITS = 4.5        # Mario standing height (cap to feet)
BOX_W, BOX_H = 2.1, 4.3   # physics box (written to the frames file for the mod)
CELL_W, CELL_H = 144, 192   # tall cells: Toad's head swings low in flips
SHEET = 2048
YAW = 25
PREFIX = "PLAYER"

STATES = [
    ("IDLE",      "wait",      [0, 40, 80, 120]),
    ("WALK",      "walk",      [i * 59 / 6 for i in range(6)]),
    ("RUN",       "run",       [i * 60 / 6 for i in range(6)]),
    ("DASH",      "b_dash",    [i * 61 / 6 for i in range(6)]),
    ("JUMP",      "jump",      [8]),
    ("JUMP2",     "2jump1",    [6]),                               # triple jump: 2nd
    ("JUMP3",     "roll_jump", [i * 33 / 8 for i in range(8)]),    # triple jump: 3rd (flip)
    ("FALL",      "jump2",     [1]),
    ("SPIN",      "spin_jump", "yaw8"),          # spin jump: tucked, several turns
    ("TWIRL",     "spin_jump3", "yaw6@5"),       # mid-air twirl: arms out, one quick turn
    ("POUNDHANG", "hipsr",     [0, 3, 6, 9]),
    ("POUND",     "hipat",     [2]),
    ("POUNDLAND", "hiped",     [1]),
    ("WALL",      "wall_wait", [0]),
    ("WALLJUMP",  "w_jump1",   [4]),
    ("SKID",      "turn",      [2]),
    ("CROUCH",    "stoop",     [0]),
    ("CARRY",     "carry_wait", [0]),                               # holding a bird
    ("CARRYWALK", "carry_walk", [i * 60 / 6 for i in range(6)]),
    ("THROW",     "carry_throw", [12]),
]

# propeller suit (NSMBW PL* models), on PLAYER_SHEET_2
PROP_STATES = [
    ("PROPRISE",  "spin_jump3", "yaw8@5"),      # shooting up, arms out, spinning
    ("PROPFLOAT", "jump2", "yaw8@1"),           # drifting down under the propeller (fall pose, turning)
    ("PROPDRILL", "spin_jump", "yaw8@1"),       # drill: tucked, spinning fast
]


REF = None      # Mario: the skeleton the shared animations were authored on


def pose(anim, frame, ch):
    """Retarget an animation onto ch: rotations/scales as animated; translations
    as the character's own rest offset plus the animated change from Mario's rest
    pose, scaled by body size (else Toad's head sits at Mario's neck height)."""
    ref = REF or ch
    k = 1.0
    if ref is not ch:
        a, b = ch.body.bone_by_name.get("face_1"), ref.body.bone_by_name.get("face_1")
        if a is not None and b is not None and abs(b.bind[1, 3]) > 1e-6:
            k = a.bind[1, 3] / b.bind[1, 3]
    out = {}
    for b in ch.body.bones:
        # the animations name the root after Mario; other characters' roots differ
        key = b.name if b.name in anim.bones else ("mario_all_root" if b.name.endswith("_all_root") else None)
        if key not in anim.bones:
            continue
        rb = ref.body.bone_by_name.get(key) or ref.body.bone_by_name.get(b.name) or b
        s, r, t = anim.bones[key].srt(frame, rb)
        t = [own + (v - rest) * k for own, v, rest in zip(b.trans, t, rb.trans)]
        # scale relative to the character's own rest scale (KTH's Wario/Waluigi
        # scale their root bone 1.7x; animations that key it to 1 shrank them)
        s = [v * (own / rest if rest else 1.0) for v, own, rest in zip(s, b.scale, rb.scale)]
        out[b.name] = srt(s, r, t)
    return out


def feet_and_top(ch, A, r):
    pts = ch.view_points(pose(Chr0(r, A["wait"]), 0, ch), YAW)
    return pts, pts[:, 1].min(), pts[:, 1].max()


def build(ch, char_id, ppu, A, r, out_dir, states=STATES, sheet_name=None):
    sheet_name = sheet_name or f"{char_id}_SHEET_1"
    pts, feet_y, _ = feet_and_top(ch, A, r)
    anchor = np.array([(pts[:, 0].min() + pts[:, 0].max()) / 2, feet_y, 0])
    pivot = (CELL_W // 2, CELL_H // 2 - 10)       # leaves ~63 px below the feet for flips
    feet_px = (pivot[0], pivot[1] + BOX_H * PX_PER_UNIT / 2)

    frames, counts = [], {}
    for state, anim_name, spec in states:
        anim = Chr0(r, A[anim_name])
        if isinstance(spec, str) and spec.startswith("yaw"):     # "yawN" or "yawN@frame"
            n, _, fr = spec[3:].partition("@")
            n, fr = int(n), float(fr) if fr else anim.frames / 2
            jobs = [(fr, YAW + k * 360 / n) for k in range(n)]
        else:
            jobs = [(fr, YAW) for fr in spec]
        counts[state] = len(jobs)
        for i, (fr, yaw) in enumerate(jobs):
            pad = (CELL_H - CELL_W) // 2                     # render square, crop to width
            img, _, _ = ch.render(pose(anim, fr, ch), size=CELL_H, yaw=yaw, ppu=ppu,
                                  anchor=anchor, origin=(feet_px[0] + pad, feet_px[1]))
            img = img.crop((pad, 0, pad + CELL_W, CELL_H))
            frames.append((f"{char_id}_{state}_R_{i}", img))
            frames.append((f"{char_id}_{state}_L_{i}", img.transpose(Image.FLIP_LEFT_RIGHT)))

    cols, rows = SHEET // CELL_W, SHEET // CELL_H
    if len(frames) > cols * rows:
        sys.exit(f"{len(frames)} frames do not fit in a {SHEET} sheet")
    sheet = Image.new("RGBA", (SHEET, SHEET), (0, 0, 0, 0))
    entries = []
    for i, (name, img) in enumerate(frames):
        x, y = (i % cols) * CELL_W, (i // cols) * CELL_H
        sheet.paste(img, (x, y))
        px = pivot[0] if "_R_" in name else CELL_W - pivot[0]
        entries.append((name, x, y, CELL_W, CELL_H, px, pivot[1]))
    # The game's sheets use premultiplied alpha (colour <= alpha everywhere);
    # straight alpha shows up in game as a white/light outline.
    a = np.asarray(sheet).astype(np.float32)
    a[..., :3] *= a[..., 3:4] / 255.0
    sheet = Image.fromarray(np.round(a).astype(np.uint8), "RGBA")
    d = out_dir
    os.makedirs(d, exist_ok=True)
    sheet.save(os.path.join(d, f"{sheet_name}.png"))
    write_dat(os.path.join(d, f"{sheet_name}.dat"), f"{sheet_name}.png", entries)
    print(f"{char_id:6s} {len(frames)} sprites -> {os.path.join(d, sheet_name)}")
    return counts


BONUS_IDS = ("WARIO", "WALUIGI")
BONUS_FOLDER = "Wario and Waluigi"      # next to AB Mario.exe in the game folder


def prepare_bonus(extract, out_dir):
    """Wario/Waluigi come from KTH's optional mod (README "Bonus characters"): the
    player unzips it into <game>/Wario and Waluigi. Unpack its Kinopio.arc as
    <extract>/KinopioKTH, where render.py's WARIO/WALUIGI entries look."""
    target = os.path.join(extract, "KinopioKTH")
    game = os.path.abspath(os.path.join(out_dir, "..", "..", ".."))   # <game>/data/images/base
    folder = os.path.join(game, BONUS_FOLDER)
    arcs = [os.path.join(root, f) for root, _d, files in os.walk(folder) for f in files if f.lower() == "kinopio.arc"]
    if arcs:
        sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
        import u8_extract                                         # tools/u8_extract.py
        u8_extract.extract(arcs[0], target)
        return
    if not os.path.exists(os.path.join(target, "g3d", "model.brres")):
        sys.exit(f"Wario/Waluigi: put the contents of KTH's mod zip in {folder} "
                 "(see the README.txt there), then run this again.")


def main():
    extract, anims_path, out_dir, frames_lua = sys.argv[1:5]
    ids = sys.argv[5:] or ["MARIO", "LUIGI", "YTOAD", "BTOAD"]
    if any(i in BONUS_IDS for i in ids):
        prepare_bonus(extract, out_dir)
    r, f = open_brres(anims_path)
    A = f["AnmChr(NW4R)"]
    # one pixel scale for everyone, set by Mario's standing height
    global REF
    mario = Mario.character(extract, "MARIO")
    REF = mario
    _, feet, top = feet_and_top(mario, A, r)
    ppu = HEIGHT_UNITS * PX_PER_UNIT / (top - feet)
    counts = None
    for cid in ids:
        ch = mario if cid == "MARIO" else Mario.character(extract, cid)
        counts = build(ch, cid, ppu, A, r, out_dir)
        prop = Mario.character(extract, cid, propeller=True)
        counts.update(build(prop, cid, ppu, A, r, out_dir, PROP_STATES, f"{cid}_SHEET_2"))

    with open(frames_lua, "w", newline="\n") as fh:
        fh.write("-- generated by tools/render/make_sheet.py: frames per player state\n")
        fh.write("MARIO_FRAMES = {\n")
        for state, _, _ in STATES + PROP_STATES:
            fh.write(f"  {state} = {counts[state]},\n")
        fh.write("}\n")
        fh.write(f"MARIO_BOX = {{ w = {BOX_W}, h = {BOX_H} }}\n")


if __name__ == "__main__":
    main()
