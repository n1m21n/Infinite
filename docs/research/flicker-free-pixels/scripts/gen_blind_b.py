#!/usr/bin/env python3
"""Deterministic generator for Flicker-Free Pixels BLIND SET B (Decision D4).

Locked parameters from README.md Decision D4:
  - Seed: 20261123
  - Count: 200 kernels
  - Depth: up to 6 ops deep (G stops at 4)
  - 30% of kernels use explicit `uv + v*t` motion terms

Run ONLY AFTER the static predictor and its calibration constants are locked in git.
"""
import json
import math
import os
import random
import sys

SCRIPT_DIR = os.path.dirname(os.path.abspath(__file__))
STUDY_DIR = os.path.dirname(SCRIPT_DIR)
OUT_FILE = os.path.join(STUDY_DIR, "corpus", "B.json")

SEED_B = 20261123
COUNT_B = 200
OPS = ("sin", "fract", "floor", "step", "smoothstep", "abs", "mod")


def gen_kernel(rng, idx, max_depth=6):
    speed = round(math.exp(rng.uniform(math.log(0.25), math.log(80.0))), 3)
    spatial = round(rng.uniform(1.0, 12.0), 3)
    depth = rng.randint(1, max_depth)
    use_uv_motion = (idx % 10) < 3  # exact 30% (60 of 200)

    lines = [
        f"param float speed = {speed} [0.0, 120.0];",
        f"param float spatial = {spatial} [0.5, 24.0];",
    ]
    if use_uv_motion:
        vx = round(rng.uniform(0.1, 1.5), 3)
        vy = round(rng.uniform(-1.5, 1.5), 3)
        lines.append(f"p = (uv + vec2({vx}, {vy}) * t * speed * 0.1 - 0.5) * vec2(aspect, 1.0);")
        lines.append("x = length(p) * spatial;")
        base_kind = "uv_motion"
    else:
        lines.append("p = (uv - 0.5) * vec2(aspect, 1.0);")
        base_kind = rng.choice(("phase_add", "radial", "scroll_xy"))
        if base_kind == "phase_add":
            lines.append("x = p.x * spatial + t * speed;")
        elif base_kind == "radial":
            lines.append("x = length(p) * spatial - t * speed;")
        else:
            lines.append("x = (p.x + p.y) * spatial + t * speed;")

    ops_used = []
    for _ in range(depth):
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
        "id": f"B-{idx:03d}",
        "seed": SEED_B,
        "speed_hz": speed,
        "spatial": spatial,
        "base_kind": base_kind,
        "depth": depth,
        "ops": ops_used,
        "has_discontinuity": any(o in ("fract", "floor", "step", "mod") for o in ops_used),
        "code": "\n".join(lines),
    }


def main():
    rng = random.Random(SEED_B)
    kernels = [gen_kernel(rng, i) for i in range(COUNT_B)]
    os.makedirs(os.path.dirname(OUT_FILE), exist_ok=True)
    with open(OUT_FILE, "w", encoding="utf-8") as f:
        json.dump(kernels, f, indent=2)
        f.write("\n")
    uv_m = sum(k["base_kind"] == "uv_motion" for k in kernels)
    print(f"Generated {len(kernels)} BLIND set B kernels (seed {SEED_B}, {uv_m} with uv+v*t motion) -> {OUT_FILE}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
