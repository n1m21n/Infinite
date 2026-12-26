#!/usr/bin/env python3
"""Fixes the two sets of this study. Run once, before any registered row; writes data/corpus.json."""
import json, pathlib, random, sys

HERE = pathlib.Path(__file__).resolve().parent
ROOT = HERE.parents[3]
sys.path.insert(0, str(ROOT / "docs/research/relative-goals/scripts"))
from corpus import row, usable  # noqa: E402

rng = random.Random(202612261)
sounds = lambda pattern: [f for f in usable(pattern) if "Audio Out" in f.read_text(errors="replace")]
people, layout = sounds("website/assets/community/*.inf*"), sounds("website/assets/templates/*.inf")
own = sounds("assets/templates/*.inf") + sounds("assets/examples/**/*.inf")
rng.shuffle(people); rng.shuffle(layout)
sets = {"practice": own + people[: len(people) // 3] + layout[:20],
        "held_out": people[len(people) // 3:] + sounds("art/**/*.inf") + sounds("docs/showcase/**/*.inf") + layout[20:120]}
(HERE.parent / "data/corpus.json").write_text(json.dumps({"seed": 202612261, **{k: [row(f) for f in sorted(v)] for k, v in sets.items()}}, indent=1) + "\n")
print({k: len(v) for k, v in sets.items()}, "community", len(people), "templates", len(layout))
