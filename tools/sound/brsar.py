"""Extract wave sounds from a Wii BRSAR (NSMBW's Sound/wii_mj2d_sound.brsar) to WAV.

Path: INFO sound entry (type 3 = RWSD wave sound) -> file id -> group item ->
RWSD data entry (sub index) -> note -> wave index -> RWAR -> RWAV (DSP-ADPCM).
Reads only the user's own extracted disc file; output stays local.

Usage:
  python -I brsar.py <file.brsar> list [filter]
  python -I brsar.py <file.brsar> wav <out dir> NAME [NAME ...]
"""
import os
import struct
import sys
import wave

import numpy as np


class Brsar:
    def __init__(self, path):
        self.d = d = open(path, "rb").read()
        assert d[:4] == b"RSAR", "not a BRSAR"
        self.symb = struct.unpack_from(">I", d, 0x10)[0]
        self.info = struct.unpack_from(">I", d, 0x18)[0]
        self.strings = self._strings()
        base = self.info + 8
        self.sounds = [self._sound(o) for o in self._table(base, 0x00)]
        self.files = [self._file(o) for o in self._table(base, 0x18)]
        self.groups = [self._group(o) for o in self._table(base, 0x20)]
        self.banks = [self.u32(o + 4) for o in self._table(base, 0x08)]    # bank -> file id
        self.by_name = {s["name"]: s for s in self.sounds}

    # ------------------------------------------------------------ helpers
    def u8(self, o): return self.d[o]
    def u16(self, o): return struct.unpack_from(">H", self.d, o)[0]
    def s16(self, o): return struct.unpack_from(">h", self.d, o)[0]
    def u32(self, o): return struct.unpack_from(">I", self.d, o)[0]

    def _ref(self, base, o):
        """NW4R data reference: u8 isOffset, u8 type, u16 pad, u32 value (relative to base)."""
        return base + self.u32(o + 4)

    def _table(self, base, ref_off):
        t = self._ref(base, base + ref_off)
        return [self._ref(base, t + 4 + i * 8) for i in range(self.u32(t))]

    def _strings(self):
        base = self.symb + 8
        tbl = base + self.u32(base)
        out = []
        for i in range(self.u32(tbl)):
            o = base + self.u32(tbl + 4 + i * 4)
            out.append(self.d[o:self.d.index(b"\0", o)].decode("ascii", "replace"))
        return out

    def _sound(self, o):
        base = self.info + 8
        sid = self.u32(o)
        name = self.strings[sid] if sid < len(self.strings) else f"#{sid}"
        stype = self.u8(o + 0x16)
        detail = self._ref(base, o + 0x18)
        s = {"name": name, "file": self.u32(o + 4), "type": stype,
             "volume": self.u8(o + 0x14), "sub": self.u32(detail) if stype == 3 else None}
        if stype == 1:                                   # sequence: data offset + bank id
            s["seq_off"], s["bank"] = self.u32(detail), self.u32(detail + 4)
        return s

    def _file(self, o):
        base = self.info + 8
        pos = self._ref(base, o + 0x14)
        entries = []
        for i in range(self.u32(pos)):
            e = self._ref(base, pos + 4 + i * 8)
            entries.append((self.u32(e), self.u32(e + 4)))       # (group id, index in group)
        return {"size": self.u32(o), "positions": entries}

    def _group(self, o):
        base = self.info + 8
        items = []
        it = self._ref(base, o + 0x20)        # group: id, entry, ref path, off, size, woff, wsize, ref items
        for i in range(self.u32(it)):
            e = self._ref(base, it + 4 + i * 8)
            items.append({"file": self.u32(e), "off": self.u32(e + 4), "size": self.u32(e + 8),
                          "woff": self.u32(e + 12), "wsize": self.u32(e + 16)})
        return {"off": self.u32(o + 0x10), "size": self.u32(o + 0x14),
                "woff": self.u32(o + 0x18), "wsize": self.u32(o + 0x1C), "items": items}

    # ------------------------------------------------------------ sound data
    def _locate(self, file_id):
        for gid, idx in self.files[file_id]["positions"]:
            g = self.groups[gid]
            for it in g["items"]:
                if it["file"] == file_id:
                    return g["off"] + it["off"], g["woff"] + it["woff"]
        raise KeyError(f"file {file_id} not in any group")

    def wave_index(self, rwsd, sub):
        """RWSD DATA entry `sub` -> first note's wave index."""
        assert self.d[rwsd:rwsd + 4] == b"RWSD", "not RWSD"
        data = rwsd + self.u32(rwsd + 0x10)
        assert self.d[data:data + 4] == b"DATA"
        base = data + 8
        entry = base + self.u32(base + 4 + sub * 8 + 4)
        notes = base + self.u32(entry + 0x14)                      # ref to note table
        note = base + self.u32(notes + 4 + 4)                      # first note
        return self.u32(note)

    def rwav(self, rwar, index):
        assert self.d[rwar:rwar + 4] == b"RWAR", "not RWAR"
        tabl = rwar + self.u32(rwar + 0x10)
        data = rwar + self.u32(rwar + 0x18)
        e = tabl + 0x0C + index * 12
        return data + self.u32(e + 4)

    def wave_loop(self, o):
        """(looped, loop start sample) of the RWAV at o."""
        ib = o + self.u32(o + 0x10) + 8
        fmt, looped, start = self.u8(ib), self.u8(ib + 1), self.u32(ib + 8)
        if fmt == 2:
            start = start // 16 * 14 + max(0, start % 16 - 2)
        return bool(looped), start

    def decode_rwav(self, o):
        assert self.d[o:o + 4] == b"RWAV", "not RWAV"
        info = o + self.u32(o + 0x10)
        data = o + self.u32(o + 0x18)
        ib = info + 8
        fmt, channels = self.u8(ib), self.u8(ib + 2)
        rate = self.u16(ib + 4)
        loop_end = self.u32(ib + 0x0C)
        if fmt == 2:                                      # ADPCM: length is in nibbles (2 per 16 are headers)
            loop_end = loop_end // 16 * 14 + max(0, loop_end % 16 - 2)
        chtab = ib + self.u32(ib + 0x10)
        out = []
        for c in range(channels):
            ch = ib + self.u32(chtab + c * 4)
            cdata = data + 8 + self.u32(ch)
            adpcm = ib + self.u32(ch + 4)
            if fmt == 0:                                  # PCM8
                out.append((np.frombuffer(self.d, ">i1", loop_end, cdata).astype(np.int16) << 8))
            elif fmt == 1:                                # PCM16
                out.append(np.frombuffer(self.d, ">i2", loop_end, cdata).astype(np.int16))
            elif fmt == 2:                                # DSP-ADPCM
                coefs = [self.s16(adpcm + i * 2) for i in range(16)]
                out.append(dsp_decode(self.d, cdata, loop_end, coefs))
            else:
                raise ValueError(f"wave format {fmt} not supported")
        return rate, out

    def extract(self, name):
        s = self.by_name[name]
        if s["type"] == 3:
            rwsd, rwar = self._locate(s["file"])
            wi = self.wave_index(rwsd, s["sub"])
            return self.decode_rwav(self.rwav(rwar, wi))
        if s["type"] == 1:
            return self._extract_seq(s)
        raise ValueError(f"{name}: sound type {s['type']} not supported")

    # ------------------------------------------------------------ sequences
    def _extract_seq(self, s):
        rseq, _ = self._locate(s["file"])
        assert self.d[rseq:rseq + 4] == b"RSEQ", "not RSEQ"
        data = rseq + self.u32(rseq + 0x10)
        base = data + self.u32(data + 8)
        prg, key = self._first_note(base, s["seq_off"])
        if key is None:
            raise ValueError("no note found in sequence")
        rbnk, rwar = self._locate(self.banks[s["bank"]])
        wave_idx, root = self._instrument(rbnk, prg, key)
        rate, chans = self.decode_rwav(self.rwav(rwar, wave_idx))
        # play at the note's pitch; a far-off key means the note came through a
        # shared routine this reader doesn't follow (voices) - keep native pitch
        if key != root and abs(key - root) <= 12:
            factor = 2 ** ((key - root) / 12)
            chans = [resample(c, factor) for c in chans]
        return rate, chans

    def _first_note(self, base, off):
        """Walk sequence commands until the first note; returns (program, key)."""
        prg = 0
        stack, pc, steps = [], base + off, 0
        tracks = []
        while steps < 4000:
            steps += 1
            c = self.d[pc]; pc += 1
            if c < 0x80:                                  # note: key, velocity, length
                pc += 1
                _, pc = self._varint(pc)
                return prg, c
            if c == 0x80:
                _, pc = self._varint(pc)
            elif c == 0x81:
                prg, pc = self._varint(pc)
            elif c == 0x88:                               # open track: remember, keep going
                tracks.append(base + (self.u32(pc) & 0xFFFFFF)); pc += 4
            elif c == 0x89:
                pc = base + (self.u32(pc - 1) & 0xFFFFFF)
            elif c == 0x8A:
                stack.append(pc + 3); pc = base + (self.u32(pc - 1) & 0xFFFFFF)
            elif c == 0xA0:                               # random: next cmd, last arg = s16 min,max
                nxt = self.d[pc]; pc += 1
                if nxt == 0x81:
                    prg = self.u16(pc); pc += 4
                elif nxt < 0x80:
                    pc += 1 + 4
                    return prg, nxt
                else:
                    pc += 4
            elif c == 0xA1:                               # variable: next cmd, arg = var index
                nxt = self.d[pc]; pc += 2
            elif c == 0xA2:
                pass
            elif 0xB0 <= c <= 0xDF:
                pc += 1
            elif 0xE0 <= c <= 0xE3:
                pc += 2
            elif c == 0xF0:
                pc += 4
            elif c == 0xFE:
                pc += 2
            elif c == 0xFD:
                if not stack: break
                pc = stack.pop()
            elif c == 0xFF:
                if tracks:
                    pc = tracks.pop(0); continue
                break
            else:
                pc += 1
        return prg, None

    def _varint(self, pc):
        v = 0
        while True:
            b = self.d[pc]; pc += 1
            v = (v << 7) | (b & 0x7F)
            if not b & 0x80:
                return v, pc

    def _instrument(self, rbnk, prg, key):
        assert self.d[rbnk:rbnk + 4] == b"RBNK", "not RBNK"
        data = rbnk + self.u32(rbnk + 0x10)
        base = data + 8
        n = self.u32(base)
        ref = base + 4 + min(prg, n - 1) * 8
        return self._resolve(base, ref, key)

    def _resolve(self, base, ref, key, depth=0):
        dtype, o = self.u8(ref + 1), base + self.u32(ref + 4)
        if dtype == 1:                                    # instrument params
            return self.u32(o), self.u8(o + 0x0C)
        if dtype == 2:                                    # key ranges
            n = self.u8(o)
            keys = [self.u8(o + 1 + i) for i in range(n)]
            refs = o + ((1 + n + 3) & ~3)
            i = next((i for i, k in enumerate(keys) if key <= k), n - 1)
            return self._resolve(base, refs + i * 8, key, depth + 1)
        if dtype == 3:                                    # index table
            lo, hi = self.u8(o), self.u8(o + 1)
            i = min(max(key, lo), hi) - lo
            return self._resolve(base, o + 4 + i * 8, key, depth + 1)
        raise ValueError(f"bank entry type {dtype}")


