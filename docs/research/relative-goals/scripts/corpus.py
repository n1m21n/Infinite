#!/usr/bin/env python3
"""Fixes the three sets of this study (README 3). Run once, before measuring; writes data/corpus.json."""
import hashlib, json, pathlib, random, re, sys

ROOT = pathlib.Path(__file__).resolve().parents[4]
FIRST = ROOT / "docs/research/proof-of-done"
FILES = re.compile(r"\.(wav|aiff?|mp3|flac|png|jpe?g|mp4|mov|glb|gltf|obj|hdr|exr|vst3|component)\b", re.I)
LIVE = re.compile(r"^node \d+ .*(Camera Input|Webcam|Microphone|Audio In|MIDI In|Syphon|Spout|NDI|OSC|Plugin|VST)", re.M)


def usable(pattern):
    """The rule of the first study: no outside file, no live input, three nodes or more."""
    texts = {f: f.read_text(errors="replace") for f in sorted(ROOT.glob(pattern))}
    return [f for f, t in texts.items() if not FILES.search(t) and not LIVE.search(t) and len(re.findall(r"^node ", t, re.M)) >= 3]


def row(f):
    return {"path": str(f.relative_to(ROOT)), "sha256": hashlib.sha256(f.read_bytes()).hexdigest()}


if __name__ == "__main__":
    old = json.loads((FIRST / "data/corpus.json").read_text())
    spent = {w["path"] for w in old["calibration"] + old["held_out"]}
    templates = [f for f in usable("website/assets/templates/*.inf") if str(f.relative_to(ROOT)) not in spent]
    sets = {"practice": [ROOT / w["path"] for w in old["calibration"] + old["held_out"] if "/community/" not in w["path"]],
            "T": sorted(random.Random(20261226).sample(templates, 100)),
            "U": usable("website/assets/community/*.inf*") + usable("art/**/*.inf") + usable("docs/showcase/**/*.inf")}
    out = pathlib.Path(__file__).resolve().parents[1] / "data/corpus.json"
    out.write_text(json.dumps({"seed": 20261226, "templates_never_used": len(templates), **{k: [row(f) for f in v] for k, v in sets.items()}}, indent=1) + "\n")
    print(len(templates), {k: len(v) for k, v in sets.items()})
