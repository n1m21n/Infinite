#!/usr/bin/env python3
"""Generate, backtest, and decontaminate expanded Visual v2 SFT dataset (field-pixel, sketch, formula).

Addresses the v1 data bottleneck (190 visual rows, only 17 sketch and 66 field-pixel)
by synthesizing diverse parameterized Infinite Visual examples, verifying 100% of them
with Infinite's live headless compiler + render oracle, and strictly decontaminating
against bench_v1.json, dev_v1.json, and bench_v2_spec.json.

Infinite, by Naman Soni (n1m21n), https://infinitedevices.org
"""
from __future__ import annotations

import hashlib
import json
import random
import re
import sys
from pathlib import Path
from typing import Any, Dict, List, Set, Tuple

TOOL_DIR = Path(__file__).resolve().parent
REPO_ROOT = TOOL_DIR.parent.parent
DATA_DIR = REPO_ROOT / "build" / "field-coder" / "data"

if str(TOOL_DIR) not in sys.path:
    sys.path.insert(0, str(TOOL_DIR))

import oracles  # noqa: E402
from prompts import DOMAIN_PROMPTS  # noqa: E402


PALETTES = [
    ("warm amber and deep obsidian", "vec3(0.05, 0.04, 0.07)", "vec3(0.95, 0.58, 0.16)", (0.05, 0.04, 0.07), (0.95, 0.58, 0.16)),
    ("electric cyan and midnight indigo", "vec3(0.04, 0.06, 0.14)", "vec3(0.14, 0.88, 0.96)", (0.04, 0.06, 0.14), (0.14, 0.88, 0.96)),
    ("vermilion coral and vellum cream", "vec3(0.93, 0.90, 0.84)", "vec3(0.88, 0.24, 0.14)", (0.93, 0.90, 0.84), (0.88, 0.24, 0.14)),
    ("emerald jade and charcoal slate", "vec3(0.06, 0.08, 0.09)", "vec3(0.16, 0.86, 0.56)", (0.06, 0.08, 0.09), (0.16, 0.86, 0.56)),
    ("magenta rose and deep violet", "vec3(0.08, 0.03, 0.14)", "vec3(0.94, 0.22, 0.68)", (0.08, 0.03, 0.14), (0.94, 0.22, 0.68)),
    ("solar gold and cobalt navy", "vec3(0.05, 0.10, 0.24)", "vec3(0.98, 0.78, 0.20)", (0.05, 0.10, 0.24), (0.98, 0.78, 0.20)),
    ("ice teal and plum shadow", "vec3(0.10, 0.05, 0.12)", "vec3(0.32, 0.92, 0.84)", (0.10, 0.05, 0.12), (0.32, 0.92, 0.84)),
    ("molten copper and basalt", "vec3(0.07, 0.06, 0.06)", "vec3(0.90, 0.42, 0.18)", (0.07, 0.06, 0.06), (0.90, 0.42, 0.18)),
]


def _word_ngrams(text: str, n: int) -> Set[Tuple[str, ...]]:
    words = re.findall(r"[a-z0-9_]+", (text or "").lower())
    if len(words) < n:
        return set()
    return {tuple(words[i : i + n]) for i in range(len(words) - n + 1)}


def _norm_sha(text: str) -> str:
    norm = re.sub(r"\s+", " ", (text or "").strip().lower())
    return hashlib.sha256(norm.encode("utf-8")).hexdigest()


def load_heldout_fingerprints() -> Tuple[Set[Tuple[str, ...]], Set[Tuple[str, ...]], Set[str]]:
    prompt_9g: Set[Tuple[str, ...]] = set()
    code_16g: Set[Tuple[str, ...]] = set()
    shas: Set[str] = set()
    for fname in ("bench_v1.json", "dev_v1.json", "bench_v2_spec.json"):
        p = DATA_DIR / fname
        if not p.exists():
            continue
        raw = json.loads(p.read_text(encoding="utf-8"))
        tasks = raw.get("tasks", raw) if isinstance(raw, dict) else raw
        for t in tasks:
            pr = str(t.get("prompt", ""))
            prompt_9g |= _word_ngrams(pr, 9)
            shas.add(_norm_sha(pr))
            for k in ("reference", "solution", "code", "start_patch"):
                if t.get(k):
                    code_16g |= _word_ngrams(str(t[k]), 16)
                    shas.add(_norm_sha(str(t[k])))
    return prompt_9g, code_16g, shas