def dsp_decode(d, off, samples, coefs):
    out = np.zeros(samples, np.int16)
    h1 = h2 = 0
    n = 0
    frame = off
    while n < samples:
        ps = d[frame]
        scale, idx = 1 << (ps & 15), (ps >> 4) & 7
        c1, c2 = coefs[idx * 2], coefs[idx * 2 + 1]
        for i in range(14):
            if n >= samples:
                break
            b = d[frame + 1 + i // 2]
            nib = (b >> 4) if i % 2 == 0 else (b & 15)
            if nib >= 8:
                nib -= 16
            v = ((nib * scale) << 11) + 1024 + c1 * h1 + c2 * h2
            v >>= 11
            v = max(-32768, min(32767, v))
            out[n] = v
            h2, h1 = h1, v
            n += 1
        frame += 8
    return out


def resample(x, factor):
    """Speed up by factor (pitch up) with linear interpolation."""
    n = max(1, int(len(x) / factor))
    src = np.arange(n) * factor
    return np.interp(src, np.arange(len(x)), x.astype(np.float32)).astype(np.int16)


def save_wav(path, rate, chans, volume=1.0):
    pcm = np.stack(chans, -1) if len(chans) > 1 else chans[0][:, None]
    if volume != 1.0:
        pcm = np.clip(pcm.astype(np.float32) * volume, -32768, 32767).astype(np.int16)
    with wave.open(path, "wb") as w:
        w.setnchannels(pcm.shape[1])
        w.setsampwidth(2)
        w.setframerate(rate)
        w.writeframes(pcm.astype("<i2").tobytes())


if __name__ == "__main__":
    bs = Brsar(sys.argv[1])
    if sys.argv[2] == "list":
        flt = sys.argv[3] if len(sys.argv) > 3 else ""
        for s in bs.sounds:
            if flt in s["name"]:
                print(s["name"], "type", s["type"], "sub", s["sub"])
    else:
        out = sys.argv[3]
        os.makedirs(out, exist_ok=True)
        for name in sys.argv[4:]:
            try:
                rate, chans = bs.extract(name)
                save_wav(os.path.join(out, name + ".wav"), rate, chans)
                print(f"{name}: {rate} Hz, {len(chans)} ch, {len(chans[0]) / rate:.2f} s")
            except Exception as e:
                print(f"{name}: FAILED {e}")
