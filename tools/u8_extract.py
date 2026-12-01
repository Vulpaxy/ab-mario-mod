"""Unpack a Nintendo U8 archive (.arc, magic 55 AA 38 2D) from the user's own disc.

Usage: python -I u8_extract.py <file.arc> <output dir>
"""
import os
import struct
import sys


def extract(path, out):
    data = open(path, "rb").read()
    magic, root, _hsize, _doff = struct.unpack_from(">IIII", data, 0)
    if magic != 0x55AA382D:
        sys.exit(f"{path}: not a U8 archive (LZ-compressed archives are not handled)")
    count = struct.unpack_from(">I", data, root + 8)[0]
    strings = root + count * 12
    nodes = [struct.unpack_from(">BxHII", data, root + i * 12) for i in range(count)]
    # name offset is 24-bit: high byte sits in the skipped pad (always 0 in practice)
    ends = []                                  # (end index, directory path)
    cur = out
    for i, (kind, name_off, off, size) in enumerate(nodes):
        while ends and i >= ends[-1][0]:
            ends.pop()
            cur = ends[-1][1] if ends else out
        name = data[strings + name_off:data.index(b"\0", strings + name_off)].decode("ascii", "replace")
        if i == 0:
            ends.append((size, out))
            continue
        if kind == 1:                          # directory: size = index after its last child
            cur = os.path.join(cur, name)
            os.makedirs(cur, exist_ok=True)
            ends.append((size, cur))
        else:
            os.makedirs(cur, exist_ok=True)
            with open(os.path.join(cur, name), "wb") as f:
                f.write(data[off:off + size])
            print(f"{os.path.relpath(os.path.join(cur, name), out)}  {size}")


if __name__ == "__main__":
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    extract(sys.argv[1], sys.argv[2])
