"""MDL0 (version 11) reader: bones, vertex arrays, polygons, materials."""
import numpy as np

from brres import index_group

SECTIONS = ["defs", "bones", "verts", "normals", "colors", "uvs", "furvec", "furlay",
            "mats", "tev", "objs", "texlinks", "pltt", "user"]
LIGHTMAPS = {"lm_01p", "lm_02p", "star_env", "puropera_env"}


def mat34(vals):
    m = np.eye(4)
    m[:3, :4] = np.array(vals).reshape(3, 4)
    return m


class Bone:
    def __init__(self, r, o):
        self.name = r.name(o + r.s32(o + 0x08))
        self.index = r.u32(o + 0x0C)
        self.node = r.u32(o + 0x10)
        self.flags = r.u32(o + 0x14)
        self.scale = r.fs(o + 0x20, 3)
        self.rot = r.fs(o + 0x2C, 3)               # degrees
        self.trans = r.fs(o + 0x38, 3)
        p = r.s32(o + 0x5C)
        self.parent_off = o + p if p else None
        self.offset = o
        self.bind = mat34(r.fs(o + 0x70, 12))      # model-space bind matrix
        self.inv_bind = mat34(r.fs(o + 0xA0, 12))
        self.parent = None


def _array(r, o, kind):
    """Decode a vertex attribute array to float32 (count, comps)."""
    data = o + r.s32(o + 0x08)
    comp_type, fmt = r.u32(o + 0x14), r.u32(o + 0x18)
    if kind == "colors":
        count = r.u16(o + 0x1E)
        raw = r.d[data:]
        out = np.zeros((count, 4), np.float32)
        for i in range(count):
            if fmt == 5:                              # RGBA8
                out[i] = [raw[i * 4 + k] / 255 for k in range(4)]
            elif fmt == 1 or fmt == 2:                # RGB8 / RGBX8
                st = 3 if fmt == 1 else 4
                out[i] = [raw[i * st] / 255, raw[i * st + 1] / 255, raw[i * st + 2] / 255, 1]
            elif fmt == 0:                            # RGB565
                v = raw[i * 2] << 8 | raw[i * 2 + 1]
                out[i] = [((v >> 11) & 31) / 31, ((v >> 5) & 63) / 63, (v & 31) / 31, 1]
            elif fmt == 3:                            # RGBA4
                v = raw[i * 2] << 8 | raw[i * 2 + 1]
                out[i] = [((v >> 12) & 15) / 15, ((v >> 8) & 15) / 15, ((v >> 4) & 15) / 15, (v & 15) / 15]
            else:                                     # RGBA6
                v = raw[i * 3] << 16 | raw[i * 3 + 1] << 8 | raw[i * 3 + 2]
                out[i] = [((v >> 18) & 63) / 63, ((v >> 12) & 63) / 63, ((v >> 6) & 63) / 63, (v & 63) / 63]
        return out
    divisor, count = r.u8(o + 0x1C), r.u16(o + 0x1E)
    if kind == "verts":
        comps = 3 if comp_type == 1 else 2
    elif kind == "normals":
        comps, divisor = 3, {1: 6, 3: 14}.get(fmt, 0)  # s8 normals /64, s16 /16384
    else:                                             # uvs
        comps = 2 if comp_type == 1 else 1
    dt = {0: ">u1", 1: ">i1", 2: ">u2", 3: ">i2", 4: ">f4"}[fmt]
    n = count * comps
    arr = np.frombuffer(r.d, dtype=dt, count=n, offset=data).astype(np.float32).reshape(count, comps)
    if fmt != 4:
        arr /= float(1 << divisor)
    return arr


class Polygon:
    def __init__(self, r, o):
        self.name = r.name(o + r.s32(o + 0x38))
        self.index = r.u32(o + 0x3C)
        self.node = r.s32(o + 0x08)
        self.desc_lo, self.desc_hi = r.u32(o + 0x0C), r.u32(o + 0x10)
        self.dl = o + 0x24 + r.s32(o + 0x2C)
        self.dl_size = r.u32(o + 0x24)
        self.ids = {"verts": r.s16(o + 0x48), "normals": r.s16(o + 0x4A),
                    "colors": r.s16(o + 0x4C), "uvs": r.s16(o + 0x50)}
        wt = r.s32(o + 0x64)
        self.matrices = []
        if wt:
            n = r.u32(o + wt)
            self.matrices = [r.u16(o + wt + 4 + i * 2) for i in range(n)]


