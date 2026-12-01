"""NW4R sequence (RSEQ) command decoding, shared by the disassembler and synth."""

# opcode -> (name, argument layout). Layout letters: B u8, b s8, H u16, h s16,
# T u24 (offset), V varint.
OPS = {
    0x80: ("wait", "V"), 0x81: ("prg", "V"), 0x88: ("opentrack", "BT"), 0x89: ("jump", "T"),
    0x8A: ("call", "T"),
    0xB0: ("timebase", "B"), 0xB1: ("env_hold", "B"), 0xB2: ("monophonic", "B"),
    0xB3: ("velocity_range", "B"), 0xB4: ("biquad_type", "B"), 0xB5: ("biquad_value", "B"),
    0xC0: ("pan", "B"), 0xC1: ("volume", "B"), 0xC2: ("main_volume", "B"), 0xC3: ("transpose", "b"),
    0xC4: ("pitch_bend", "b"), 0xC5: ("bend_range", "B"), 0xC6: ("prio", "B"), 0xC7: ("note_wait", "B"),
    0xC8: ("tie", "B"), 0xC9: ("porta_key", "B"), 0xCA: ("mod_depth", "B"), 0xCB: ("mod_speed", "B"),
    0xCC: ("mod_type", "B"), 0xCD: ("mod_range", "B"), 0xCE: ("porta_on", "B"), 0xCF: ("porta_time", "B"),
    0xD0: ("attack", "B"), 0xD1: ("decay", "B"), 0xD2: ("sustain", "B"), 0xD3: ("release", "B"),
    0xD4: ("loop_start", "B"), 0xD5: ("volume2", "B"), 0xD6: ("print_var", "B"), 0xD7: ("span", "B"),
    0xD8: ("lpf", "B"), 0xD9: ("fxsend_a", "B"), 0xDA: ("fxsend_b", "B"), 0xDB: ("mainsend", "B"),
    0xDC: ("init_pan", "B"), 0xDD: ("mute", "B"), 0xDE: ("fxsend_c", "B"), 0xDF: ("damper", "B"),
    0xE0: ("mod_delay", "h"), 0xE1: ("tempo", "h"), 0xE3: ("sweep_pitch", "h"),
    0xFC: ("loop_end", ""), 0xFD: ("ret", ""), 0xFE: ("alloc_track", "H"), 0xFF: ("fin", ""),
}


class Cursor:
    def __init__(self, d, pc):
        self.d, self.pc = d, pc

    def u8(self):
        v = self.d[self.pc]; self.pc += 1; return v

    def s8(self):
        v = self.u8(); return v - 256 if v >= 128 else v

    def u16(self):
        v = self.d[self.pc] << 8 | self.d[self.pc + 1]; self.pc += 2; return v

    def s16(self):
        v = self.u16(); return v - 65536 if v >= 32768 else v

    def u24(self):
        v = self.d[self.pc] << 16 | self.d[self.pc + 1] << 8 | self.d[self.pc + 2]; self.pc += 3; return v

    def var(self):
        v = 0
        while True:
            b = self.u8()
            v = (v << 7) | (b & 0x7F)
            if not b & 0x80:
                return v

    def arg(self, kind):
        return {"B": self.u8, "b": self.s8, "H": self.u16, "h": self.s16, "T": self.u24, "V": self.var}[kind]()


def read_command(c):
    """Read one command. Returns (name, args, mode); mode is None,
    ('random', lo, hi) or ('var', index). Notes: name 'note', args [key, vel, len]."""
    op = c.u8()
    if op == 0xA2:                                       # 'if' prefix: run the command
        return read_command(c)
    if op in (0xA0, 0xA1, 0xA3, 0xA4, 0xA5):            # argument-modifier prefixes
        prefix, op = op, c.u8()
        if op < 0x80:
            key, vel = op, c.u8()
            if prefix in (0xA0, 0xA4):
                lo, hi = c.s16(), c.s16()
                return "note", [key, vel, lo], ("random", lo, hi)
            if prefix in (0xA1, 0xA5):
                return "note", [key, vel, 0], ("var", c.u8())
            return "note", [key, vel, c.var()], None
        name, layout = OPS.get(op, (f"op_{op:02x}", ""))
        head = [c.arg(k) for k in layout[:-1]]
        if prefix in (0xA0, 0xA4):
            lo, hi = c.s16(), c.s16()
            return name, head + [lo], ("random", lo, hi)
        if prefix in (0xA1, 0xA5):
            return name, head + [0], ("var", c.u8())
        return name, head + ([c.arg(layout[-1])] if layout else []), None
    if op < 0x80:
        return "note", [op, c.u8(), c.var()], None
    if op == 0xF0:                                       # extended commands
        ext = c.u8()
        if 0x80 <= ext <= 0x8B or 0x90 <= ext <= 0x95:  # variable ops: var u8, value s16
            return f"ext_{ext:02x}", [c.u8(), c.s16()], None
        return f"ext_{ext:02x}", [], None
    name, layout = OPS.get(op, (f"op_{op:02x}", ""))
    return name, [c.arg(k) for k in layout], None


def disassemble(d, base, off, limit=200):
    """List commands from base+off, following opentrack/jump/call (each once)."""
    out, seen = [], set()
    todo = [(0, off)]
    while todo and len(out) < limit:
        track, start = todo.pop(0)
        if (track, start) in seen:
            continue
        seen.add((track, start))
        c = Cursor(d, base + start)
        stack = []
        while len(out) < limit:
            at = c.pc - base
            name, args, mode = read_command(c)
            out.append((track, at, name, args, mode))
            if name == "opentrack":
                todo.append((args[0], args[1]))
            elif name == "jump":
                if args[0] in [s for _, s in seen]:
                    break
                c.pc = base + args[0]
            elif name == "call":
                stack.append(c.pc); c.pc = base + args[0]
            elif name == "ret":
                if not stack:
                    break
                c.pc = stack.pop()
            elif name == "fin":
                break
    return out
