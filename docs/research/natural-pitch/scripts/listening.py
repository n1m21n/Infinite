#!/usr/bin/env python3
"""Build the owner's blind listening set: ours vs Key-Snap, 10 pairs.

    listening.py RENDER_DIR DATA_DIR OUT_DIR [--ours dpw_studio] [--theirs ks_g60] [--seed 5]

For 10 clips (both sexes, straight / vibrato / fry takes) it writes pair_NN_A.wav and pair_NN_B.wav,
6 s each from the same place, set to one RMS level (peak capped), A/B order random. The answer key goes to
OUT_DIR/.key.json, a hidden file: open it only after picking. OUT_DIR/original/ holds the uncorrected
6 s for reference. Pick in each pair the one that sounds more like a real singer singing in tune.
"""
import json
import os
import random
import sys

import numpy as np
import soundfile as sf

CLIPS = ["f1_caro_straight", "m1_caro_straight", "f3_caro_vibrato", "m3_caro_vibrato",
         "f5_scales_straight_a", "m4_scales_straight_a", "f2_caro_vibrato", "m5_caro_vibrato",
         "f4_scales_vocal_fry_a", "m2_caro_straight"]
START_S, LEN_S = 1.0, 6.0
TARGET_RMS, MAX_PEAK = 0.05, 0.9  # one listening level for every file (about -26 dBFS RMS)


def cut(path, sr_expect=None):
    x, sr = sf.read(path, dtype="float32")
    if x.ndim > 1:
        x = x[:, 0]
    a = int(START_S * sr)
    y = x[a:a + int(LEN_S * sr)].copy()
    f = int(0.02 * sr)
    y[:f] *= np.linspace(0, 1, f)
    y[-f:] *= np.linspace(1, 0, f)
    return y, sr


def main():
    a = sys.argv[1:]
    if len(a) < 3:
        print(__doc__)
        return 1
    renders, data, out = a[:3]
    ours = a[a.index("--ours") + 1] if "--ours" in a else "dpw_studio"
    theirs = a[a.index("--theirs") + 1] if "--theirs" in a else "ks_g60"
    rng = random.Random(int(a[a.index("--seed") + 1]) if "--seed" in a else 5)
    os.makedirs(os.path.join(out, "original"), exist_ok=True)
    key = {"ours": ours, "theirs": theirs, "pairs": {}}
    for i, clip in enumerate(CLIPS, 1):
        o, sr = cut(os.path.join(renders, "natural", ours, clip + ".wav"))
        t, _ = cut(os.path.join(renders, "natural", theirs, clip + ".wav"))
        src, _ = cut(os.path.join(data, "natural", clip + ".wav"))
        rms = lambda v: np.sqrt(np.mean(v ** 2)) + 1e-9
        g = TARGET_RMS / rms(o)
        g = min(g, MAX_PEAK / (max(np.abs(o).max(), np.abs(t * rms(o) / rms(t)).max()) * g + 1e-9) * g)
        o, t = o * g, t * rms(o * g) / rms(t)
        src *= rms(o) / rms(src)
        first_ours = rng.random() < 0.5
        A, B = (o, t) if first_ours else (t, o)
        sf.write(os.path.join(out, f"pair_{i:02d}_A.wav"), A, sr)
        sf.write(os.path.join(out, f"pair_{i:02d}_B.wav"), B, sr)
        sf.write(os.path.join(out, "original", f"pair_{i:02d}.wav"), src, sr)
        key["pairs"][f"{i:02d}"] = {"clip": clip, "ours": "A" if first_ours else "B"}
    json.dump(key, open(os.path.join(out, ".key.json"), "w"), indent=1)
    print("wrote", len(CLIPS), "pairs to", out)
    return 0


if __name__ == "__main__":
    sys.exit(main())
