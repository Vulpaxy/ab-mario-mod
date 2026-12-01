"""Decrypt / re-encrypt Angry Birds (PC 4.0) data .lua files.

Each file is AES-256-CBC (zero IV, PKCS7 padding) over a single-file 7z
archive whose only coder is LZMA. We parse just enough of the 7z header to get
the LZMA props, unpacked size and CRC, then decode with Python's lzma module;
encrypting writes the same minimal 7z layout back out.

Usage:
  python -I decrypt_data.py <AngryBirds data dir> <output dir>      (decrypt all)
  python -I decrypt_data.py --encrypt <plain file> <game .lua file> (encrypt one)
Decrypted output is the user's own game data: keep it local, never commit or ship it.
"""
import lzma
import os
import struct
import sys
import zlib

from cryptography.hazmat.primitives.ciphers import Cipher, algorithms, modes

KEY = b"USCaPQpA4TSNVxMI1v9SK9UC0yZuAnb2"
SIG = b"7z\xbc\xaf\x27\x1c"


class Reader:
    def __init__(self, b):
        self.b, self.i = b, 0

    def byte(self):
        v = self.b[self.i]
        self.i += 1
        return v

    def take(self, n):
        v = self.b[self.i:self.i + n]
        self.i += n
        return v

    def number(self):
        # 7z variable-length number: leading 1-bits of the first byte = extra bytes.
        first = self.byte()
        mask, value = 0x80, 0
        for n in range(8):
            if not first & mask:
                return value | ((first & (mask - 1)) << (8 * n))
            value |= self.byte() << (8 * n)
            mask >>= 1
        return value

    def expect(self, v, what):
        got = self.byte()
        if got != v:
            raise ValueError(f"expected {what} (0x{v:02x}) at {self.i - 1}, got 0x{got:02x}")


def parse_header(h):
    """Return (lzma_props, unpack_size, crc_or_None) for a one-folder, one-LZMA-coder 7z."""
    r = Reader(h)
    r.expect(0x01, "Header")
    r.expect(0x04, "MainStreamsInfo")
    r.expect(0x06, "PackInfo")
    r.number()                       # pack pos
    if r.number() != 1:
        raise ValueError("more than one pack stream")
    r.expect(0x09, "Size")
    r.number()                       # packed size
    r.expect(0x00, "End")
    r.expect(0x07, "UnpackInfo")
    r.expect(0x0B, "Folder")
    if r.number() != 1:
        raise ValueError("more than one folder")
    r.expect(0x00, "External=0")
    if r.number() != 1:
        raise ValueError("more than one coder")
    flags = r.byte()
    coder_id = r.take(flags & 0x0F)
    if coder_id != b"\x03\x01\x01":
        raise ValueError(f"coder is not LZMA: {coder_id.hex()}")
    if flags & 0x10:
        raise ValueError("complex coder")
    props = r.take(r.number()) if flags & 0x20 else b""
    r.expect(0x0C, "CodersUnpackSize")
    size = r.number()
    crc = None
    nxt = r.byte()
    if nxt == 0x0A:                  # folder CRC
        if r.byte():                 # all defined
            crc = struct.unpack("<I", r.take(4))[0]
        nxt = r.byte()
    # Substream CRC (inside SubStreamsInfo) is the same as the folder CRC for one file.
    if crc is None and nxt == 0x00 and r.byte() == 0x08:
        if r.byte() == 0x0A and r.byte():
            crc = struct.unpack("<I", r.take(4))[0]
    return props, size, crc


