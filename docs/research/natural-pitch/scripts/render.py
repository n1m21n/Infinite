#!/usr/bin/env python3
"""Render every baseline condition through the installed Infinite app, headless.

    render.py INFINITE_BIN DATA_DIR OUT_DIR [--only pass,ks_g0,ks_g60]

Each condition is one patch: Audio File -> effect -> Audio Out, rendered with
`--audio-summary ... --wav` at the clip's own rate and length (+ 0.2 s tail).
A passthrough patch (no effect) is rendered once per clip as the bench check: it must match the input
sample for sample. Existing outputs are skipped, so the run can resume.
"""
import json
import os
import subprocess
import sys

import soundfile as sf

KEYSNAP = "node 2 AudioEffects Key-Snap\n  id fx\n  f scale 13\n  f snap 1\n  f mix 1\n  f glide {glide}\nend\n"
SHIFTER = "node 2 AudioEffects Pitch Shifter\n  id fx\n  f pitch {pitch}\n  f spectral {spectral}\n  f mix 1\nend\n"

# (name, version, effect block or None)
CONDITIONS = [
    ("pass", "natural", None),
    ("ks_g0", "natural", KEYSNAP.format(glide=0)),
    ("ks_g60", "natural", KEYSNAP.format(glide=60)),
    ("ks_g200", "natural", KEYSNAP.format(glide=200)),
    ("ks_g0", "synthetic", KEYSNAP.format(glide=0)),
    ("ks_g60", "synthetic", KEYSNAP.format(glide=60)),
    ("ks_g200", "synthetic", KEYSNAP.format(glide=200)),
    ("td_up4", "natural", SHIFTER.format(pitch=4, spectral=0)),
    ("td_dn4", "natural", SHIFTER.format(pitch=-4, spectral=0)),
    ("sp_up4", "natural", SHIFTER.format(pitch=4, spectral=1)),
    ("sp_dn4", "natural", SHIFTER.format(pitch=-4, spectral=1)),
]


def patch_text(wav, fx):
    p = "infinite-patch 1\nnode 1 Modulators Audio File\n  id src\n"
    p += f"  s path {wav}\n  b loop 0\n  f volume 1\nend\n"
    if fx:
        p += fx
    p += "node 3 Utility Audio Out\n  id out\nend\n"
    p += "aud fx audio src\naud out 0 fx\n" if fx else "aud out 0 src\n"
    return p


def main():
    a = sys.argv[1:]
    only = set(a[a.index("--only") + 1].split(",")) if "--only" in a else None  # e.g. pass,ks_g0,ks_g60
    if only:
        a = a[:a.index("--only")]
    if len(a) != 3:
        print(__doc__)
        return 1
    app, data, out = a
    os.makedirs(os.path.join(out, "patches"), exist_ok=True)
    clips = sorted(f for f in os.listdir(os.path.join(data, "natural")) if f.endswith(".wav"))
    failed = 0
    for clip in clips:
        for cond, version, fx in CONDITIONS:
            if only and cond not in only:
                continue
            dst_dir = os.path.join(out, version, cond)
            os.makedirs(dst_dir, exist_ok=True)
            dst = os.path.join(dst_dir, clip)
            if os.path.exists(dst):
                continue
            src = os.path.join(data, version, clip)
            info = sf.info(src)
            inf = os.path.join(out, "patches", f"{version}_{cond}_{clip[:-4]}.inf")
            with open(inf, "w") as f:
                f.write(patch_text(src, fx))
            cmd = [app, "--audio-summary", inf, dst[:-4] + ".json", "--wav", dst,
                   "--sample-rate", str(info.samplerate), "--duration", f"{info.duration + 0.2:.3f}"]
            r = subprocess.run(cmd, capture_output=True, text=True)
            last = r.stdout.strip().splitlines()[-1] if r.stdout.strip() else "{}"
            ok = r.returncode == 0 and json.loads(last).get("ok")
            if not ok:
                failed += 1
                print("FAIL", version, cond, clip, last[:300], flush=True)
            else:
                print("ok", version, cond, clip, flush=True)
    print("failed:", failed)
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