def gen_field_pixel_candidates(rng: random.Random) -> List[Dict[str, str]]:
    out: List[Dict[str, str]] = []
    for idx in range(28):
        pname, c0, c1, _, _ = PALETTES[idx % len(PALETTES)]
        freq = round(rng.uniform(4.0, 18.0), 1)
        speed = round(rng.uniform(0.4, 2.2), 2)
        arms = rng.choice([3, 4, 5, 6, 8])
        # 1. Polar spiral with atan2 + cosine palette
        out.append({
            "kind": "field-pixel",
            "prompt": f"Write a Field Pixel shader creating an animated {arms}-arm polar spiral using {pname} with exposed speed and density params.",
            "code": (
                f"param float speed = {speed} [0.1, 4.0]\n"
                f"param float density = {freq} [2.0, 30.0]\n"
                f"p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5)\n"
                f"r = length(p)\n"
                f"a = atan2(p.y, p.x)\n"
                f"w = 0.5 + 0.5 * sin(r * density - t * speed * 3.0 + a * {float(arms)})\n"
                f"col = mix({c0}, {c1}, smoothstep(0.2, 0.85, w))"
            ),
        })
        # 2. Concentric pulsing SDF rings
        rad = round(rng.uniform(0.15, 0.38), 2)
        out.append({
            "kind": "field-pixel",
            "prompt": f"Write a Field Pixel kernel rendering glowing concentric ripple rings with radius {rad} in {pname}.",
            "code": (
                f"param float rings = {freq} [2.0, 28.0]\n"
                f"param float glow = 0.08 [0.02, 0.25]\n"
                f"p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5)\n"
                f"d = abs(length(p) - {rad} - 0.04 * sin(t * {speed}))\n"
                f"band = 0.5 + 0.5 * cos(length(p) * rings * 3.14159 - t * {speed} * 2.5)\n"
                f"halo = glow / (d + glow)\n"
                f"col = mix({c0}, {c1}, clamp(band * 0.55 + halo * 0.65, 0.0, 1.0))"
            ),
        })
        # 3. Domain-warped organic noise field
        scale = round(rng.uniform(2.5, 7.5), 1)
        out.append({
            "kind": "field-pixel",
            "prompt": f"Create a Field Pixel domain-warped organic noise pattern at scale {scale} colored in {pname}.",
            "code": (
                f"param float scale = {scale} [1.0, 12.0]\n"
                f"param float warp = 0.65 [0.0, 2.0]\n"
                f"p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5) * scale\n"
                f"q = vec2(noise(p.x + t * 0.25, p.y - t * 0.18), noise(p.x - 3.1, p.y + t * 0.22))\n"
                f"n = noise(p.x + q.x * warp * 2.0, p.y + q.y * warp * 2.0)\n"
                f"col = mix({c0}, {c1}, smoothstep(0.25, 0.78, n))"
            ),
        })
        # 4. Cosine rainbow interference plasma
        out.append({
            "kind": "field-pixel",
            "prompt": f"Write a Field Pixel animated wave interference plasma with frequency {freq} and cosine palette.",
            "code": (
                f"param float freq = {freq} [2.0, 24.0]\n"
                f"param float speed = {speed} [0.1, 4.0]\n"
                f"p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5)\n"
                f"v1 = sin(p.x * freq + t * speed)\n"
                f"v2 = sin(p.y * freq * 0.85 - t * speed * 1.2)\n"
                f"v3 = sin((p.x + p.y) * freq * 0.7 + t * speed * 0.7)\n"
                f"phase = (v1 + v2 + v3) * 0.22 + length(p) * 0.8\n"
                f"col = 0.5 + 0.5 * cos(6.28318 * (phase + vec3(0.0, 0.33, 0.67)))"
            ),
        })
        # 5. Tiled geometric grid cells with pulsing dots
        tiles = rng.choice([5, 6, 8, 10, 12])
        out.append({
            "kind": "field-pixel",
            "prompt": f"Write a Field Pixel {tiles}x{tiles} animated geometric dot lattice in {pname}.",
            "code": (
                f"param float cells = {float(tiles)} [2.0, 20.0]\n"
                f"param float radius = 0.32 [0.1, 0.48]\n"
                f"p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5) * cells\n"
                f"gv = fract(p) - 0.5\n"
                f"id = floor(p)\n"
                f"pulse = radius * (0.7 + 0.3 * sin(t * {speed} * 2.0 + id.x * 0.7 + id.y * 0.9))\n"
                f"m = 1.0 - smoothstep(pulse - 0.05, pulse + 0.05, length(gv))\n"
                f"col = mix({c0}, {c1}, m)"
            ),
        })
        # 6. Kaleidoscopic folded petals
        out.append({
            "kind": "field-pixel",
            "prompt": f"Write a Field Pixel {arms}-fold mirrored kaleidoscope blossom moving over time in {pname}.",
            "code": (
                f"param float folds = {float(arms)} [3.0, 12.0]\n"
                f"param float speed = {speed} [0.1, 3.0]\n"
                f"p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5)\n"
                f"r = length(p)\n"
                f"a = atan2(p.y, p.x) + t * speed * 0.3\n"
                f"petal = abs(cos(a * folds * 0.5)) * 0.35 + 0.08\n"
                f"edge = 1.0 - smoothstep(petal - 0.04, petal + 0.06, r)\n"
                f"ring = smoothstep(0.03, 0.0, abs(r - petal))\n"
                f"col = mix({c0}, {c1}, clamp(edge * 0.75 + ring * 0.6, 0.0, 1.0))"
            ),
        })
        # 7. Rotating checkerboard / moire wave
        out.append({
            "kind": "field-pixel",
            "prompt": f"Write a Field Pixel rotating moire wave grating with {pname} palette.",
            "code": (
                f"param float freq = {freq} [3.0, 32.0]\n"
                f"param float speed = {speed} [0.1, 3.0]\n"
                f"p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5)\n"
                f"ca = cos(t * speed * 0.4)\n"
                f"sa = sin(t * speed * 0.4)\n"
                f"rp = vec2(p.x * ca - p.y * sa, p.x * sa + p.y * ca)\n"
                f"g1 = 0.5 + 0.5 * sin(p.x * freq * 3.14159 + t)\n"
                f"g2 = 0.5 + 0.5 * sin(rp.y * freq * 3.14159 - t * 0.8)\n"
                f"col = mix({c0}, {c1}, g1 * g2)"
            ),
        })
    return out


