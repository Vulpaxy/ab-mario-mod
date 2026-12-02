"""Software renderer for the NSMBW Mario model (body + head) to RGBA sprites.

Orthographic side view, textured, simple diffuse lighting, z-buffer, rendered
at SUPERSAMPLE x and downscaled for anti-aliasing. Reads only files extracted
from the user's own disc; output stays local.
"""
import math
import os
import sys

import numpy as np
from PIL import Image

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from brres import open_brres          # noqa: E402
from mdl0 import Model                 # noqa: E402
from tex0 import read_tex0             # noqa: E402

SUPERSAMPLE = 4
HIDDEN_MATERIALS = {"mat_player_hair"}
# NSMBW draws the eyes over the face skin; without this the far eye sinks into
# the face and he looks one-eyed. View-space units toward the camera.
DEPTH_BIAS = {"mat_player_eye": 0.1}
# Texture-coordinate scale per material (the eye texture is one eye; the
# material stretches it x2 with mirror wrap so the second eye is its mirror).
UV_SCALE = {"mat_player_eye": (2.0, 1.0)}
LIGHT = np.array([0.35, 0.6, 0.72])
LIGHT = LIGHT / np.linalg.norm(LIGHT)


def rot_xyz(rx, ry, rz):
    """NW4R Euler rotation (degrees): R = Rz * Ry * Rx."""
    x, y, z = (math.radians(a) for a in (rx, ry, rz))
    cx, sx, cy, sy, cz, sz = math.cos(x), math.sin(x), math.cos(y), math.sin(y), math.cos(z), math.sin(z)
    rxm = np.array([[1, 0, 0], [0, cx, -sx], [0, sx, cx]])
    rym = np.array([[cy, 0, sy], [0, 1, 0], [-sy, 0, cy]])
    rzm = np.array([[cz, -sz, 0], [sz, cz, 0], [0, 0, 1]])
    return rzm @ rym @ rxm


def srt(scale, rot, trans):
    m = np.eye(4)
    m[:3, :3] = rot_xyz(*rot) @ np.diag(scale)
    m[:3, 3] = trans
    return m


# character id -> (archive folder, body model, head model, texture swaps)
CHARACTERS = {
    "MARIO":  ("Mario",   "MB_model", "MH_model", {}),
    "LUIGI":  ("Luigi",   "LB_model", "LH_model", {}),
    # Kinopio.arc holds every Toad; colours are texture variants
    "BTOAD":  ("Kinopio", "KB_model", "KH_model", {}),
    "YTOAD":  ("Kinopio", "KB_model", "KH_model", {"player_body.0": "player_body.3",
                                                   "player_head.0": "player_head.3"}),
    # optional: KTH's "Wario & Waluigi over Yellow/Blue Toad" mod (GameBanana 250282).
    # make_sheet.py unpacks its Kinopio.arc (from <game>/Wario and Waluigi) as
    # <extract>/KinopioKTH - Wario in Yellow Toad's slot, Waluigi in Blue Toad's
    "WARIO":   ("KinopioKTH", "KB_model", "KH_model", {"player_body.0": "player_body.3",
                                                      "player_head.0": "player_head.3"}),
    "WALUIGI": ("KinopioKTH", "KB_model", "KH_model", {}),
    # optional: Acht05's "Rosalina & Daisy for New & Newer SMBW" (GameBanana 671397),
    # unpacked as <extract>/KinopioRD - Daisy in Blue Toad's slot, Rosalina in
    # Yellow Toad's; they move with the mod's own animations (<extract>/P_rchaRD)
    # optional: StupidMarioBros1Fan's "Peach & Daisy" (its Daisy isn't used),
    # unpacked as <extract>/KinopioPD - Peach in Yellow Toad's slot, with the
    # same animations as Acht05's mod (which is based on it)
    "PEACH":    ("KinopioPD", "KB_model", "KH_model", {"player_body.0": "player_body.3",
                                                      "player_head.0": "player_head.3",
                                                      "player_eye.0": "player_eye.3"}),
    "DAISY":    ("KinopioRD", "KB_model", "KH_model", {}),
    "ROSALINA": ("KinopioRD", "KB_model", "KH_model", {"player_body.0": "player_body.3",
                                                      "player_head.0": "player_head.3",
                                                      "player_eye.0": "player_eye.3"}),
    # optional: Gary mame's "Toadette replaces Yellow Toad" (GameBanana 715623,
    # from Acht05's Toad & Toadette), unpacked as <extract>/KinopioTT
    "TOADETTE": ("KinopioTT", "KB_model", "KH_model", {"player_body.0": "player_body.3",
                                                      "player_head.0": "player_head.3",
                                                      "player_eye.0": "player_eye.3"}),
}


