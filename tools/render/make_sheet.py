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


def feet_and_top_anim(ch, anim):
    pts = ch.view_points(pose(anim, 0, ch), YAW)
    return pts, pts[:, 1].min(), pts[:, 1].max()


def feet_and_top(ch, A, r):
    pts = ch.view_points(pose(Chr0(r, A["wait"]), 0, ch), YAW)
    return pts, pts[:, 1].min(), pts[:, 1].max()


class Anims:
    """Animation lookup: the shared set, with a Toad slot's own versions
    (prefix + name, e.g. KB_wait) taking precedence when given."""
    def __init__(self, r, A, toad=None, prefix="KB_"):
        self.r, self.A, self.toad, self.prefix = r, A, toad, prefix

    def is_toad(self, name):
        return bool(self.toad) and self.prefix + name in self.toad[1]

    def __getitem__(self, name):
        if self.is_toad(name):
            return Chr0(self.toad[0], self.toad[1][self.prefix + name])
        return Chr0(self.r, self.A[name])


# States where the mod uses the half-height body (crouch, ground pound): that
# body's centre is a quarter of the standing height lower, so these frames are
# pinned that much lower to keep the feet on the ground (tools/render/low_pivots.py
# applies the same to sheets made before this).
LOW_STATES = ("CROUCH", "POUNDHANG", "POUND", "POUNDLAND")


def low_pivot_shift(sprite_name):
    state = sprite_name.split("_")[1]
    return round(BOX_H * PX_PER_UNIT / 4) if state in LOW_STATES else 0


# grounded poses: for characters with their own (dress) animations, each frame
# sits on its own lowest point, so the hem rests on the ground whatever the
# animation does with the root
GROUND_STATES = ("IDLE", "WALK", "RUN", "DASH", "SKID", "CROUCH", "CARRY", "CARRYWALK", "THROW", "POUNDLAND")


