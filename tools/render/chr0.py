"""CHR0 (bone animation, version 5) reader with Hermite keyframe evaluation."""
import struct


class Track:
    """One animated component: constant, keyframed (Hermite) or per-frame linear."""
    def __init__(self, const=None, keys=None, linear=None):
        self.const, self.keys, self.linear = const, keys, linear

    def at(self, frame):
        if self.const is not None:
            return self.const
        if self.linear is not None:
            i = int(frame)
            i0 = min(max(i, 0), len(self.linear) - 1)
            i1 = min(i0 + 1, len(self.linear) - 1)
            f = frame - i
            return self.linear[i0] * (1 - f) + self.linear[i1] * f
        k = self.keys
        if frame <= k[0][0]:
            return k[0][1]
        if frame >= k[-1][0]:
            return k[-1][1]
        for (f0, v0, t0), (f1, v1, t1) in zip(k, k[1:]):
            if f0 <= frame <= f1:
                span = f1 - f0
                if span <= 0:
                    return v1
                s = (frame - f0) / span
                s2, s3 = s * s, s * s * s
                return ((2 * s3 - 3 * s2 + 1) * v0 + (s3 - 2 * s2 + s) * span * t0
                        + (-2 * s3 + 3 * s2) * v1 + (s3 - s2) * span * t1)
        return k[-1][1]


def _keys(r, o, fmt, frames):
    if fmt in (1, 2, 3):                                   # interpolated 4 / 6 / 12
        count = r.u16(o)
        if fmt == 3:
            p = o + 8
            return Track(keys=[tuple(r.fs(p + i * 12, 3)) for i in range(count)])
        step, base = r.f32(o + 8), r.f32(o + 12)
        p = o + 16
        keys = []
        for i in range(count):
            if fmt == 1:
                v = r.u32(p + i * 4)
                frame = v >> 24
                val = base + step * ((v >> 12) & 0xFFF)
                tan = ((v & 0xFFF) ^ 0x800) - 0x800
                keys.append((frame, val, tan / 32))
            else:
                frame = r.u16(p + i * 6) / 32
                val = base + step * r.u16(p + i * 6 + 2)
                keys.append((frame, val, r.s16(p + i * 6 + 4) / 256))
        return Track(keys=keys)
    n = frames + 1
    if fmt == 6:                                           # linear float
        return Track(linear=[r.f32(o + i * 4) for i in range(n)])
    step, base = r.f32(o), r.f32(o + 4)
    if fmt == 4:
        return Track(linear=[base + step * r.u8(o + 8 + i) for i in range(n)])
    return Track(linear=[base + step * r.u16(o + 8 + i * 2) for i in range(n)])   # fmt 5


class BoneAnim:
    def __init__(self, r, o, frames):
        self.name = r.name(o + r.s32(o))
        fl = r.u32(o + 4)
        self.flags = fl
        p = o + 8
        groups = {}
        for g, has_bit, iso_bit, fixed0, fmt_shift, fmt_mask in (
                ("scale", 22, 4, 13, 25, 3), ("rot", 23, 5, 16, 27, 7), ("trans", 24, 6, 19, 30, 3)):
            if not fl >> has_bit & 1:
                continue
            fmt = fl >> fmt_shift & fmt_mask
            comps = 1 if fl >> iso_bit & 1 else 3
            tracks = []
            for c in range(comps):
                if fl >> (fixed0 + c) & 1:
                    tracks.append(Track(const=r.f32(p)))
                else:
                    tracks.append(_keys(r, o + r.s32(p), fmt, frames))
                p += 4
            if comps == 1:
                tracks = tracks * 3
            groups[g] = tracks
        self.groups = groups

    def srt(self, frame, bind):
        """(scale, rot, trans) at frame; missing groups fall back to bind values."""
        out = []
        for g, default in (("scale", bind.scale), ("rot", bind.rot), ("trans", bind.trans)):
            out.append([t.at(frame) for t in self.groups[g]] if g in self.groups else list(default))
        return out


class Chr0:
    def __init__(self, r, o):
        from brres import index_group
        self.frames = r.u16(o + 0x20)
        self.loop = r.u32(o + 0x24)
        self.name = r.name(o + r.s32(o + 0x18))
        self.bones = {}
        for name, bo in index_group(r, o + r.s32(o + 0x10)).items():
            self.bones[name] = BoneAnim(r, bo, self.frames)