# propeller suit models (PL* in NSMBW; P* without L is the penguin suit)
PROPELLER = {
    "MARIO":  ("Mario",   "PLMB_model", "PLMH_model", {}),
    "LUIGI":  ("Luigi",   "PLLB_model", "PLLH_model", {}),
    "BTOAD":  ("Kinopio", "PLKB_model", "PLKH_model", {}),
    "YTOAD":  ("Kinopio", "PLKB_model", "PLKH_model", {"player_plbody.0": "player_plbody.1",
                                                       "player_plhead.0": "player_plhead.1"}),
    "WARIO":   ("KinopioKTH", "PLKB_model", "PLKH_model", {"player_plbody.0": "player_plbody.1",
                                                          "player_plhead.0": "player_plhead.1"}),
    "WALUIGI": ("KinopioKTH", "PLKB_model", "PLKH_model", {}),
    "PEACH":    ("KinopioPD", "PLKB_model", "PLKH_model", {"player_plbody.0": "player_plbody.1",
                                                          "player_eye.0": "player_eye.3"}),
    "DAISY":    ("KinopioRD", "PLKB_model", "PLKH_model", {}),
    "ROSALINA": ("KinopioRD", "PLKB_model", "PLKH_model", {"player_plbody.0": "player_plbody.1",
                                                          "player_eye.0": "player_eye.3"}),
    "TOADETTE": ("KinopioTT", "PLKB_model", "PLKH_model", {"player_plbody.0": "player_plbody.1",
                                                          "player_plhead.0": "player_plhead.1",
                                                          "player_eye.0": "player_eye.3"}),
}


