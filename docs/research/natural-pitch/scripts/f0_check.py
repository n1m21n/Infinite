#!/usr/bin/env python3
"""Gross F0 error of the method's detector against the pYIN ground truth (H4).

    f0_check.py DATA_DIR

For every natural clip, runs method.yin + method.gate (centred = studio, causal = live) and compares with
the refined pYIN F0 that metrics.py cached next to the clip (<clip>.wav.f0.npz). Frames counted: pYIN
voiced and our gate open, i.e. the frames the method would actually correct.

- gpe_20: share of those frames more than 20% off (the usual gross pitch error definition)
- gpe_50c: share more than 50 cents off (enough to pick the wrong note)
- recall: share of pYIN voiced frames the gate opens on
- false_open: share of pYIN unvoiced frames the gate opens on

The causal frame ends at the hop, so it is compared with pYIN FRAME/2 later (the centre of its window).
"""
import glob
import os
import sys

import numpy as np
import soundfile as sf

sys.path.insert(0, os.path.dirname(__file__))
import method  # noqa: E402


def check(wav, causal):
    x, sr = sf.read(wav, dtype="float64")
    if x.ndim > 1:
        x = x[:, 0]
    z = np.load(wav + ".f0.npz")
    ref, voiced = z["fine"], z["voiced"]
    f0, aper, level = method.yin(x, sr, causal)
    ok = method.gate(f0, aper, level, sr, causal)
    if causal:  # our frame i covers the window centred at pYIN frame i - FRAME/2/HOP
        d = method.FRAME // 2 // method.HOP
        f0, ok = f0[d:], ok[d:]
    n = min(len(f0), len(ref))
    f0, ok, ref, voiced = f0[:n], ok[:n], ref[:n], voiced[:n]
    both = ok & voiced & (ref > 0)
    c = np.abs(1200 * np.log2(f0[both] / ref[both])) if both.any() else np.array([])
    return dict(frames=int(both.sum()),
                gpe_20=float(np.mean(np.abs(f0[both] / ref[both] - 1) > 0.2)) if both.any() else 0.0,
                gpe_50c=float(np.mean(c > 50)) if c.size else 0.0,
                recall=float(np.mean(ok[voiced])) if voiced.any() else 0.0,
                false_open=float(np.mean(ok[~voiced])) if (~voiced).any() else 0.0)


def main():
    if len(sys.argv) < 2:
        print(__doc__)
        return 1
    wavs = sorted(glob.glob(os.path.join(sys.argv[1], "natural", "*.wav")))
    print("| Detector | clips | frames | gpe_20 (pooled) | gpe_50c (pooled) | worst clip gpe_50c | recall (median) | false_open (median) |")
    print("|---|---|---|---|---|---|---|---|")
    for causal in (False, True):
        rows = [(os.path.basename(w), check(w, causal)) for w in wavs]
        fr = np.array([r["frames"] for _, r in rows], float)
        g20 = np.sum([r["gpe_20"] * r["frames"] for _, r in rows]) / fr.sum()
        g50 = np.sum([r["gpe_50c"] * r["frames"] for _, r in rows]) / fr.sum()
        worst = max(rows, key=lambda t: t[1]["gpe_50c"])
        print(f"| {'live (causal)' if causal else 'studio (centred)'} | {len(rows)} | {int(fr.sum())} | "
              f"{100 * g20:.2f}% | {100 * g50:.2f}% | {worst[0]} {100 * worst[1]['gpe_50c']:.1f}% | "
              f"{100 * np.median([r['recall'] for _, r in rows]):.1f}% | "
              f"{100 * np.median([r['false_open'] for _, r in rows]):.2f}% |")
    return 0


if __name__ == "__main__":
    sys.exit(main())