def gen_sketch_candidates(rng: random.Random) -> List[Dict[str, str]]:
    out: List[Dict[str, str]] = []
    for idx in range(28):
        pname, _, _, bg, fg = PALETTES[idx % len(PALETTES)]
        count = rng.choice([8, 12, 16, 20, 24, 32])
        speed = round(rng.uniform(0.4, 2.0), 2)
        bg_s = f"{bg[0]:.2f}, {bg[1]:.2f}, {bg[2]:.2f}"
        fg_s = f"{fg[0]:.2f}, {fg[1]:.2f}, {fg[2]:.2f}"

        # 1. Concentric pulsing circles
        out.append({
            "kind": "sketch",
            "prompt": f"Write an Infinite Sketch `draw(t)` script drawing {count} pulsing concentric rings in {pname}.",
            "code": (
                f'param("rings", {count}, 4, 48);\n'
                f'param("speed", {speed}, 0.1, 4.0);\n\n'
                f"function draw(t) {{\n"
                f"  background({bg_s});\n"
                f"  noFill();\n"
                f"  strokeWeight(2.5);\n"
                f"  const cx = width * 0.5;\n"
                f"  const cy = height * 0.5;\n"
                f"  const maxR = Math.min(width, height) * 0.44;\n"
                f"  for (let i = 1; i <= rings; i++) {{\n"
                f"    const f = i / rings;\n"
                f"    const r = maxR * f * (0.85 + 0.15 * sin(t * speed * 2.0 - i * 0.4));\n"
                f"    stroke({fg_s}, 0.25 + 0.7 * (1.0 - f));\n"
                f"    circle(cx, cy, r * 2.0);\n"
                f"  }}\n"
                f"}}\n"
            ),
        })
        # 2. Rotating geometric grid of squares/rects
        grid_n = rng.choice([5, 6, 7, 8, 10])
        out.append({
            "kind": "sketch",
            "prompt": f"Write an Infinite Sketch `draw(t)` script rendering a {grid_n}x{grid_n} wave-rotated rectangle grid in {pname}.",
            "code": (
                f'param("cols", {grid_n}, 3, 14);\n'
                f'param("speed", {speed}, 0.1, 4.0);\n\n'
                f"function draw(t) {{\n"
                f"  background({bg_s});\n"
                f"  noStroke();\n"
                f"  const cellW = width / cols;\n"
                f"  const cellH = height / cols;\n"
                f"  for (let y = 0; y < cols; y++) {{\n"
                f"    for (let x = 0; x < cols; x++) {{\n"
                f"      const cx = (x + 0.5) * cellW;\n"
                f"      const cy = (y + 0.5) * cellH;\n"
                f"      const a = t * speed + (x + y) * 0.35;\n"
                f"      const s = 0.55 + 0.3 * sin(a);\n"
                f"      push();\n"
                f"      translate(cx, cy);\n"
                f"      rotate(a * 0.6);\n"
                f"      fill({fg_s}, 0.85);\n"
                f"      rect(-cellW * s * 0.4, -cellH * s * 0.4, cellW * s * 0.8, cellH * s * 0.8);\n"
                f"      pop();\n"
                f"    }}\n"
                f"  }}\n"
                f"}}\n"
            ),
        })
        # 3. Orbital planetary dots with HSL rainbow or fg
        out.append({
            "kind": "sketch",
            "prompt": f"Write an Infinite Sketch `draw(t)` script animating {count} orbiting glowing spheres along spiral paths.",
            "code": (
                f'param("count", {count}, 6, 60);\n'
                f'param("speed", {speed}, 0.1, 4.0);\n\n'
                f"function draw(t) {{\n"
                f"  background({bg_s});\n"
                f"  noStroke();\n"
                f"  const cx = width * 0.5;\n"
                f"  const cy = height * 0.5;\n"
                f"  const rad = Math.min(width, height) * 0.42;\n"
                f"  for (let i = 0; i < count; i++) {{\n"
                f"    const f = i / count;\n"
                f"    const ang = f * TAU * 2.0 + t * speed * (0.5 + f);\n"
                f"    const r = rad * (0.18 + 0.8 * f);\n"
                f"    fill(hsl((f + t * 0.08) % 1.0, 0.82, 0.58));\n"
                f"    circle(cx + cos(ang) * r, cy + sin(ang) * r, 10 + 18 * (1.0 - f));\n"
                f"  }}\n"
                f"}}\n"
            ),
        })
        # 4. Audio-style oscillating vertical spectrum bars
        bars = rng.choice([12, 16, 20, 24, 32])
        out.append({
            "kind": "sketch",
            "prompt": f"Write an Infinite Sketch `draw(t)` script drawing {bars} animated harmonic vertical bars in {pname}.",
            "code": (
                f'param("bars", {bars}, 6, 48);\n'
                f'param("speed", {speed}, 0.2, 4.0);\n\n'
                f"function draw(t) {{\n"
                f"  background({bg_s});\n"
                f"  noStroke();\n"
                f"  const bw = width / bars;\n"
                f"  for (let i = 0; i < bars; i++) {{\n"
                f"    const f = i / bars;\n"
                f"    const h = height * (0.15 + 0.65 * (0.5 + 0.5 * sin(t * speed * 2.4 + f * TAU * 1.5)));\n"
                f"    fill({fg_s}, 0.4 + 0.6 * f);\n"
                f"    rect(i * bw + bw * 0.15, (height - h) * 0.5, bw * 0.7, h);\n"
                f"  }}\n"
                f"}}\n"
            ),
        })
        # 5. Radial starburst lines + central disc
        rays = rng.choice([18, 24, 30, 36, 48])
        out.append({
            "kind": "sketch",
            "prompt": f"Write an Infinite Sketch `draw(t)` script drawing a rotating {rays}-ray starburst mandala in {pname}.",
            "code": (
                f'param("rays", {rays}, 8, 72);\n'
                f'param("speed", {speed}, 0.1, 3.0);\n\n'
                f"function draw(t) {{\n"
                f"  background({bg_s});\n"
                f"  const cx = width * 0.5;\n"
                f"  const cy = height * 0.5;\n"
                f"  const maxR = Math.min(width, height) * 0.44;\n"
                f"  strokeWeight(2.0);\n"
                f"  for (let i = 0; i < rays; i++) {{\n"
                f"    const a = (i / rays) * TAU + t * speed * 0.4;\n"
                f"    const r1 = maxR * 0.18;\n"
                f"    const r2 = maxR * (0.65 + 0.32 * sin(i * 3.0 + t * speed * 2.0));\n"
                f"    stroke({fg_s}, 0.8);\n"
                f"    line(cx + cos(a) * r1, cy + sin(a) * r1, cx + cos(a) * r2, cy + sin(a) * r2);\n"
                f"  }}\n"
                f"  noStroke();\n"
                f"  fill({fg_s});\n"
                f"  circle(cx, cy, maxR * 0.28);\n"
                f"}}\n"
            ),
        })
        # 6. Flowing Lissajous ribbon with ellipses
        out.append({
            "kind": "sketch",
            "prompt": f"Write an Infinite Sketch `draw(t)` script drawing an animated Lissajous harmonic ribbon with {count} nodes.",
            "code": (
                f'param("nodes", {count}, 8, 64);\n'
                f'param("speed", {speed}, 0.1, 4.0);\n\n'
                f"function draw(t) {{\n"
                f"  background({bg_s});\n"
                f"  const cx = width * 0.5;\n"
                f"  const cy = height * 0.5;\n"
                f"  const rx = width * 0.36;\n"
                f"  const ry = height * 0.36;\n"
                f"  noStroke();\n"
                f"  for (let i = 0; i < nodes; i++) {{\n"
                f"    const f = i / nodes;\n"
                f"    const ph = f * TAU + t * speed;\n"
                f"    const x = cx + sin(ph * 2.0) * rx;\n"
                f"    const y = cy + cos(ph * 3.0 + t * 0.5) * ry;\n"
                f"    fill(hsl((f * 0.7 + t * 0.05) % 1.0, 0.85, 0.56));\n"
                f"    ellipse(x, y, 22, 14);\n"
                f"  }}\n"
                f"}}\n"
            ),
        })
    return out