def decode(data):
    d = Cipher(algorithms.AES(KEY), modes.CBC(b"\0" * 16)).decryptor()
    p = d.update(data) + d.finalize()
    if p[:6] != SIG:
        raise ValueError("not a 7z after decryption (wrong key?)")
    next_off, next_size = struct.unpack_from("<QQ", p, 12)
    props, size, crc = parse_header(p[32 + next_off:32 + next_off + next_size])
    if len(props) != 5:
        raise ValueError("bad LZMA props")
    lclppb, dict_size = props[0], struct.unpack("<I", props[1:5])[0]
    filt = {"id": lzma.FILTER_LZMA1, "lc": lclppb % 9, "lp": (lclppb // 9) % 5,
            "pb": lclppb // 45, "dict_size": dict_size}
    dec = lzma.LZMADecompressor(lzma.FORMAT_RAW, filters=[filt])
    out = dec.decompress(p[32:32 + next_off], max_length=size)
    if len(out) != size:
        raise ValueError(f"short output {len(out)}/{size}")
    if crc is not None and zlib.crc32(out) != crc:
        raise ValueError("CRC mismatch")
    return out, crc is not None


def number(v):
    """Encode a 7z variable-length number (inverse of Reader.number)."""
    for n in range(8):
        if v < (1 << (7 * (n + 1))):
            first = (0xFF00 >> n) & 0xFF            # n leading 1-bits
            high = v >> (8 * n)
            return bytes([first | high]) + (v & ((1 << (8 * n)) - 1)).to_bytes(n, "little")
    return b"\xff" + v.to_bytes(8, "little")


def encode(plain, name):
    """Build the encrypted file the game expects from plain (or bytecode) Lua bytes."""
    lc, lp, pb, dict_size = 3, 0, 2, 1 << 16
    packed = lzma.compress(plain, format=lzma.FORMAT_RAW, filters=[
        {"id": lzma.FILTER_LZMA1, "lc": lc, "lp": lp, "pb": pb, "dict_size": dict_size}])
    props = bytes([lc + 9 * lp + 45 * pb]) + struct.pack("<I", dict_size)
    fname = name.encode("utf-16-le") + b"\0\0"
    h = (b"\x01\x04"
         + b"\x06" + number(0) + number(1) + b"\x09" + number(len(packed)) + b"\x00"
         + b"\x07\x0b" + number(1) + b"\x00" + number(1)
         + b"\x23\x03\x01\x01" + number(len(props)) + props
         + b"\x0c" + number(len(plain)) + b"\x00"
         + b"\x08\x0a\x01" + struct.pack("<I", zlib.crc32(plain)) + b"\x00\x00"
         + b"\x05" + number(1)
         + b"\x11" + number(len(fname) + 1) + b"\x00" + fname
         + b"\x15\x06\x01\x00" + struct.pack("<I", 0x20)
         + b"\x00\x00")
    tail = struct.pack("<QQI", len(packed), len(h), zlib.crc32(h))
    archive = SIG + b"\x00\x03" + struct.pack("<I", zlib.crc32(tail)) + tail + packed + h
    pad = 16 - len(archive) % 16
    archive += bytes([pad]) * pad
    e = Cipher(algorithms.AES(KEY), modes.CBC(b"\0" * 16)).encryptor()
    return e.update(archive) + e.finalize()


def encrypt_one(src, dst):
    with open(src, "rb") as f:
        plain = f.read()
    data = encode(plain, os.path.basename(dst))
    back, _ = decode(data)                       # round-trip check before writing
    if back != plain:
        sys.exit("round-trip mismatch, not writing")
    with open(dst, "wb") as f:
        f.write(data)
    print(f"encrypted {src} -> {dst} ({len(plain)} -> {len(data)} bytes, round-trip OK)")


def main():
    if len(sys.argv) == 4 and sys.argv[1] == "--encrypt":
        return encrypt_one(sys.argv[2], sys.argv[3])
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    src, dst = sys.argv[1], sys.argv[2]
    ok = checked = 0
    failed = []
    for root, _, files in os.walk(src):
        for name in files:
            if not name.lower().endswith(".lua"):
                continue
            path = os.path.join(root, name)
            rel = os.path.relpath(path, src)
            try:
                with open(path, "rb") as f:
                    out, had_crc = decode(f.read())
            except Exception as e:
                failed.append((rel, str(e)))
                continue
            target = os.path.join(dst, rel)
            os.makedirs(os.path.dirname(target), exist_ok=True)
            with open(target, "wb") as f:
                f.write(out)
            ok += 1
            checked += had_crc
    print(f"decrypted {ok} files ({checked} CRC-verified), {len(failed)} failed")
    for rel, err in failed[:20]:
        print(f"  FAIL {rel}: {err}")


if __name__ == "__main__":
    main()
