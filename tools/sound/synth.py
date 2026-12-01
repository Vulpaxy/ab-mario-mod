"""Small NW4R sequence player: renders a BRSAR sequence sound effect to PCM.

Covers the commands NSMBW's player/enemy effects use: notes, waits, tracks,
jumps/calls/loops, program, transpose, volume/volume2/velocity, pitch bend,
tie + portamento, ADSR + hold, vibrato (mod), tempo and sequence variables.
Envelope and LFO rates are approximations of the hardware tables.
"""
import math
import os
import sys

import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from rseq import Cursor, read_command    # noqa: E402

RATE = 44100
TICKS_PER_BEAT = 48


def attack_time(v):  return min(1.0, 0.0015 * 1.13 ** (127 - v))
def decay_time(v):   return min(8.0, 0.04 * 1.2 ** (127 - v))
def release_time(v): return min(4.0, 0.02 * 1.2 ** (127 - v))
def level(v):        return (max(0, min(127, v)) / 127.0) ** 2      # volume-ish curve


class Voice:
    def __init__(self, start, prg, key, vel, st):
        self.start, self.prg, self.vel = start, prg, vel
        self.segments = []            # (tick, target key, glide-from key or None, glide ticks)
        self.release = None           # tick when released (None = until sample ends)
        self.st = dict(st)            # track state snapshot (adsr, volume, bend...)
        self.add(start, key, None, 0)

    def add(self, tick, key, from_key, glide):
        self.segments.append((tick, key, from_key, glide))


