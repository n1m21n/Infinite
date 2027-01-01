#!/usr/bin/env python3
"""Deterministic generator for Flicker-Free Pixels calibration corpus G (Section 6).

Seed 20261122, 200 kernels, up to 4 ops deep over sin, fract, floor, step,
smoothstep, abs, mod on uv and t, with temporal speeds spanning slow (0.25 Hz)
to past Nyquist (80 Hz).

Blind set B (D4: seed 20261123, up to 6 ops deep, 30% uv + v*t motion) is
intentionally NOT generated until the predictor is locked.
"""
import json
import math
import os
import random
import sys

SCRIPT_DIR = os.path.dirname(os.path.abspath(__file__))
STUDY_DIR = os.path.dirname(SCRIPT_DIR)
OUT_FILE = os.path.join(STUDY_DIR, "corpus", "G.json")

SEED_G = 20261122
COUNT_G = 200
OPS = ("sin", "fract", "floor", "step", "smoothstep", "abs", "mod")


def gen_kernel(rng, idx, max_depth=4):
    # Log-uniform temporal speed from 0.25 Hz to 80 Hz (past 60 fps Nyquist = 30 Hz).
    speed = round(math.exp(rng.uniform(math.log(0.25), math.log(80.0))), 3)
    spatial = round(rng.uniform(1.0, 12.0), 3)
    depth = rng.randint(1, max_depth)

    lines = [
        f"param float speed = {speed} [0.0, 120.0];",
        f"param float spatial = {spatial} [0.5, 24.0];",
        "p = (uv - 0.5) * vec2(aspect, 1.0);",
    ]

    # Pick base coordinate expression combining space and time.
    base_kind = rng.choice(("phase_add", "radial", "scroll_x", "scroll_xy"))
    if base_kind == "phase_add":
        lines.append("x = p.x * spatial + t * speed;")
    elif base_kind == "radial":
        lines.append("x = length(p) * spatial - t * speed;")
    elif base_kind == "scroll_x":
        lines.append("x = (p.x + t * speed * 0.1) * spatial;")
    else:
        lines.append("x = (p.x + p.y) * spatial + t * speed;")

    ops_used = []
    for step_i in range(depth):
        op = rng.choice(OPS)
        ops_used.append(op)
        if op == "sin":
            k = round(rng.uniform(1.0, 6.283), 3)
            lines.append(f"x = sin(x * {k}) * 0.5 + 0.5;")
        elif op == "fract":
            lines.append("x = fract(x);")
        elif op == "floor":
            m = rng.choice((2.0, 4.0, 8.0))
            lines.append(f"x = fract(floor(x * {m}) / {m});")
        elif op == "step":
            th = round(rng.uniform(0.2, 0.8), 3)
            lines.append(f"x = step({th}, fract(x));")
        elif op == "smoothstep":
            lo = round(rng.uniform(0.1, 0.4), 3)
            hi = round(rng.uniform(lo + 0.15, 0.9), 3)
            lines.append(f"x = smoothstep({lo}, {hi}, fract(x));")
        elif op == "abs":
            lines.append("x = abs(sin(x * 3.14159));")
        elif op == "mod":
            m = round(rng.uniform(0.5, 2.0), 3)
            lines.append(f"x = mod(abs(x), {m}) / {m};")

    lines.append("v = clamp(x, 0.0, 1.0);")
    lines.append("col = vec3(v);")
    return {
        "id": f"G-{idx:03d}",
        "seed": SEED_G,
        "speed_hz": speed,
        "spatial": spatial,
        "base_kind": base_kind,
        "depth": depth,
        "ops": ops_used,
        "has_discontinuity": any(o in ("fract", "floor", "step", "mod") for o in ops_used),
        "code": "\n".join(lines),
    }


def main():
    rng = random.Random(SEED_G)
    kernels = [gen_kernel(rng, i) for i in range(COUNT_G)]
    os.makedirs(os.path.dirname(OUT_FILE), exist_ok=True)
    with open(OUT_FILE, "w", encoding="utf-8") as f:
        json.dump(kernels, f, indent=2)
        f.write("\n")
    disc = sum(k["has_discontinuity"] for k in kernels)
    fast = sum(k["speed_hz"] >= 12.0 for k in kernels)
    print(
        f"Generated {len(kernels)} calibration kernels (seed {SEED_G}) -> {OUT_FILE} "
        f"({disc} with discontinuous ops, {fast} with speed >= 12 Hz)"
    )
    return 0


if __name__ == "__main__":
    sys.exit(main())