def gen_formula_candidates(rng: random.Random) -> List[Dict[str, str]]:
    out: List[Dict[str, str]] = []
    for idx in range(25):
        pname, c0, c1, _, _ = PALETTES[idx % len(PALETTES)]
        freq = round(rng.uniform(5.0, 18.0), 1)
        speed = round(rng.uniform(0.5, 2.5), 2)
        rad = round(rng.uniform(0.22, 0.42), 2)
        # 1. SDF glowing circle + animated ripples
        out.append({
            "kind": "formula",
            "prompt": f"Write a Formula GLSL shader rendering a glowing SDF ring at radius {rad} with ripples in {pname}.",
            "code": (
                f"float d = abs(sdCircle(p, {rad} + 0.05 * sin(t * {speed})));\n"
                f"float glow = 0.04 / (d + 0.04);\n"
                f"float rip = 0.5 + 0.5 * sin(length(p) * {freq} - t * {speed} * 2.0);\n"
                f"vec3 col = mix({c0}, {c1}, clamp(glow * 0.7 + rip * 0.35, 0.0, 1.0));\n"
                f"return vec4(col, 1.0);"
            ),
        })
        # 2. Polar spiral interference
        arms = rng.choice([3, 4, 5, 6, 8])
        out.append({
            "kind": "formula",
            "prompt": f"Write a Formula GLSL body for a {arms}-fold spinning spiral wave in {pname}.",
            "code": (
                f"float r = length(p);\n"
                f"float a = atan(p.y, p.x);\n"
                f"float w = 0.5 + 0.5 * sin(r * {freq} - t * {speed} * 2.2 + a * {float(arms)});\n"
                f"vec3 col = mix({c0}, {c1}, smoothstep(0.15, 0.85, w));\n"
                f"return vec4(col, 1.0);"
            ),
        })
        # 3. Animated sinusoidal lattice
        out.append({
            "kind": "formula",
            "prompt": f"Write a Formula GLSL shader creating a breathing interference grid at frequency {freq} in {pname}.",
            "code": (
                f"float gx = 0.5 + 0.5 * sin(p.x * {freq} + t * {speed});\n"
                f"float gy = 0.5 + 0.5 * cos(p.y * {freq} - t * {speed} * 0.8);\n"
                f"float v = smoothstep(0.15, 0.85, gx * gy);\n"
                f"vec3 col = mix({c0}, {c1}, v);\n"
                f"return vec4(col, 1.0);"
            ),
        })
        # 4. Cosine palette radial tunnel
        out.append({
            "kind": "formula",
            "prompt": f"Write a Formula GLSL radial cosine-palette wave tunnel moving at speed {speed}.",
            "code": (
                f"float r = length(p) + 0.08;\n"
                f"float ph = 0.6 / r - t * {speed} * 0.4 + uA;\n"
                f"vec3 col = 0.5 + 0.5 * cos(6.28318 * (ph + vec3(0.0, 0.33, 0.67)));\n"
                f"col *= smoothstep(0.02, 0.25, r);\n"
                f"return vec4(col, 1.0);"
            ),
        })
    return out


