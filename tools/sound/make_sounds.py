"""Build the player characters' sound effects from the user's own NSMBW sound archive.

Usage: python -I make_sounds.py <wii_mj2d_sound.brsar> <game data/audio/sfx> [IDS...]

For each character writes <id>_*.wav (e.g. luigi_jump2.wav; 44.1 kHz mono 16-bit)
into the game's data/audio/sfx, where mod/mario.lua registers them. Effects are
shared; voice lines are each character's own.
Most NSMBW effects are sequences, rendered by synth.py with the game's own
instrument waves; voice lines are copied as recorded.
Renders of the user's own disc: keep them local, never commit.
"""
import os
import sys
import wave

import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from brsar import Brsar          # noqa: E402
from synth import render_sound   # noqa: E402

RATE = 44100

# character id -> NSMBW voice code (SE_VOC_<code>_*). KO/KO2 = Yellow/Blue Toad.
# PLAIN = the same sound effects without any voice (plain_*.wav), for characters
# that have no voice of their own (the optional Wario/Waluigi).
VOICES = {"MARIO": "MA", "LUIGI": "LU", "YTOAD": "KO", "BTOAD": "KO2", "PLAIN": None}

# Bonus characters whose fan mod ships its own sound archive (README "Bonus
# characters"): id -> (folder next to AB Mario.exe, voice code it replaced).
# The princess mods replaced the Toads' voices: Peach's clips are in Blue Toad's
# (KO2), Daisy's in Yellow Toad's (KO); Rosalina reuses Peach's. (Not the same
# slots as their models.) Made automatically when the folder holds the mod's
# wii_mj2d_sound.brsar; otherwise they keep plain sounds.
BONUS_VOICES = {"PEACH": ("Peach", "KO2"), "DAISY": ("Rosalina and Daisy", "KO"),
                "ROSALINA": ("Rosalina and Daisy", "KO2")}


def bonus_brsar(game, folder):
    # <launcher>/Bonus Characters/<folder> (game in <launcher>/Game), or older layouts
    for base in (os.path.join(game, "..", "Bonus Characters", folder),
                 os.path.join(game, "Bonus Characters", folder), os.path.join(game, folder)):
        found = _find_brsar(base)
        if found:
            return found
    return None


def _find_brsar(base):
    for root, _d, files in os.walk(base):
        for f in files:
            if f.lower() == "wii_mj2d_sound.brsar":
                return os.path.join(root, f)
    return None

# clip -> NSMBW sounds mixed together. "voice:" = recorded wave; {V} = voice code.
CLIPS = {
    "player_jump":       ["SE_PLY_JUMP"],
    "player_jump2":      ["SE_PLY_2NDJUMP", "voice:SE_VOC_{V}_JUMP_2ND"],
    "player_jump3":      ["SE_PLY_3RDJUMP", "voice:SE_VOC_{V}_JUMP_3RD"],
    "player_spinjump":   ["SE_PLY_SPIN_ATTACK"],
    "player_twirl":      ["SE_PLY_SPIN_ONCE"],
    "player_pound":      ["voice:SE_PLY_HIP_ATTACK"],
    "player_walljump":   ["voice:SE_PLY_KABE_KICK", "voice:SE_VOC_{V}_WALL_KICK"],
    "player_skid":       ["voice:SE_PLY_BRAKE"],
    "player_land":       ["voice:SE_PLY_LAND_DIRT"],
    # NSMBW shell kick ("kame keru") + throw voice; SE_PLY_KICK is an empty sequence
    "player_throw":      ["SE_EMY_KAME_KERU", "voice:SE_VOC_{V}_NAGERU"],
    # throwing another player: just the throw voice (no shell kick); characters
    # without a voice (PLAIN) get the kick instead (see PLAIN_ONLY)
    "player_throwplayer": ["voice:SE_VOC_{V}_NAGERU"],
    # knocked over by another player's ground pound or a thrown bird: the "ouch"
    # NSMBW plays when ground-pounded by a player (voiceless: a thud)
    "player_knocked":    ["voice:SE_VOC_{V}_HIP_ATTACKED"],
    # bouncing off another player's head (NSMBW's own sound for it)
    "player_stompplayer": ["SE_PLY_PLAYER_FUMU"],
    # propeller suit: launch (+ each character's own propeller voice), spin while
    # drifting, drill, drill landing
    "player_prop":       ["SE_PLY_PRPL_JUMP", "voice:SE_VOC_{V}_PRPL_JUMP"],
    "player_propspin":   ["SE_PLY_PRPL_LETDOWN_SPIN"],
    "player_drill":      ["SE_PLY_PRPL_LETDOWN_FAST"],
    "player_drilland":   ["SE_PLY_PRPL_LETDOWN_FAST_LAND"],
}
CLIPS.update({f"player_stomp{i}": [f"SE_EMY_FUMU_{i}"] for i in range(1, 8)})
PLAIN_ONLY = {"player_throwplayer": ["SE_EMY_KAME_KERU"],   # voiceless fallbacks
              "player_knocked": ["SE_PLY_HIT_GENERAL_OBJ"]}