def build(ch, char_id, ppu, A, r, out_dir, states=STATES, sheet_name=None, shift_y=0, toad=None, prefix="KB_",
          snap_ground=False):
    sheet_name = sheet_name or f"{char_id}_SHEET_1"
    anims = Anims(r, A, toad, prefix)
    pts, feet_y, _ = feet_and_top(ch, A, r)                 # ground line: the shared "wait"
    anchor = np.array([(pts[:, 0].min() + pts[:, 0].max()) / 2, feet_y, 0])
    # the Toad file's moves place the root at a different height: shift them so
    # their standing feet land on the same ground line
    toad_anchor = anchor
    if toad and anims.is_toad("wait"):
        _, toad_feet, _ = feet_and_top_anim(ch, anims["wait"])
        toad_anchor = anchor + np.array([0, toad_feet - feet_y, 0])
    pivot = (CELL_W // 2, CELL_H // 2 - 10)       # leaves ~63 px below the feet for flips
    feet_px = (pivot[0], pivot[1] + BOX_H * PX_PER_UNIT / 2)

    frames, counts = [], {}
    for state, anim_name, spec in states:
        anim = anims[anim_name]
        frame_anchor = toad_anchor if anims.is_toad(anim_name) else anchor
        if isinstance(spec, str) and spec.startswith("yaw"):     # "yawN" or "yawN@frame"
            n, _, fr = spec[3:].partition("@")
            n, fr = int(n), float(fr) if fr else anim.frames / 2
            jobs = [(fr, YAW + k * 360 / n) for k in range(n)]
        else:
            jobs = [(fr, YAW) for fr in spec]
        counts[state] = len(jobs)
        for i, (fr, yaw) in enumerate(jobs):
            local = pose(anim, fr, ch)
            if snap_ground and state in GROUND_STATES:
                low = ch.view_points(local, yaw)[:, 1].min()
                frame_anchor = np.array([anchor[0], low, 0])
            pad = (CELL_H - CELL_W) // 2                     # render square, crop to width
            img, _, _ = ch.render(local, size=CELL_H, yaw=yaw, ppu=ppu,
                                  anchor=frame_anchor, origin=(feet_px[0] + pad, feet_px[1] + shift_y))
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
        entries.append((name, x, y, CELL_W, CELL_H, px, pivot[1] + low_pivot_shift(name)))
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


# Optional characters from fan mods (README "Bonus characters"). The player
# unzips each mod into its folder next to AB Mario.exe; the archives listed are
# found there (any subfolder) and unpacked into the NSMBW extract, where
# render.py's entries for these ids look. anims: the mod's own animations, used
# instead of the game's for its characters.
BONUS = {
    "Wario and Waluigi": {"ids": ("WARIO", "WALUIGI"),
                          "arcs": {"Kinopio.arc": "KinopioKTH"}, "anims": None},
    "Rosalina and Daisy": {"ids": ("ROSALINA", "DAISY"),
                           "arcs": {"Kinopio.arc": "KinopioRD", "P_rcha.arc": "P_rchaRD", "K_rcha.arc": "K_rchaRD"},
                           "anims": "P_rchaRD", "toad_anims": "K_rchaRD"},
    "Peach": {"ids": ("PEACH",),
              "arcs": {"Kinopio.arc": "KinopioPD", "P_rcha.arc": "P_rchaPD", "K_rcha.arc": "K_rchaPD"},
              "anims": "P_rchaPD", "toad_anims": "K_rchaPD"},
    "Toadette": {"ids": ("TOADETTE",), "arcs": {"Kinopio.arc": "KinopioTT"}, "anims": None},
}
# toad_anims: the Toad slot's own versions of some moves (K_rcha: KB_wait,
# KB_roll_jump, KB_stoop... / PLKB_* for the propeller suit). NSMBW uses them
# instead of the shared ones for whoever is in a Toad slot, and the princess mods
# animate the dress there - the shared "wait" leaves their arms in the T-pose.


MAX_BONUS_HEIGHT = 1.2       # x Mario's standing height (Luigi is ~1.1)
PROP_SHIFT = 40              # px lower for mods with their own (taller) propeller poses


def bonus_of(cid):
    return next(((folder, b) for folder, b in BONUS.items() if cid in b["ids"]), (None, None))


def bonus_dir(out_dir, folder):
    """<launcher>/Bonus Characters/<folder> (the game being <launcher>/Game), or the
    older layout's <game>/<folder>."""
    game = os.path.abspath(os.path.join(out_dir, "..", "..", ".."))   # <game>/data/images/base
    for cand in (os.path.join(game, "..", "Bonus Characters", folder),
                 os.path.join(game, "Bonus Characters", folder), os.path.join(game, folder)):
        if os.path.isdir(cand):
            return os.path.abspath(cand)
    return os.path.abspath(os.path.join(game, "..", "Bonus Characters", folder))


def prepare_bonus(extract, out_dir, folder, arcs):
    """Unpack a bonus mod's archives from <game>/<folder> into the extract."""
    src = bonus_dir(out_dir, folder)
    found = {}
    for root, _d, files in os.walk(src):
        for f in files:
            for want in arcs:
                # prefer the copy in an Object folder (mods ship cutscene copies too)
                if f.lower() == want.lower() and (want not in found or "object" in root.lower()):
                    found[want] = os.path.join(root, f)
    missing = [a for a, dest in arcs.items()
               if a not in found and not os.path.exists(os.path.join(extract, dest, "g3d", "model.brres"))]
    if missing:
        sys.exit(f"{folder}: put the contents of the mod's zip in {src} (see the README.txt there), "
                 f"then run this again. Missing: {', '.join(missing)}")
    sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
    import u8_extract                                             # tools/u8_extract.py
    for a, path in found.items():
        u8_extract.extract(path, os.path.join(extract, arcs[a]))


def main():
    extract, anims_path, out_dir, frames_lua = sys.argv[1:5]
    ids = sys.argv[5:] or ["MARIO", "LUIGI", "YTOAD", "BTOAD"]
    for folder, b in BONUS.items():
        if any(i in b["ids"] for i in ids):
            prepare_bonus(extract, out_dir, folder, b["arcs"])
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
        # a bonus mod's own animations for its characters (frame counts are set by
        # STATES, so they still match everyone else's)
        _folder, b = bonus_of(cid)
        cr, cA, toad = r, A, None
        if b and b["anims"]:
            cr, cf = open_brres(os.path.join(extract, b["anims"], "g3d", "model.brres"))
            cA = cf["AnmChr(NW4R)"]
        if b and b.get("toad_anims"):
            tr, tf = open_brres(os.path.join(extract, b["toad_anims"], "g3d", "model.brres"))
            toad = (tr, tf["AnmChr(NW4R)"])
        # mod characters taller than MAX_BONUS_HEIGHT x Mario are scaled down to it,
        # so they don't dwarf the others or poke out of the sprite cells
        cppu = ppu
        if b:
            _, cfeet, ctop = (feet_and_top_anim(ch, Anims(cr, cA, toad)["wait"]) if toad
                              else feet_and_top(ch, cA, cr))
            tall = (ctop - cfeet) / (top - feet)
            if tall > MAX_BONUS_HEIGHT:
                cppu = ppu * MAX_BONUS_HEIGHT / tall
                print(f"{cid}: {tall:.2f}x Mario's height -> scaled to {MAX_BONUS_HEIGHT}x")
        counts = build(ch, cid, cppu, cA, cr, out_dir, toad=toad, snap_ground=bool(b and b["anims"]))
        # the squashed frame (jumped on by another player), from the standing one
        from squish import add_squish
        add_squish(os.path.join(out_dir, f"{cid}_SHEET_1.png"), os.path.join(out_dir, f"{cid}_SHEET_1.dat"))
        prop = Mario.character(extract, cid, propeller=True)
        # tall mod characters' propeller poses lift them up out of the cell top:
        # draw those frames lower (they're only shown in mid-air)
        counts.update(build(prop, cid, cppu, cA, cr, out_dir, PROP_STATES, f"{cid}_SHEET_2",
                            shift_y=PROP_SHIFT if b and b["anims"] else 0, toad=toad, prefix="PLKB_"))

    with open(frames_lua, "w", newline="\n") as fh:
        fh.write("-- generated by tools/render/make_sheet.py: frames per player state\n")
        fh.write("MARIO_FRAMES = {\n")
        for state, _, _ in STATES + PROP_STATES:
            fh.write(f"  {state} = {counts[state]},\n")
        fh.write("}\n")
        fh.write(f"MARIO_BOX = {{ w = {BOX_W}, h = {BOX_H} }}\n")


if __name__ == "__main__":
    main()