class Track:
    def __init__(self, base, pc, seq):
        self.c = Cursor(seq.d, base + pc)
        self.base, self.seq = base, seq
        self.t = 0
        self.stack, self.loops = [], []
        self.done = False
        self.st = {"prg": 0, "transpose": 0, "volume": 127, "volume2": 127, "bend": 0, "bend_range": 2,
                   "attack": 127, "decay": 127, "sustain": 127, "release": 127, "hold": 0,
                   "tie": False, "porta_key": None, "porta_on": False, "porta_time": 0,
                   "mod_depth": 0, "mod_speed": 16, "mod_range": 1, "mod_delay": 0, "mod_type": 0}
        self.voice = None

    def arg(self, args, mode):
        if mode and mode[0] == "random":
            return mode[1]
        if mode and mode[0] == "var":
            return self.seq.vars.get(mode[1], 0)
        return args[-1] if args else 0

    def step(self):
        """Run commands until a wait/note consumes time or the track ends."""
        s = self.st
        for _ in range(10000):
            name, args, mode = read_command(self.c)
            v = self.arg(args, mode)
            if name == "note":
                key, vel, length = args[0] + s["transpose"], args[1], self.arg(args, mode)
                self.note(key, vel, length)
                if length:
                    return length
                continue
            if name == "wait":
                return v
            if name == "prg": s["prg"] = v
            elif name in ("volume", "volume2", "transpose", "bend_range", "attack", "decay",
                          "sustain", "release", "porta_time", "mod_depth", "mod_speed",
                          "mod_range", "mod_delay", "mod_type"):
                s[name] = v
            elif name == "env_hold": s["hold"] = v
            elif name == "pitch_bend": s["bend"] = v
            elif name == "tie":
                s["tie"] = bool(v)
                if not v and self.voice is not None:
                    self.voice.release = self.t
                    self.voice = None
            elif name == "porta_key": s["porta_key"], s["porta_on"] = v + s["transpose"], True
            elif name == "porta_on": s["porta_on"] = bool(v)
            elif name == "tempo": self.seq.tempo = v
            elif name == "opentrack": self.seq.open(args[0], args[1])
            elif name == "jump": self.c.pc = self.base + args[0]
            elif name == "call":
                self.stack.append(self.c.pc); self.c.pc = self.base + args[0]
            elif name == "ret":
                if self.stack: self.c.pc = self.stack.pop()
            elif name == "loop_start": self.loops.append([self.c.pc, v])
            elif name == "loop_end":
                if self.loops:
                    lp = self.loops[-1]
                    lp[1] -= 1
                    if lp[1] > 0: self.c.pc = lp[0]
                    else: self.loops.pop()
            elif name.startswith("ext_") and len(args) == 2:
                op, var, val = int(name[4:], 16), args[0], args[1]
                cur = self.seq.vars.get(var, 0)
                self.seq.vars[var] = {0x80: val, 0x81: cur + val, 0x82: cur - val, 0x83: cur * val,
                                      0x84: cur // val if val else cur}.get(op, cur)
            elif name == "fin":
                if self.voice is not None and self.voice.release is None:
                    self.voice.release = self.t
                self.done = True
                return None
        self.done = True
        return None

    def note(self, key, vel, length):
        s = self.st
        frm = s["porta_key"] if s["porta_on"] else None
        glide = s["porta_time"] or length
        if s["tie"] and self.voice is not None:
            prev = self.voice.segments[-1][1]
            self.voice.add(self.t, key, frm if frm is not None else prev, glide)
        else:
            v = Voice(self.t, s["prg"], key, vel, s)
            if frm is not None:
                v.segments[0] = (self.t, key, frm, glide)
            if not s["tie"]:
                v.release = self.t + length if length else None
            self.seq.voices.append(v)
            self.voice = v if s["tie"] else None
        if s["porta_on"]:
            s["porta_key"] = key                         # next glide starts here
        s["porta_on"] = s["porta_on"] and s["tie"]


class Sequence:
    def __init__(self, bs, sound):
        self.bs, self.sound = bs, sound
        rseq, _ = bs._locate(sound["file"])
        data = rseq + bs.u32(rseq + 0x10)
        self.base = data + bs.u32(data + 8)
        self.d = bs.d
        self.tempo, self.vars, self.voices, self.tracks = 120, {}, [], []
        self.tracks.append(Track(self.base, sound["seq_off"], self))

    def open(self, n, off):
        self.tracks.append(Track(self.base, off, self))

    def run(self, max_ticks=2000):
        waits = {}
        for _ in range(max_ticks):
            active = False
            for tr in list(self.tracks):
                if tr.done:
                    continue
                active = True
                if waits.get(id(tr), 0) > 0:
                    continue
                w = tr.step()
                if w:
                    waits[id(tr)] = w
            if not active:
                break
            for tr in self.tracks:
                if not tr.done and waits.get(id(tr), 0) > 0:
                    waits[id(tr)] -= 1
                    tr.t += 1

    # ------------------------------------------------------------ render
    def render(self, max_seconds=2.5):
        self.run()
        tick = 60.0 / (self.tempo * TICKS_PER_BEAT)
        rbnk, rwar = self.bs._locate(self.bs.banks[self.sound["bank"]])
        out = np.zeros(int(max_seconds * RATE), np.float32)
        cache = {}
        for v in self.voices:
            key0 = v.segments[0][1]
            try:
                widx, root = self.bs._instrument(rbnk, v.prg, key0)
            except Exception:
                continue
            if widx not in cache:
                o = self.bs.rwav(rwar, widx)
                rate, chans = self.bs.decode_rwav(o)
                cache[widx] = (rate, chans[0].astype(np.float32) / 32768, self.bs.wave_loop(o))
            rate, wav, (looped, lstart) = cache[widx]
            self._voice(out, v, tick, rate, wav, looped, lstart, root)
        end = np.nonzero(np.abs(out) > 1e-4)[0]
        return out[: end[-1] + 1] if len(end) else out[:1]

    def _voice(self, out, v, tick, rate, wav, looped, lstart, root):
        st = v.st
        t0 = v.start * tick
        rel = v.release * tick if v.release is not None else None
        if not looped and rel is None:
            rel = None                                   # one-shot: plays to the end of the sample
        n = len(out) - int(t0 * RATE)
        if n <= 0:
            return
        t = np.arange(n) / RATE + t0                     # absolute time per output sample
        # pitch (semitones relative to root)
        pitch = np.zeros(n, np.float32)
        segs = v.segments
        for i, (stick, key, frm, glide) in enumerate(segs):
            s_t = stick * tick
            e_t = segs[i + 1][0] * tick if i + 1 < len(segs) else 1e9
            m = (t >= s_t) & (t < e_t)
            if frm is None or glide <= 0:
                pitch[m] = key
            else:
                g = np.clip((t[m] - s_t) / (glide * tick), 0, 1)
                pitch[m] = frm + (key - frm) * g
        pitch += st["bend"] / 128.0 * st["bend_range"] - root
        if st["mod_depth"] and st["mod_type"] == 0:      # vibrato
            delay = st["mod_delay"] * tick
            lfo = np.sin(2 * math.pi * st["mod_speed"] * 0.4 * (t - t0))
            pitch += np.where(t - t0 > delay, lfo * st["mod_depth"] / 127.0 * st["mod_range"] * 0.5, 0)
        # resample the wave
        step = (rate / RATE) * np.power(2.0, pitch / 12.0)
        pos = np.cumsum(step) - step[0]
        L = len(wav)
        if looped and L - lstart > 1:
            over = pos >= L
            pos[over] = lstart + (pos[over] - lstart) % (L - lstart)
        else:
            n_ok = np.searchsorted(pos, L - 1)
            pos, t, n = pos[:n_ok], t[:n_ok], n_ok
            if n == 0:
                return
        samp = np.interp(pos, np.arange(L), wav)
        # envelope: attack -> hold -> decay to sustain -> release
        lt = t - t0
        a, hold = attack_time(st["attack"]), st["hold"] * 0.005
        d, sus = decay_time(st["decay"]), level(st["sustain"])
        env = np.where(lt < a, lt / max(a, 1e-4), 1.0)
        after = lt - a - hold
        sus_db = 20 * math.log10(max(sus, 1e-4))
        dec = np.power(10, np.clip(after / d, 0, 1) * sus_db / 20)
        env = np.where(after > 0, dec, env)
        if rel is not None:
            r = release_time(st["release"])
            past = t - rel
            env = np.where(past > 0, env * np.power(10, -past / r * 90 / 20), env)
        amp = level(st["volume"]) * level(st["volume2"]) * level(v.vel) * 4
        i0 = int(t0 * RATE)
        out[i0:i0 + n] += (samp * env * amp)[: len(out) - i0]


def render_sound(bs, name, seconds=2.5):
    return Sequence(bs, bs.by_name[name]).render(seconds)
