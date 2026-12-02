"""Minimal reader for Nintendo BRRES files (NSMBW player model + animations).

Only what the sprite renderer needs: index groups, MDL0 (bones, vertex arrays,
polygons, materials, draw lists, weighted matrices), TEX0 and CHR0. Works on
files extracted from the user's own disc; nothing here contains game data.
"""
import struct


class Reader:
    def __init__(self, data):
        self.d = data

    def u8(self, o): return self.d[o]
    def u16(self, o): return struct.unpack_from(">H", self.d, o)[0]
    def s16(self, o): return struct.unpack_from(">h", self.d, o)[0]
    def u32(self, o): return struct.unpack_from(">I", self.d, o)[0]
    def s32(self, o): return struct.unpack_from(">i", self.d, o)[0]
    def f32(self, o): return struct.unpack_from(">f", self.d, o)[0]
    def fs(self, o, n): return list(struct.unpack_from(">%df" % n, self.d, o))

    def name(self, o):
        """BRRES names: the string sits at o, with its u32 length at o-4."""
        if o <= 0 or o >= len(self.d):
            return ""
        end = self.d.index(b"\0", o)
        return self.d[o:end].decode("ascii", "replace")


def index_group(r, base):
    """Return {name: absolute data offset} for the index group at base."""
    count = r.u32(base + 4)
    out = {}
    for i in range(1, count + 1):                 # entry 0 is the root
        e = base + 8 + i * 16
        name_off, data_off = r.s32(e + 8), r.s32(e + 12)
        name = r.name(base + name_off)
        # edited models can repeat a name (Gary mame's Toadette: two UV arrays
        # called "#0") - keep both, the second under a new key
        while name in out:
            name += "+"
        out[name] = base + data_off
    return out


def open_brres(path):
    data = open(path, "rb").read()
    r = Reader(data)
    if data[:4] != b"bres":
        raise ValueError("not a BRRES file")
    root = r.u16(12)                               # root section offset
    if data[root:root + 4] != b"root":
        raise ValueError("missing root section")
    folders = {}
    for fname, foff in index_group(r, root + 8).items():
        folders[fname] = index_group(r, foff)
    return r, folders


if __name__ == "__main__":
    import sys
    for p in sys.argv[1:]:
        r, folders = open_brres(p)
        print(p)
        for f, items in folders.items():
            names = list(items)
            print(f"  {f}: {len(names)}  {', '.join(names[:12])}{' ...' if len(names) > 12 else ''}")
