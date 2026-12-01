"""Read / write the game's sprite sheet index (.dat, KA3D/SPRT, big-endian).

Layout: "KA3D" u32(size-8) "SPRT" u32(size-16) u16(1) u16 len + texture name (no \0)
        u16 count, then per sprite: u16 len + name (no \0), u16 x, y, w, h, pivotX, pivotY
"""
import struct


def read_dat(path):
    d = open(path, "rb").read()
    assert d[:4] == b"KA3D" and d[8:12] == b"SPRT", path
    o = 16
    tex_count = struct.unpack_from(">H", d, o)[0]; o += 2
    n = struct.unpack_from(">H", d, o)[0]; o += 2
    tex = d[o:o + n].decode(); o += n                # no terminator
    count = struct.unpack_from(">H", d, o)[0]; o += 2
    sprites = {}
    for _ in range(count):
        n = struct.unpack_from(">H", d, o)[0]; o += 2
        name = d[o:o + n].decode(); o += n          # sprite names: no terminator
        sprites[name] = struct.unpack_from(">6H", d, o); o += 12
    return tex, sprites, tex_count


def write_dat(path, texture, sprites):
    """sprites: list of (name, x, y, w, h, pivot_x, pivot_y)."""
    body = struct.pack(">HH", 1, len(texture)) + texture.encode()
    body += struct.pack(">H", len(sprites))
    for name, *vals in sprites:
        body += struct.pack(">H", len(name)) + name.encode() + struct.pack(">6H", *vals)
    sprt = b"SPRT" + struct.pack(">I", len(body)) + body
    with open(path, "wb") as f:
        f.write(b"KA3D" + struct.pack(">I", len(sprt)) + sprt)


if __name__ == "__main__":
    import glob
    import sys
    want = set(sys.argv[2:])
    for p in glob.glob(sys.argv[1] + "/*.dat"):
        try:
            tex, sp, _ = read_dat(p)
        except Exception:
            continue
        for k, v in sp.items():
            if not want or k in want:
                print(p.split("\\")[-1].split("/")[-1], tex, k, v)
