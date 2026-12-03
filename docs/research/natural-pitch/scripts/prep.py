#!/usr/bin/env python3
"""Make the two test versions of every subset clip.

    prep.py AUDIO_DIR OUT_DIR

natural/<clip>.wav    the first 12 s of the clip, unchanged
synthetic/<clip>.wav  the same 12 s detuned by a known curve (varispeed, so no shifter artefacts)
synthetic/<clip>.npz  the curve: 'cents' per output sample is decimated to 'hop' samples

The detune is +35 cents plus a slow 15-cent drift (period 3 s). Varispeed moves the formants with the
pitch by the same tiny ratio (under 3%) and warps time slightly; the npz keeps the source time of every
output sample so ground truth can be read at the right place.
"""
import os
import sys

import numpy as np
import soundfile as sf

CROP_S = 12.0
OFFSET_CENTS = 35.0
DRIFT_CENTS = 15.0
DRIFT_PERIOD_S = 3.0
HOP = 256


def detune(x, sr):
    n = len(x)
    t = np.arange(n) / sr
    cents = OFFSET_CENTS + DRIFT_CENTS * np.sin(2 * np.pi * t / DRIFT_PERIOD_S)
    rate = 2.0 ** (cents / 1200.0)  # read speed: >1 raises pitch
    src = np.concatenate([[0.0], np.cumsum(rate[:-1])])
    keep = src <= n - 2
    src = src[keep]
    i = src.astype(np.int64)
    fr = src - i
    y = x[i] * (1 - fr) + x[i + 1] * fr  # linear interpolation; 44.1 kHz voice has little energy near Nyquist
    return y.astype(np.float32), cents[keep], src


def main():
    if len(sys.argv) != 3:
        print(__doc__)
        return 1
    src_dir, out = sys.argv[1], sys.argv[2]
    for sub in ("natural", "synthetic"):
        os.makedirs(os.path.join(out, sub), exist_ok=True)
    for name in sorted(os.listdir(src_dir)):
        if not name.endswith(".wav"):
            continue
        x, sr = sf.read(os.path.join(src_dir, name), dtype="float32")
        if x.ndim > 1:
            x = x.mean(axis=1)
        x = x[: int(CROP_S * sr)]
        sf.write(os.path.join(out, "natural", name), x, sr)
        y, cents, srcpos = detune(x, sr)
        sf.write(os.path.join(out, "synthetic", name), y, sr)
        np.savez(os.path.join(out, "synthetic", name[:-4] + ".npz"),
                 cents=cents[::HOP], src=srcpos[::HOP], hop=HOP, sr=sr)
        print(name, f"{len(x) / sr:.1f}s")
    return 0


if __name__ == "__main__":
    sys.exit(main())
