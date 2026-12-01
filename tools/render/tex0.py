"""Decode Wii TEX0 textures to RGBA numpy arrays (first mip level only)."""
import numpy as np

FORMATS = {0: "I4", 1: "I8", 2: "IA4", 3: "IA8", 4: "RGB565", 5: "RGB5A3", 6: "RGBA32", 14: "CMPR"}
BLOCK = {0: (8, 8), 1: (8, 4), 2: (8, 4), 3: (4, 4), 4: (4, 4), 5: (4, 4), 6: (4, 4), 14: (8, 8)}
BPP = {0: 4, 1: 8, 2: 8, 3: 16, 4: 16, 5: 16, 6: 32, 14: 4}


def _untile(blocks, w, h, bw, bh):
    """blocks: (nblocks, bh, bw, 4) in tile order -> (h, w, 4) image."""
    bx, by = (w + bw - 1) // bw, (h + bh - 1) // bh
    img = blocks.reshape(by, bx, bh, bw, 4).transpose(0, 2, 1, 3, 4).reshape(by * bh, bx * bw, 4)
    return img[:h, :w]


def _rgb565(v):
    r = ((v >> 11) & 31) * 255 // 31
    g = ((v >> 5) & 63) * 255 // 63
    b = (v & 31) * 255 // 31
    return r, g, b


def decode(fmt, w, h, data):
    bw, bh = BLOCK[fmt]
    bx, by = (w + bw - 1) // bw, (h + bh - 1) // bh
    n = bx * by * bw * bh
    raw = np.frombuffer(data, dtype=np.uint8)
    if fmt == 0:                                      # I4
        b = raw[: n // 2]
        i = np.empty(n, np.uint8); i[0::2] = (b >> 4) * 17; i[1::2] = (b & 15) * 17
        px = np.stack([i, i, i, np.full(n, 255, np.uint8)], -1)
    elif fmt == 1:                                    # I8
        i = raw[:n]
        px = np.stack([i, i, i, np.full(n, 255, np.uint8)], -1)
    elif fmt == 2:                                    # IA4
        b = raw[:n]
        i, a = (b & 15) * 17, (b >> 4) * 17
        px = np.stack([i, i, i, a], -1).astype(np.uint8)
    elif fmt == 3:                                    # IA8
        b = raw[: n * 2].reshape(-1, 2)
        px = np.stack([b[:, 1], b[:, 1], b[:, 1], b[:, 0]], -1)
    elif fmt == 4:                                    # RGB565
        v = raw[: n * 2].view(">u2").astype(np.uint32)
        r, g, b = _rgb565(v)
        px = np.stack([r, g, b, np.full(n, 255)], -1).astype(np.uint8)
    elif fmt == 5:                                    # RGB5A3
        v = raw[: n * 2].view(">u2").astype(np.uint32)
        opaque = (v & 0x8000) != 0
        r = np.where(opaque, ((v >> 10) & 31) * 255 // 31, ((v >> 8) & 15) * 17)
        g = np.where(opaque, ((v >> 5) & 31) * 255 // 31, ((v >> 4) & 15) * 17)
        b = np.where(opaque, (v & 31) * 255 // 31, (v & 15) * 17)
        a = np.where(opaque, 255, ((v >> 12) & 7) * 255 // 7)
        px = np.stack([r, g, b, a], -1).astype(np.uint8)
    elif fmt == 6:                                    # RGBA32: AR block then GB block per tile
        t = raw[: n * 4].reshape(-1, 2, 16, 2)
        a, r = t[:, 0, :, 0], t[:, 0, :, 1]
        g, b = t[:, 1, :, 0], t[:, 1, :, 1]
        px = np.stack([r, g, b, a], -1).reshape(-1, 4)
    elif fmt == 14:                                   # CMPR: 8x8 tiles of four 4x4 DXT1 blocks
        return _cmpr(raw, w, h)
    else:
        raise ValueError(f"texture format {fmt} not supported")
    return _untile(px.reshape(-1, bh, bw, 4), w, h, bw, bh)


def _cmpr(raw, w, h):
    tx, ty = (w + 7) // 8, (h + 7) // 8
    out = np.zeros((ty * 8, tx * 8, 4), np.uint8)
    blk = raw[: tx * ty * 32].reshape(ty, tx, 2, 2, 8)
    for y in range(ty):
        for x in range(tx):
            for sy in range(2):
                for sx in range(2):
                    b = blk[y, x, sy, sx]
                    c0 = int(b[0]) << 8 | int(b[1])
                    c1 = int(b[2]) << 8 | int(b[3])
                    p0 = np.array(_rgb565(c0) + (255,), np.int32)
                    p1 = np.array(_rgb565(c1) + (255,), np.int32)
                    if c0 > c1:
                        pal = [p0, p1, (2 * p0 + p1) // 3, (p0 + 2 * p1) // 3]
                    else:
                        pal = [p0, p1, (p0 + p1) // 2, np.array([0, 0, 0, 0], np.int32)]
                    pal = np.array(pal, np.uint8)
                    idx = np.array([(int(b[4 + r]) >> (6 - 2 * c)) & 3 for r in range(4) for c in range(4)])
                    out[y * 8 + sy * 4: y * 8 + sy * 4 + 4, x * 8 + sx * 4: x * 8 + sx * 4 + 4] = pal[idx].reshape(4, 4, 4)
    return out[:h, :w]


def read_tex0(r, off):
    """Return (name, rgba array) for the TEX0 block at off."""
    data_off = r.s32(off + 0x10)
    name = r.name(off + r.s32(off + 0x14))
    w, h = r.u16(off + 0x1C), r.u16(off + 0x1E)
    fmt = r.u32(off + 0x20)
    size = w * h * BPP.get(fmt, 32) // 8 + 4096
    img = decode(fmt, w, h, r.d[off + data_off: off + data_off + size])
    return name, img, FORMATS.get(fmt, str(fmt))
