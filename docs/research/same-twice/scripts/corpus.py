#!/usr/bin/env python3
"""Fixes the two sets of this study (README 3.1). Run once, before any row; writes data/corpus.json."""
import json, pathlib, random, sys

HERE = pathlib.Path(__file__).resolve().parent
ROOT = HERE.parents[3]
sys.path.insert(0, str(ROOT / "docs/research/relative-goals/scripts"))
from corpus import FIRST, row, usable  # noqa: E402

DATA = HERE.parent / "data"
old = json.loads((FIRST / "data/corpus.json").read_text())
goals = json.loads((ROOT / "docs/research/relative-goals/data/corpus.json").read_text())
spent = {w["path"] for w in old["calibration"] + old["held_out"] + goals["T"]}
rng = random.Random(20261226)
people = usable("website/assets/community/*.inf*")
known = sorted(rng.sample(people, 10))
fresh = [f for f in usable("website/assets/templates/*.inf") if str(f.relative_to(ROOT)) not in spent]
sets = {"calibration": [ROOT / w["path"] for w in old["calibration"]] + known,
        "held_out": [f for f in people if f not in known] + usable("art/**/*.inf") + usable("docs/showcase/**/*.inf") + sorted(rng.sample(fresh, 40))}
DATA.mkdir(exist_ok=True)
(DATA / "corpus.json").write_text(json.dumps({"seed": 20261226, **{k: [row(f) for f in v] for k, v in sets.items()}}, indent=1) + "\n")
print({k: len(v) for k, v in sets.items()}, [f.name for f in known])
