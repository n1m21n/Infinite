#!/usr/bin/env python3
"""The lines of the third round (README 9): python3 lines3.py -> data/lines3.json"""
import json, random

import lines

NOISE = "noise3 noise4 fbm wave checker gradient white brick voronoi3".split()


def number(r, d):
    if d == 0 or r.random() < 0.5:
        return r.choice(["a", "b", "c", "a", "b", str(round(r.uniform(0.1, 4), r.choice([1, 2])))])
    return f"({number(r, d - 1)} {r.choice('+-*')} {number(r, d - 1)})"


def vector(r, d):
    k = r.random() if d else 0
    if k < 0.45: return f"vec3({number(r, 1)}, {number(r, 1)}, {number(r, 1)})"
    if k < 0.60: return f"normalize({vector(r, d - 1)})"
    if k < 0.75: return f"cross({vector(r, d - 1)}, {vector(r, d - 1)})"
    if k < 0.88: return f"({vector(r, d - 1)} * {number(r, 1)})"
    return f"({vector(r, d - 1)} + {vector(r, d - 1)})"


def of_vectors(r):
    k = r.random()
    if k < 0.33: return f"length({vector(r, 2)})"
    if k < 0.66: return f"dot({vector(r, 2)}, {vector(r, 2)})"
    return f"distance({vector(r, 2)}, {vector(r, 2)})"


def of_noise(r, name):
    p = vector(r, 1)
    x = {"noise4": lambda: f"noise4({p}, {number(r, 1)})",
         "fbm": lambda: f"fbm({p}, {r.randint(1, 5)}.0, {r.choice([0.4, 0.5, 0.65])}, {r.choice([1.9, 2.0, 2.3])})",
         "brick": lambda: f"brick({p}, {r.choice([0.02, 0.05, 0.1])})",
         "voronoi3": lambda: f"dot(voronoi3({p}), vec3(1.0, 0.5, 0.25))"}.get(name, lambda: f"{name}({p})")()
    return x if r.random() < 0.7 else f"({x} {r.choice('+-*')} {number(r, 1)})"


def draw(seed, n):
    r, out = random.Random(seed), {"vector": {}, "noise": {}}
    while len(out["vector"]) < n:
        x = of_vectors(r)
        if len(x) <= 240: out["vector"].setdefault(x, round(r.uniform(-2, 2), 2))
    while len(out["noise"]) < n:
        x = of_noise(r, NOISE[len(out["noise"]) % len(NOISE)])
        if len(x) <= 240: out["noise"].setdefault(x, round(r.uniform(-2, 2), 2))
    return {k: [{"line": x, "c": c} for x, c in v.items()] for k, v in out.items()}


if __name__ == "__main__":
    sets = {"practice": draw(3, 100), "held_out": draw(4, 300)}
    (lines.DATA / "lines3.json").write_text(json.dumps(sets, indent=0) + "\n")
    print({s: {k: len(v) for k, v in d.items()} for s, d in sets.items()})