class Mario:
    """Renders an NSMBW player character (Mario by default)."""
    def __init__(self, model_brres, body="MB_model", head="MH_model", tex_swap=None):
        r, f = open_brres(model_brres)
        models = f["3DModels(NW4R)"]
        self.body = Model(r, models[body])
        self.head = Model(r, models[head])
        self.tex_swap = tex_swap or {}
        self.textures = {}
        for name, off in f["Textures(NW4R)"].items():
            self.textures[name] = read_tex0(r, off)[1].astype(np.float32) / 255
        self.meshes = [self._mesh(self.body), self._mesh(self.head)]
        self._fix_flat_vertex_colors()

    def _fix_flat_vertex_colors(self):
        """Nintendo's models bake soft shading into their vertex colours (about
        0.2-1.0). A mesh with one flat colour everywhere (KTH's Wario/Waluigi:
        0.5, 0.39 on the propeller hood, 0 on Wario's hood face) carries no
        shading - multiplying by it only darkens - so render it at the original
        characters' typical brightness instead."""
        for meshes in self.meshes:
            for m in meshes:
                c = m["clr"]
                if c is not None and np.ptp(c[..., :3]) < 0.02 and c[..., :3].max() < 0.85:
                    m["clr"] = np.broadcast_to(np.array([0.9, 0.9, 0.9, 1.0]), c.shape).copy()

    @classmethod
    def character(cls, extract_dir, char_id, propeller=False):
        arc, body, head, swap = (PROPELLER if propeller else CHARACTERS)[char_id]
        return cls(os.path.join(extract_dir, arc, "g3d", "model.brres"), body, head, swap)

    def _mesh(self, model):
        """Flatten a model into arrays per material for fast transforms."""
        out = []
        for mat, poly, tris, pos, nrm, clr, uv in model.triangles():
            # mat_player_hair is the cap-off hair; the game hides it while the
            # cap is on (it pokes through the cap otherwise)
            if not tris or mat["name"] in HIDDEN_MATERIALS:
                continue
            idx = lambda key, default=0: np.array([[v.get(key, default) for v in t] for t in tris])
            tex_name = self.tex_swap.get(mat["texture"], mat["texture"])
            out.append({
                "tex": self.textures.get(tex_name),
                "pos": pos[idx("pos")],                         # (n,3,3)
                "nrm": nrm[idx("nrm")] if nrm is not None else None,
                "clr": clr[idx("clr0")] if clr is not None else None,
                # Mario/Luigi's eye mesh covers half the eye texture (stretched x2 +
                # mirrored); Toad's already spans both halves (u up to ~2): no scale
                "uv": (uv[idx("tex0")] * (np.array(UV_SCALE.get(mat["name"], (1.0, 1.0)))
                                         if uv[:, 0].max() < 1.2 else 1.0)) if uv is not None else None,
                "mtx": idx("mtx"),                              # (n,3) node ids
                "bias": DEPTH_BIAS.get(mat["name"], 0.0),
            })
        return out

    # ------------------------------------------------------------ posing
    def body_worlds(self, local=None):
        """Model-space matrix per body bone node. local: {bone: 4x4} or None = bind pose."""
        worlds = {}
        for b in self.body.bones:                               # parents come first
            if local is None:
                worlds[b.node] = b.bind
            else:
                m = local.get(b.name, srt(b.scale, b.rot, b.trans))
                worlds[b.node] = (worlds[b.parent.node] @ m) if b.parent else m
        # smooth-skinned matrices: vertices are in model space, so blend skinning
        # matrices (world @ inverse bind) of the contributing bones
        for mid, parts in self.body.weighted.items():
            acc = np.zeros((4, 4))
            for node, wgt in parts:
                bone = self.body.bone_by_node.get(node)
                if bone is not None and node in worlds:
                    acc += wgt * (worlds[node] @ bone.inv_bind)
            worlds[mid] = acc
        return worlds

    def head_world(self, body_worlds):
        face = self.body.bone_by_name["face_1"]
        hb = self.head.bones[0]
        return body_worlds[face.node] @ srt(hb.scale, hb.rot, hb.trans)

    def head_worlds(self, body_worlds):
        """World matrix per head node. The head root hangs off the body's face_1;
        extra head bones (the propeller hat's blades, player_plp) chain from it."""
        out = {}
        root = self.head_world(body_worlds)
        for b in self.head.bones:                       # parents come first
            if b.parent is None:
                out[b.node] = root
            else:
                out[b.node] = out[b.parent.node] @ srt(b.scale, b.rot, b.trans)
        return out

    # ------------------------------------------------------------ drawing
    def view_points(self, local=None, yaw=0.0):
        """All vertex positions in view space (x right, y up, z toward camera)."""
        return self._gather(local, yaw)[0].reshape(-1, 3)

    def render(self, local=None, size=128, yaw=0.0, scale=None, center=None, ppu=None, anchor=None, origin=None):
        """Return (RGBA image size x size, center, scale). yaw turns Mario toward the camera.

        Fixed framing for sprite sheets: ppu = output pixels per model unit, anchor =
        view-space point placed at pixel `origin` (x, y)."""
        P, N, UV, C, tris_tex = self._gather(local, yaw)
        S = size * SUPERSAMPLE
        if ppu is not None:
            sx = (P[..., 0] - anchor[0]) * ppu * SUPERSAMPLE + origin[0] * SUPERSAMPLE
            sy = -(P[..., 1] - anchor[1]) * ppu * SUPERSAMPLE + origin[1] * SUPERSAMPLE
        else:
            if center is None:
                lo, hi = P.reshape(-1, 3).min(0), P.reshape(-1, 3).max(0)
                center = (lo + hi) / 2
                scale = scale or 0.92 / max(hi[0] - lo[0], hi[1] - lo[1])
            sx = (P[..., 0] - center[0]) * scale * S + S / 2
            sy = -(P[..., 1] - center[1]) * scale * S + S / 2
        sz = P[..., 2]
        color = np.zeros((S, S, 4), np.float32)
        depth = np.full((S, S), -1e9, np.float32)
        for t in range(len(P)):
            self._raster(t, sx, sy, sz, N, UV, C, tris_tex[t], color, depth, S)
        img = Image.fromarray((np.clip(color, 0, 1) * 255).astype(np.uint8), "RGBA")
        return img.resize((size, size), Image.LANCZOS), center, scale

    def _gather(self, local, yaw):
        bw = self.body_worlds(local)
        hw = self.head_worlds(bw)
        view = np.eye(4)
        view[:3, :3] = rot_xyz(0, 90 - yaw, 0)                  # model +Z (his front) faces screen right
        tris_pos, tris_nrm, tris_uv, tris_clr, tris_tex = [], [], [], [], []
        for mesh_i, meshes in enumerate(self.meshes):
            for m in meshes:
                n = len(m["pos"])
                mats = np.empty((n, 3, 4, 4))
                for t in range(n):
                    for k in range(3):
                        node = m["mtx"][t, k]
                        mats[t, k] = bw[node] if mesh_i == 0 else hw.get(node, hw[self.head.bones[0].node])
                mats = view @ mats
                p = np.concatenate([m["pos"], np.ones((n, 3, 1))], -1)
                wp = np.einsum("tkij,tkj->tki", mats, p)[..., :3]
                wp[..., 2] += m["bias"]
                tris_pos.append(wp)
                if m["nrm"] is not None:
                    wn = np.einsum("tkij,tkj->tki", mats[..., :3, :3], m["nrm"])
                    wn /= np.linalg.norm(wn, axis=-1, keepdims=True) + 1e-9
                else:
                    wn = np.zeros_like(wp); wn[..., 2] = 1
                tris_nrm.append(wn)
                tris_uv.append(m["uv"] if m["uv"] is not None else np.zeros((n, 3, 2)))
                tris_clr.append(m["clr"] if m["clr"] is not None else np.ones((n, 3, 4)))
                tris_tex += [m["tex"]] * n
        P = np.concatenate(tris_pos); N = np.concatenate(tris_nrm)
        UV = np.concatenate(tris_uv); C = np.concatenate(tris_clr)
        return P, N, UV, C, tris_tex

    @staticmethod
    def _raster(t, sx, sy, sz, N, UV, C, tex, color, depth, S):
        x0, x1, x2 = sx[t]; y0, y1, y2 = sy[t]
        area = (x1 - x0) * (y2 - y0) - (x2 - x0) * (y1 - y0)
        if abs(area) < 1e-6:
            return
        minx, maxx = max(int(min(x0, x1, x2)), 0), min(int(max(x0, x1, x2)) + 1, S)
        miny, maxy = max(int(min(y0, y1, y2)), 0), min(int(max(y0, y1, y2)) + 1, S)
        if minx >= maxx or miny >= maxy:
            return
        ys, xs = np.mgrid[miny:maxy, minx:maxx] + 0.5
        w0 = ((x1 - xs) * (y2 - ys) - (x2 - xs) * (y1 - ys)) / area
        w1 = ((x2 - xs) * (y0 - ys) - (x0 - xs) * (y2 - ys)) / area
        w2 = 1 - w0 - w1
        inside = (w0 >= 0) & (w1 >= 0) & (w2 >= 0)
        if not inside.any():
            return
        z = w0 * sz[t, 0] + w1 * sz[t, 1] + w2 * sz[t, 2]
        dz = depth[miny:maxy, minx:maxx]
        vis = inside & (z > dz)
        if not vis.any():
            return
        w = np.stack([w0[vis], w1[vis], w2[vis]], -1)
        uv = w @ UV[t]
        if tex is not None:
            th, tw = tex.shape[:2]
            # mirror wrap (all of Mario's textures use it): 0..1 normal, 1..2 flipped
            mu = np.abs(((uv[:, 0] + 1) % 2) - 1)
            mv = np.abs(((uv[:, 1] + 1) % 2) - 1)
            u = np.clip((mu * tw).astype(int), 0, tw - 1)
            v = np.clip((mv * th).astype(int), 0, th - 1)
            texel = tex[v, u]
        else:
            texel = np.ones((len(uv), 4), np.float32)
        if texel[:, 3].max() <= 0:
            return
        keep = texel[:, 3] > 0.5
        nrm = w @ N[t]
        nrm /= np.linalg.norm(nrm, axis=-1, keepdims=True) + 1e-9
        # a surface we can see faces the camera (+z): a normal pointing away is
        # flipped (fan mods' dresses) and would light it as if facing backwards
        nrm[nrm[:, 2] < 0] *= -1
        light = 0.5 + 0.55 * np.clip(nrm @ LIGHT, 0, 1)
        vc = w @ C[t]
        rgb = texel[:, :3] * vc[:, :3] * light[:, None]
        yy, xx = np.nonzero(vis)
        yy, xx = yy[keep] + miny, xx[keep] + minx
        color[yy, xx, :3] = rgb[keep]
        color[yy, xx, 3] = 1
        depth[yy, xx] = z[vis][keep]


if __name__ == "__main__":
    model, out = sys.argv[1], sys.argv[2]
    mario = Mario(model)
    imgs = []
    for yaw in (0, 30):
        for pose in (None, {}):
            img, _, _ = mario.render(local=pose, size=256, yaw=yaw)
            imgs.append(img)
    sheet = Image.new("RGBA", (256 * len(imgs), 256), (90, 140, 200, 255))
    for i, im in enumerate(imgs):
        sheet.alpha_composite(im, (i * 256, 0))
    sheet.save(out)
    print("saved", out)