def main() -> int:
    rng = random.Random(2026)
    prompt_9g, code_16g, heldout_shas = load_heldout_fingerprints()

    candidates = (
        gen_field_pixel_candidates(rng)
        + gen_sketch_candidates(rng)
        + gen_formula_candidates(rng)
    )
    rng.shuffle(candidates)
    print(f"[visual_v2] Generated {len(candidates)} synthetic candidates; backtesting with Infinite...")

    # Load existing visual splits to preserve v1 verified examples + avoid duplicates
    existing_rows: List[Dict[str, Any]] = []
    seen_code_shas: Set[str] = set()
    for split_name in ("train.jsonl", "valid.jsonl", "test.jsonl"):
        p = DATA_DIR / "visual" / split_name
        if p.exists():
            for line in p.read_text(encoding="utf-8").splitlines():
                if not line.strip():
                    continue
                row = json.loads(line)
                existing_rows.append(row)
                asst = row["messages"][-1]["content"]
                seen_code_shas.add(_norm_sha(asst))

    verified_new: List[Dict[str, Any]] = []
    rejected_decontam = 0
    rejected_oracle = 0
    sys_prompt = DOMAIN_PROMPTS["visual"]

    for i, cand in enumerate(candidates):
        pr, code, kind = cand["prompt"], cand["code"], cand["kind"]
        # Strict decontamination
        p_sha = _norm_sha(pr)
        c_sha = _norm_sha(code)
        if (
            p_sha in heldout_shas
            or c_sha in heldout_shas
            or c_sha in seen_code_shas
            or (_word_ngrams(pr, 9) & prompt_9g)
            or (_word_ngrams(code, 16) & code_16g)
        ):
            rejected_decontam += 1
            continue

        rep = oracles.verify_code(
            code,
            kind=kind,
            want_render=True,
            predicates={"non_black": True, "has_detail": True},
        )
        if not (rep.get("compiled") and rep.get("oracle_ok")):
            rejected_oracle += 1
            continue

        seen_code_shas.add(c_sha)
        verified_new.append({
            "messages": [
                {"role": "system", "content": sys_prompt},
                {"role": "user", "content": pr},
                {"role": "assistant", "content": code},
            ],
            "domain": "visual",
            "prompt_domain": "visual",
            "kind": kind,
            "source": "synthetic_v2_backtested",
        })
        if (i + 1) % 50 == 0:
            print(f"  progress {i+1}/{len(candidates)}: verified_new={len(verified_new)} oracle_fail={rejected_oracle} decontam={rejected_decontam}")

    all_rows = existing_rows + verified_new
    rng.shuffle(all_rows)
    n_total = len(all_rows)
    n_val = max(20, int(n_total * 0.06))
    n_test = max(20, int(n_total * 0.06))
    train_rows = all_rows[: n_total - n_val - n_test]
    val_rows = all_rows[n_total - n_val - n_test : n_total - n_test]
    test_rows = all_rows[n_total - n_test :]

    out_dir = DATA_DIR / "visual_v2"
    out_dir.mkdir(parents=True, exist_ok=True)
    for name, subset in (("train.jsonl", train_rows), ("valid.jsonl", val_rows), ("test.jsonl", test_rows)):
        (out_dir / name).write_text(
            "\n".join(json.dumps(r, ensure_ascii=False) for r in subset) + "\n",
            encoding="utf-8",
        )

    from collections import Counter
    kind_counts = Counter(r.get("kind") for r in train_rows)
    summary = {
        "existing_rows": len(existing_rows),
        "verified_new": len(verified_new),
        "rejected_decontam": rejected_decontam,
        "rejected_oracle": rejected_oracle,
        "total": n_total,
        "train": len(train_rows),
        "valid": len(val_rows),
        "test": len(test_rows),
        "train_kinds": dict(kind_counts),
    }
    (out_dir / "summary.json").write_text(json.dumps(summary, indent=2), encoding="utf-8")
    print(json.dumps(summary, indent=2))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
