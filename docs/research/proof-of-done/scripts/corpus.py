#!/usr/bin/env python3
"""Fixes which patches calibrate and which are held out. Run once, before measuring; writes data/corpus.json."""
import glob, hashlib, json, pathlib, random, re
ROOT = pathlib.Path(__file__).resolve().parents[4]
OUT = pathlib.Path(__file__).resolve().parents[1] / "data/corpus.json"
FILES = re.compile(r"\.(wav|aiff?|mp3|flac|png|jpe?g|mp4|mov|glb|gltf|obj|hdr|exr|vst3|component)\b", re.I)
LIVE = re.compile(r"^node \d+ .*(Camera Input|Webcam|Microphone|Audio In|MIDI In|Syphon|Spout|NDI|OSC|Plugin|VST)", re.M)

def usable(pattern):
    out = []
    for f in sorted(glob.glob(str(ROOT / pattern), recursive=True)):
        t = open(f, errors="replace").read()
        if not FILES.search(t) and not LIVE.search(t) and len(re.findall(r"^node ", t, re.M)) >= 3:
            out.append(f)
    return out

def row(f):
    return {"path": str(pathlib.Path(f).relative_to(ROOT)), "sha256": hashlib.sha256(open(f, "rb").read()).hexdigest()}

rng = random.Random(20261224)
templates = usable("website/assets/templates/*.inf")
sets = {
    "calibration": usable("assets/examples/**/*.inf") + usable("assets/templates/*.inf"),
    "held_out": usable("website/assets/community/*.inf*") + sorted(rng.sample(templates, 24)),
}
OUT.write_text(json.dumps({"seed": 20261224, **{k: [row(f) for f in v] for k, v in sets.items()}}, indent=1) + "\n")
print({k: len(v) for k, v in sets.items()})