def to_rate(x, rate):
    if rate == RATE:
        return x.astype(np.float32)
    n = int(len(x) * RATE / rate)
    return np.interp(np.arange(n) * rate / RATE, np.arange(len(x)), x.astype(np.float32))


def part(bs, spec, cache):
    if spec in cache:
        return cache[spec]
    if spec.startswith("voice:"):                       # first note's wave, as recorded
        rate, chans = bs.extract(spec[6:])
        x = to_rate(np.mean([c.astype(np.float32) for c in chans], axis=0), rate)
    else:                                               # full sequence render
        x = render_sound(bs, spec)
    x = x / (np.abs(x).max() or 1)
    cache[spec] = x
    return x


# louder clips: gain with soft limiting (the game can't play above full volume)
GAIN = {"player_knocked": 2.2}


def save(path, x, gain=1.0):
    peak = np.abs(x).max() or 1
    x = x / peak
    if gain > 1:
        x = np.tanh(x * gain) / np.tanh(gain)              # louder, peaks rounded off
        x = np.clip(x * 0.98 * 32767, -32768, 32767).astype("<i2")
    else:
        x = np.clip(x * 0.8 * 32767, -32768, 32767).astype("<i2")
    with wave.open(path, "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(RATE)
        w.writeframes(x.tobytes())


def main():
    bs = Brsar(sys.argv[1])
    root = sys.argv[2]
    ids = [i for i in (sys.argv[3:] or list(VOICES)) if i in VOICES]   # bonus ids: below
    cache = {}
    make(bs, root, ids, VOICES, cache)
    # bonus characters with their mod's own voices (<game>/data/audio/sfx)
    game = os.path.abspath(os.path.join(root, "..", "..", ".."))
    opened = {}
    for cid, (folder, code) in BONUS_VOICES.items():
        if sys.argv[3:] and cid not in sys.argv[3:]:
            continue
        path = bonus_brsar(game, folder)
        if not path:
            continue
        if path not in opened:
            opened[path] = (Brsar(path), {})
        mbs, mcache = opened[path]
        make(mbs, root, [cid], {cid: code}, mcache)


def make(bs, root, ids, voices, cache):
    for cid in ids:
        out = root
        os.makedirs(out, exist_ok=True)
        for clip, specs in CLIPS.items():
            specs = [s for s in specs if voices[cid] or "{V}" not in s]   # PLAIN: no voice
            if not specs:
                specs = PLAIN_ONLY.get(clip, [])
            if not specs:
                continue
            parts = [part(bs, s.replace("{V}", voices[cid] or ""), cache) for s in specs]
            mix = np.zeros(max(len(p) for p in parts), np.float32)
            for p in parts:
                mix[:len(p)] += p
            name = clip.replace("player_", cid.lower() + "_")      # e.g. luigi_jump2
            save(os.path.join(out, name + ".wav"), mix[: int(RATE * 2.5)], GAIN.get(clip, 1.0))
        print(f"{cid:6s} {len(CLIPS)} clips -> {out}")


if __name__ == "__main__":
    main()