def parse_display_list(r, poly):
    """Yield triangles as lists of 3 vertex dicts {pos, nrm, clr, uv, mtx}."""
    lo, hi = poly.desc_lo, poly.desc_hi
    attrs = []                                    # (name, mode)
    if lo & 1: attrs.append(("pnmtx", 1))
    for t in range(8):
        if lo >> (1 + t) & 1: attrs.append(("texmtx", 1))
    for name, shift in (("pos", 9), ("nrm", 11), ("clr0", 13), ("clr1", 15)):
        mode = lo >> shift & 3
        if mode: attrs.append((name, mode))
    for t in range(8):
        mode = hi >> (t * 2) & 3
        if mode: attrs.append((f"tex{t}", mode))

    slots = {}                                    # position-matrix slot -> matrix id
    d, o, end = r.d, poly.dl, poly.dl + poly.dl_size
    tris = []
    while o < end:
        cmd = d[o]; o += 1
        if cmd == 0x00:
            continue
        if cmd == 0x08: o += 5; continue
        if cmd == 0x10:
            n = r.u16(o) + 1; o += 4 + 4 * n; continue
        if cmd in (0x20, 0x28, 0x30, 0x38):
            idx, addr = r.u16(o), r.u16(o + 2) & 0xFFF
            if cmd == 0x20: slots[addr // 12] = idx
            o += 4; continue
        if cmd == 0x61: o += 4; continue
        prim = cmd & 0xF8
        if prim < 0x80:
            break                                 # unknown: stop rather than misparse
        count = r.u16(o); o += 2
        verts = []
        for _ in range(count):
            v = {}
            for name, mode in attrs:
                if mode == 1:
                    val = d[o]; o += 1
                elif mode == 2:
                    val = d[o]; o += 1
                else:
                    val = r.u16(o); o += 2
                if name == "pnmtx":
                    v["mtx"] = slots.get(val // 3, poly.node)
                elif name in ("pos", "nrm", "clr0", "tex0"):
                    v[name] = val
            if "mtx" not in v:
                v["mtx"] = poly.node
            verts.append(v)
        if prim == 0x90:                          # triangles
            tris += [verts[i:i + 3] for i in range(0, count - 2, 3)]
        elif prim == 0x98:                        # strip
            for i in range(count - 2):
                tri = [verts[i], verts[i + 1], verts[i + 2]]
                tris.append(tri if i % 2 == 0 else [tri[1], tri[0], tri[2]])
        elif prim == 0xA0:                        # fan
            tris += [[verts[0], verts[i], verts[i + 1]] for i in range(1, count - 1)]
        elif prim == 0x80:                        # quads
            for i in range(0, count - 3, 4):
                q = verts[i:i + 4]
                tris += [[q[0], q[1], q[2]], [q[0], q[2], q[3]]]
    return tris


class Model:
    def __init__(self, r, o):
        self.r = r
        n = 14
        sec = {name: r.s32(o + 0x10 + i * 4) for i, name in enumerate(SECTIONS[:n])}
        g = {k: (index_group(r, o + v) if v else {}) for k, v in sec.items()}

        self.bones = [Bone(r, b) for b in g["bones"].values()]
        by_off = {b.offset: b for b in self.bones}
        for b in self.bones:
            b.parent = by_off.get(b.parent_off)
        self.bone_by_name = {b.name: b for b in self.bones}
        self.bone_by_node = {b.node: b for b in self.bones}

        # arrays by their own ID (header +0x10) - usually the same as their order, but
        # edited models (e.g. fan mods) can store them out of order or skip IDs
        self.arrays = {k: {r.u32(a + 0x10): _array(r, a, k) for a in g[k].values()}
                       for k in ("verts", "normals", "colors", "uvs")}
        self.polys = [Polygon(r, p) for p in g["objs"].values()]
        self.materials = []
        for m in g["mats"].values():
            name = r.name(m + r.s32(m + 0x08))
            layers, loff = r.u32(m + 0x2C), r.s32(m + 0x30)
            texs = []
            for i in range(layers):
                lo = m + loff + i * 0x34
                texs.append(r.name(lo + r.s32(lo)))
            main = next((t for t in texs if t not in LIGHTMAPS), None)
            self.materials.append({"name": name, "texture": main, "cull": r.u32(m + 0x18)})

        # NodeMix: weighted (smooth-skinned) matrices. op 3 = matrix id, count,
        # then (matrix id u16, weight f32) pairs; op 5 = envelope declaration.
        self.weighted = {}
        if "NodeMix" in g["defs"]:
            p = g["defs"]["NodeMix"]
            while True:
                op = r.u8(p)
                if op == 3:
                    mid, n = r.u16(p + 1), r.u8(p + 3)
                    self.weighted[mid] = [(r.u16(p + 4 + i * 6), r.f32(p + 6 + i * 6)) for i in range(n)]
                    p += 4 + n * 6
                elif op == 5:
                    p += 5
                else:
                    break

        # DrawOpa / DrawXlu: which material each polygon uses
        self.poly_mat = {}
        for key in ("DrawOpa", "DrawXlu"):
            if key in g["defs"]:
                p = g["defs"][key]
                while r.u8(p) == 4:
                    mat, obj = r.u16(p + 1), r.u16(p + 3)
                    self.poly_mat[obj] = mat
                    p += 8

    def triangles(self):
        """Yield (material, list of triangles with resolved attribute values)."""
        for poly in self.polys:
            mat = self.materials[self.poly_mat.get(poly.index, 0)]
            pos = self.arrays["verts"][poly.ids["verts"]]
            nrm = self.arrays["normals"].get(poly.ids["normals"])
            clr = self.arrays["colors"].get(poly.ids["colors"])
            uv = self.arrays["uvs"].get(poly.ids["uvs"])
            yield mat, poly, parse_display_list(self.r, poly), pos, nrm, clr, uv
