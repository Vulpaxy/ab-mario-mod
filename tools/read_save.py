"""Print a file the game wrote with saveLuaFile (settings, highscores, mod logs).

Those live in %APPDATA%\\Rovio\\Angry Birds and are AES-256-CBC (zero IV) over
plain Lua text, with a different key from the data files and no 7z wrapper.

Usage: python -I read_save.py <name or path>   e.g.  read_save.py mario_test.lua
"""
import os
import sys

from cryptography.hazmat.primitives.ciphers import Cipher, algorithms, modes

KEY = b"44iUY5aTrlaYoet9lapRlaK1Ehlec5i0"
SAVE_DIR = os.path.join(os.environ.get("APPDATA", ""), "Rovio", "Angry Birds")


def main():
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    path = sys.argv[1] if os.path.exists(sys.argv[1]) else os.path.join(SAVE_DIR, sys.argv[1])
    with open(path, "rb") as f:
        data = f.read()
    if len(data) % 16 or data.lstrip()[:1].isalpha():  # written unencrypted
        sys.stdout.write(data.decode("utf-8", errors="replace"))
        return
    p = Cipher(algorithms.AES(KEY), modes.CBC(b"\0" * 16)).decryptor().update(data)
    if p and 1 <= p[-1] <= 16 and p.endswith(bytes([p[-1]]) * p[-1]):
        p = p[:-p[-1]]                                # PKCS7 padding
    sys.stdout.write(p.rstrip(b"\0").decode("utf-8", errors="replace"))


if __name__ == "__main__":
    main()
