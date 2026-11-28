"""Frozen 80-task held-out benchmark (bench_v1.json) and 40-task dev suite (dev_v1.json)."""

from __future__ import annotations

import argparse
import hashlib
import json
import sys
from pathlib import Path
from typing import Any, Dict, List

THIS_DIR = Path(__file__).resolve().parent
REPO_ROOT = THIS_DIR.parents[1]
if str(THIS_DIR) not in sys.path:
    sys.path.insert(0, str(THIS_DIR))

import oracles  # noqa: E402

DATA_DIR = REPO_ROOT / "build" / "field-coder" / "data"
BENCH_PATH = DATA_DIR / "bench_v1.json"
DEV_PATH = DATA_DIR / "dev_v1.json"


def _code_task(
    tid: str,
    domain: str,
    level: str,
    kind: str,
    prompt: str,
    reference: str,
    predicates: Dict[str, Any],
    context: Any = None,
    prompt_domain: str | None = None,
) -> Dict[str, Any]:
    return {
        "id": tid,
        "domain": domain,
        "prompt_domain": prompt_domain or domain,
        "level": level,
        "task_class": "C",
        "kind": kind,
        "prompt": prompt,
        "context": context,
        "reference": reference,
        "predicates": predicates,
        "want_render": True,
    }


def _graph_task(
    tid: str,
    level: str,
    task_class: str,
    kind: str,
    prompt: str,
    reference: str,
    predicates: Dict[str, Any],
    *,
    prompt_domain: str = "graph",
    context: Any = None,
    start_patch: str | None = None,
    want_visual: bool = False,
    want_audio: bool = False,
) -> Dict[str, Any]:
    return {
        "id": tid,
        "domain": "graph",
        "prompt_domain": prompt_domain,
        "level": level,
        "task_class": task_class,
        "kind": kind,
        "prompt": prompt,
        "context": context,
        "start_patch": start_patch,
        "reference": reference,
        "predicates": predicates,
        "want_visual": want_visual,
        "want_audio": want_audio,
    }


def build_bench_tasks() -> List[Dict[str, Any]]:
    """Build the 80 frozen held-out tasks (20 per domain: sound, visual, 3d, graph)."""
    tasks: List[Dict[str, Any]] = []

    # =========================================================================
    # SOUND (20): field-synth, field-effect, field-notes, equation across L0-L4
    # =========================================================================
    tasks.extend([
        _code_task(
            "bench_sound_01", "sound", "L0", "field-synth",
            "Write a Field Synth kernel that outputs a clean sine wave driven by `freq` and `gate` at 0.35 gain.",
            "state float ph = 0\nph = (ph + freq / sr) % 1.0\nout = sin(6.283185 * ph) * gate * 0.35\n",
            {"audible": True, "must_not_contain": ["@"]},
        ),
        _code_task(
            "bench_sound_02", "sound", "L0", "field-synth",
            "Write a Field Synth kernel that generates a raw bipolar sawtooth wave from `freq` and `gate` at 0.25 amplitude.",
            "state float ph = 0\nph = (ph + freq / sr) % 1.0\nout = (ph * 2.0 - 1.0) * gate * 0.25\n",
            {"audible": True, "must_not_contain": ["@"]},
        ),
        _code_task(
            "bench_sound_03", "sound", "L0", "equation",
            "Write an Equation Synth formula for a pure sine wave in phase `x`.",
            "sin(2*pi*x)",
            {"audible": True, "must_not_contain": ["out =", "@"]},
        ),
        _code_task(
            "bench_sound_04", "sound", "L0", "field-notes",
            "Write a Field Notes kernel that triggers the root scale degree every 1/4 beat at 0.85 velocity.",
            "if (tick(1/4) > 0.5) {\n  note(deg(0), 0.85, 1/8)\n}\n",
            {"audible": True, "must_not_contain": ["@"]},
        ),
        _code_task(
            "bench_sound_05", "sound", "L1", "field-synth",
            "Write a Field Synth kernel with two slightly detuned square oscillators mixed together, params `detune` (1.006) and `gain` (0.28).",
            "param float detune = 1.006 [1.0, 1.05]\nparam float gain = 0.28 [0.0, 0.8]\nstate float p1 = 0\nstate float p2 = 0\np1 = (p1 + (freq / detune) / sr) % 1.0\np2 = (p2 + (freq * detune) / sr) % 1.0\ns1 = if(p1 < 0.5, 1.0, -1.0)\ns2 = if(p2 < 0.5, 1.0, -1.0)\nout = (s1 + s2) * 0.5 * gate * gain\n",
            {"audible": True, "must_not_contain": ["@"]},
        ),
        _code_task(
            "bench_sound_06", "sound", "L1", "field-effect",
            "Write a Field Effect soft-clip overdrive with `drive` (1..10, default 3.5) and dry/wet `mix` (0..1, default 1.0).",
            "param float drive = 3.5 [1.0, 10.0]\nparam float mix = 1.0 [0.0, 1.0]\nx = in * drive\nwet = x / (1.0 + abs(x))\nout = in * (1.0 - mix) + wet * mix\n",
            {"audible": True, "must_not_contain": ["@"]},
        ),
        _code_task(
            "bench_sound_07", "sound", "L1", "field-effect",
            "Write a Field Effect one-pole lowpass filter with `cutoff` in Hz (200..12000, default 1200) and `mix` (default 1.0).",
            "param float cutoff = 1200.0 [200.0, 12000.0]\nparam float mix = 1.0 [0.0, 1.0]\nstate float lp = 0\nf = clamp((cutoff / sr) * 3.14159, 0.001, 0.95)\nlp = lp + f * (in - lp)\nout = in * (1.0 - mix) + lp * mix\n",
            {"audible": True, "must_not_contain": ["@"]},
        ),
        _code_task(
            "bench_sound_08", "sound", "L1", "equation",
            "Write an Equation Synth formula adding fundamental plus 2nd, 3rd, and 4th harmonics scaled by `a`, `b`, and `c`.",
            "sin(2*pi*x) + a*sin(4*pi*x) + b*sin(6*pi*x) + c*sin(8*pi*x)",
            {"audible": True},
        ),
        _code_task(
            "bench_sound_09", "sound", "L2", "field-synth",
            "Write a Field Synth resonant pluck/pad with `attack` (0.01), `release` (0.001), `cutoff` (2200 Hz), and smoothed amp envelope from `gate`.",
            "param float attack = 0.01 [0.001, 0.5]\nparam float cutoff = 2200.0 [200.0, 10000.0]\nstate float ph = 0\nstate float env = 0\nstate float lp = 0\nph = (ph + freq / sr) % 1.0\ntarget = if(gate > 0.5, 1.0, 0.0)\nrate = if(target > env, clamp(1.0 / (sr * attack), 0.0002, 0.2), 0.0008)\nenv = env + (target - env) * rate\nsaw = ph * 2.0 - 1.0\nf = clamp((cutoff / sr) * 3.14159, 0.001, 0.95)\nlp = lp + f * (saw - lp)\nout = lp * env * 0.35\n",
            {"audible": True, "must_not_contain": ["@"]},
        ),
        _code_task(
            "bench_sound_10", "sound", "L2", "field-effect",
            "Write a Field Effect 2-pole cascaded lowpass filter with `cutoff` (1400 Hz), `res` (0.45), `drive` (1.4), and `mix` (1.0).",
            "param float cutoff = 1400.0 [100.0, 12000.0]\nparam float res = 0.45 [0.0, 0.92]\nparam float drive = 1.4 [1.0, 4.0]\nparam float mix = 1.0 [0.0, 1.0]\nstate float s1 = 0\nstate float s2 = 0\nf = clamp((cutoff / sr) * 2.5, 0.002, 0.65)\nu = clamp(in * drive - s2 * res * 2.2, -2.0, 2.0)\ns1 = s1 + f * (u - s1)\ns2 = s2 + f * (s1 - s2)\nout = in * (1.0 - mix) + s2 * mix\n",
            {"audible": True, "must_not_contain": ["@"]},
        ),
        _code_task(
            "bench_sound_11", "sound", "L2", "field-notes",
            "Write a Field Notes Euclidean 16th-note trigger with `hits` param (default 5, range 1..16) playing root degree.",
            "param float hits = 5 [1, 16]\nstate float step = 0\nif (tick(1/16) > 0.5) {\n  on = floor((step + 1) * hits / 16 + 0.001) - floor(step * hits / 16 + 0.001)\n  note(deg(0), 0.9 * on, 1/16)\n  step = (step + 1) % 16\n}\n",
            {"audible": True, "min_onsets": 2, "must_not_contain": ["@"]},
        ),
        _code_task(
            "bench_sound_12", "sound", "L2", "equation",
            "Write an Equation Synth phase-distortion FM formula using `a` as modulation index and `b` as harmonic multiplier.",
            "sin(2*pi*x + a*sin(2*pi*(1+b*4)*x))",
            {"audible": True},
        ),
        _code_task(
            "bench_sound_13", "sound", "L3", "field-synth",
            "Write a Field Synth with LFO vibrato (`vibRate` 5 Hz, `vibDepth` 0.02) modulating `freq`, triangle oscillator, and `gate` amp.",
            "param float vibRate = 5.0 [0.5, 15.0]\nparam float vibDepth = 0.02 [0.0, 0.1]\nstate float ph = 0\nstate float lfo = 0\nlfo = (lfo + vibRate / sr) % 1.0\nfNow = freq * (1.0 + sin(6.283185 * lfo) * vibDepth)\nph = (ph + fNow / sr) % 1.0\ntri = 1.0 - 4.0 * abs(ph - 0.5)\nout = tri * gate * 0.35\n",
            {"audible": True, "must_not_contain": ["@"]},
        ),
        _code_task(
            "bench_sound_14", "sound", "L3", "field-effect",
            "Write a Field Effect tempo/Hz tremolo with `rate` (6 Hz), `depth` (0.7), and dry/wet `mix` (1.0).",
            "param float rate = 6.0 [0.2, 20.0]\nparam float depth = 0.7 [0.0, 1.0]\nparam float mix = 1.0 [0.0, 1.0]\nstate float ph = 0\nph = (ph + rate / sr) % 1.0\nmodAmp = 1.0 - depth * (0.5 + 0.5 * sin(6.283185 * ph))\nwet = in * modAmp\nout = in * (1.0 - mix) + wet * mix\n",
            {"audible": True, "must_not_contain": ["@"]},
        ),
        _code_task(
            "bench_sound_15", "sound", "L3", "field-notes",
            "Write a Field Notes ascending/descending 4-step arpeggio on 1/8 ticks cycling scale degrees 0, 2, 4, 6.",
            "state float step = 0\nif (tick(1/8) > 0.5) {\n  idx = step % 6\n  d = if(idx < 4, idx * 2, (6 - idx) * 2)\n  note(deg(d), 0.85, 1/8)\n  step = (step + 1) % 6\n}\n",
            {"audible": True, "min_onsets": 3, "must_not_contain": ["@"]},
        ),
        _code_task(
            "bench_sound_16", "sound", "L3", "equation",
            "Write an Equation Synth exponential chirp formula decaying by `a` while sweeping frequency with `b`.",
            "exp(-a*4*x) * sin(2*pi*(1+b*6)*x)",
            {"audible": True},
        ),
        _code_task(
            "bench_sound_17", "sound", "L4", "field-synth",
            "Write a Field Synth sub-bass + octave blend that exposes a frame-rate RMS output pin `bass` (`reduce.rms(out, 20, 200)` or `reduce.rms(sig, 20, 200)`).",
            "param float sub = 0.6 [0.0, 1.0]\nparam float drive = 1.6 [1.0, 4.0]\nstate float p1 = 0\nstate float p2 = 0\np1 = (p1 + freq / sr) % 1.0\np2 = (p2 + (freq * 0.5) / sr) % 1.0\nraw = (sin(6.283185 * p1) * (1.0 - sub * 0.4) + sin(6.283185 * p2) * sub) * drive\nsig = (raw / (1.0 + abs(raw))) * gate * 0.35\noutput frame float bass = reduce.rms(in, 20, 200)\nout = sig\n",
            {"audible": True, "must_not_contain": ["@"]},
        ),
        _code_task(
            "bench_sound_18", "sound", "L4", "field-effect",
            "Write a Field Effect envelope-following auto-filter that tracks input amplitude into a 1-pole lowpass cutoff.",
            "param float baseHz = 500.0 [100.0, 4000.0]\nparam float sens = 5000.0 [0.0, 12000.0]\nparam float mix = 1.0 [0.0, 1.0]\nstate float env = 0\nstate float lp = 0\na = abs(in)\neRate = if(a > env, 0.01, 0.0005)\nenv = env + (a - env) * eRate\nf = clamp(((baseHz + env * sens) / sr) * 3.14159, 0.002, 0.9)\nlp = lp + f * (in - lp)\nout = in * (1.0 - mix) + lp * mix\n",
            {"audible": True, "must_not_contain": ["@"]},
        ),
        _code_task(
            "bench_sound_19", "sound", "L4", "field-notes",
            "Write a Field Notes accented 16th-note groove with beat-1 accent, octave bass hit on step 0, and melodic degrees on other steps.",
            "state float step = 0\nif (tick(1/16) > 0.5) {\n  isDown = step % 4 < 0.5\n  p = if(step < 0.5, deg(0) - 12, deg((step * 2) % 7))\n  vel = if(isDown, 0.95, 0.65)\n  note(p, vel, 1/16)\n  step = (step + 1) % 16\n}\n",
            {"audible": True, "min_onsets": 3, "must_not_contain": ["@"]},
        ),
        _code_task(
            "bench_sound_20", "sound", "L4", "equation",
            "Write an Equation Synth soft-saturating wavefolder using `a` for drive and `b` for harmonic fold blend.",
            "sin(2*pi*x + a*3*sin(2*pi*x)) * (1 - b*0.3) + b*0.3*sin(6*pi*x)",
            {"audible": True},
        ),
    ])

    # =========================================================================
    # VISUAL (20): field-pixel, sketch, formula across L0-L4
    # =========================================================================
    tasks.extend([
        _code_task(
            "bench_visual_01", "visual", "L0", "field-pixel",
            "Write a Field Pixel kernel that fills the frame with a smooth warm coral-to-amber vertical gradient.",
            "col = mix(vec3(0.95, 0.35, 0.25), vec3(0.98, 0.78, 0.25), uv.y)\n",
            {"non_black": True, "has_detail": True, "must_not_contain": ["@"]},
        ),
        _code_task(
            "bench_visual_02", "visual", "L0", "field-pixel",
            "Write a Field Pixel kernel drawing an aspect-correct white circle of radius 0.3 on a dark navy background.",
            "p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5)\nd = length(p) - 0.3\nm = smoothstep(0.008, -0.008, d)\ncol = mix(vec3(0.04, 0.06, 0.14), vec3(0.95, 0.97, 1.0), m)\n",
            {"non_black": True, "has_detail": True, "must_not_contain": ["@"]},
        ),
        _code_task(
            "bench_visual_03", "visual", "L0", "sketch",
            "Write a Sketch `draw(t)` that clears to dark charcoal and draws a centered cyan circle.",
            'function draw(t) {\n  background(0.06, 0.07, 0.09);\n  noStroke();\n  fill(0.2, 0.85, 0.95);\n  circle(width / 2, height / 2, min(width, height) * 0.45);\n}\n',
            {"non_black": True, "has_detail": True},
        ),
        _code_task(
            "bench_visual_04", "visual", "L0", "formula",
            "Write a Formula GLSL body that draws a soft-edged circle of radius 0.35 using `sdCircle(p, r)`.",
            "float d = sdCircle(p, 0.35);\nfloat m = smoothstep(0.015, -0.015, d);\nvec3 col = mix(vec3(0.04, 0.05, 0.08), vec3(1.0, 0.55, 0.25), m);\nreturn vec4(col, 1.0);\n",
            {"non_black": True, "has_detail": True},
        ),
        _code_task(
            "bench_visual_05", "visual", "L1", "field-pixel",
            "Write a Field Pixel kernel drawing an aspect-correct glowing cyan ring at radius 0.32 with `thickness` param.",
            "param float thickness = 0.025 [0.005, 0.1]\np = vec2((uv.x - 0.5) * aspect, uv.y - 0.5)\nd = abs(length(p) - 0.32)\nglow = clamp(thickness / (d + thickness * 0.4), 0.0, 1.0)\ncol = vec3(0.1 * glow, 0.85 * glow, 1.0 * glow)\n",
            {"non_black": True, "has_detail": True, "must_not_contain": ["@"]},
        ),
        _code_task(
            "bench_visual_06", "visual", "L1", "field-pixel",
            "Write a Field Pixel kernel drawing a crisp diagonal 2-tone color split with a smooth 45-degree border.",
            "s = smoothstep(-0.02, 0.02, (uv.x - 0.5) + (uv.y - 0.5))\ncol = mix(vec3(0.12, 0.18, 0.45), vec3(0.95, 0.48, 0.22), s)\n",
            {"non_black": True, "has_detail": True, "must_not_contain": ["@"]},
        ),
        _code_task(
            "bench_visual_07", "visual", "L1", "formula",
            "Write a Formula GLSL body for a 6-petal rose SDF modulated by `uA` and `uB`.",
            "float a = atan(p.y, p.x);\nfloat r = 0.25 + 0.14 * cos(6.0 * a + t * (0.5 + uA));\nfloat d = length(p) - r;\nfloat m = smoothstep(0.01, -0.01, d);\nvec3 col = mix(vec3(0.05, 0.04, 0.09), vec3(0.95, 0.35 + 0.4 * uB, 0.65), m);\nreturn vec4(col, 1.0);\n",
            {"non_black": True, "has_detail": True, "motion_changes": True},
        ),
        _code_task(
            "bench_visual_08", "visual", "L1", "sketch",
            "Write a Sketch `draw(t)` drawing a 5x5 grid of colored squares with `size` param.",
            'param("size", 0.72, 0.2, 0.95);\nfunction draw(t) {\n  background(0.05);\n  noStroke();\n  const n = 5;\n  const cell = min(width, height) / n;\n  for (let i = 0; i < n; i++) {\n    for (let j = 0; j < n; j++) {\n      fill(hsl((i + j) / (2 * n), 0.7, 0.58));\n      const w = cell * size;\n      rect((i + 0.5) * cell - w * 0.5, (j + 0.5) * cell - w * 0.5, w, w);\n    }\n  }\n}\n',
            {"non_black": True, "has_detail": True},
        ),
        _code_task(
            "bench_visual_09", "visual", "L2", "field-pixel",
            "Write a Field Pixel kernel drawing 8 aspect-correct concentric rings with crisp antialiased spacing.",
            "param float rings = 8.0 [2.0, 24.0]\np = vec2((uv.x - 0.5) * aspect, uv.y - 0.5)\nr = length(p)\nw = 0.5 + 0.5 * cos(r * rings * 12.56637)\ncol = mix(vec3(0.05, 0.06, 0.1), vec3(0.92, 0.86, 0.35), smoothstep(0.45, 0.55, w))\n",
            {"non_black": True, "has_detail": True, "must_not_contain": ["@"]},
        ),
        _code_task(
            "bench_visual_10", "visual", "L2", "field-pixel",
            "Write a Field Pixel kernel creating an 8x8 aspect-correct checkerboard pattern in teal and cream.",
            "param float cells = 8.0 [2.0, 24.0]\np = vec2(uv.x * aspect, uv.y) * cells\nc = abs(floor(p.x) % 2.0 - floor(p.y) % 2.0)\ncol = mix(vec3(0.08, 0.32, 0.36), vec3(0.95, 0.91, 0.82), c)\n",
            {"non_black": True, "has_detail": True, "must_not_contain": ["@"]},
        ),
        _code_task(
            "bench_visual_11", "visual", "L2", "sketch",
            "Write a Sketch `draw(t)` drawing `count` (default 8) concentric stroked rings centered on the canvas.",
            'param("count", 8, 2, 20);\nfunction draw(t) {\n  background(0.04, 0.04, 0.07);\n  noFill();\n  strokeWeight(3);\n  const maxD = min(width, height) * 0.85;\n  for (let i = 1; i <= count; i++) {\n    stroke(hsl(0.55 + 0.3 * (i / count), 0.75, 0.6));\n    circle(width / 2, height / 2, maxD * (i / count));\n  }\n}\n',
            {"non_black": True, "has_detail": True},
        ),
        _code_task(
            "bench_visual_12", "visual", "L2", "formula",
            "Write a Formula GLSL body for a 5-point superformula star outline with glowing edge.",
            "float a = atan(p.y, p.x);\nfloat r = pow(pow(abs(cos(2.5 * a)), 1.5) + pow(abs(sin(2.5 * a)), 1.5), -0.4) * (0.28 + 0.1 * uA);\nfloat d = abs(length(p) - r);\nfloat g = clamp(0.015 / (d + 0.005), 0.0, 1.0);\nvec3 col = mix(vec3(0.03, 0.03, 0.06), vec3(1.0, 0.45, 0.25), g);\nreturn vec4(col, 1.0);\n",
            {"non_black": True, "has_detail": True},
        ),
        _code_task(
            "bench_visual_13", "visual", "L3", "field-pixel",
            "Write a Field Pixel kernel drawing a rotating 12-spoke polar sunburst centered on screen.",
            "param float spokes = 12.0 [4.0, 32.0]\nparam float speed = 1.0 [0.0, 4.0]\np = vec2((uv.x - 0.5) * aspect, uv.y - 0.5)\na = atan2(p.y, p.x) + t * speed\nr = length(p)\nbeam = smoothstep(0.2, 0.8, 0.5 + 0.5 * sin(a * spokes))\nfade = smoothstep(0.6, 0.05, r)\ncol = mix(vec3(0.05, 0.03, 0.1), vec3(1.0, 0.65, 0.15), beam * fade)\n",
            {"non_black": True, "has_detail": True, "motion_changes": True, "must_not_contain": ["@"]},
        ),
        _code_task(
            "bench_visual_14", "visual", "L3", "sketch",
            "Write a Sketch `draw(t)` animating 10 orbiting colored circles in a rotating ring.",
            'param("count", 10, 3, 24);\nfunction draw(t) {\n  background(0.04, 0.05, 0.08);\n  translate(width / 2, height / 2);\n  noStroke();\n  const R = min(width, height) * 0.32;\n  for (let i = 0; i < count; i++) {\n    const a = TAU * i / count + t * 0.8;\n    fill(hsl(i / count, 0.75, 0.6));\n    circle(cos(a) * R, sin(a) * R, min(width, height) * 0.09);\n  }\n}\n',
            {"non_black": True, "has_detail": True, "motion_changes": True},
        ),
        _code_task(
            "bench_visual_15", "visual", "L3", "field-pixel",
            "Write a Field Pixel kernel generating two pulsing radial interference waves that animate over time `t`.",
            "p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5)\nd1 = length(p - vec2(0.22 * cos(t), 0.15 * sin(t)))\nd2 = length(p + vec2(0.22 * cos(t * 0.8), 0.15 * sin(t * 1.2)))\nw = 0.5 + 0.25 * sin(d1 * 28.0 - t * 3.0) + 0.25 * sin(d2 * 28.0 - t * 3.0)\ncol = vec3(w * 0.3, w * 0.85, 1.0 - w * 0.4)\n",
            {"non_black": True, "has_detail": True, "motion_changes": True, "must_not_contain": ["@"]},
        ),
        _code_task(
            "bench_visual_16", "visual", "L3", "formula",
            "Write a Formula GLSL body creating two smoothly merging animated metaballs.",
            "vec2 b1 = vec2(0.22 * cos(t * 1.4), 0.18 * sin(t));\nvec2 b2 = vec2(-0.22 * cos(t * 1.1), -0.18 * sin(t * 1.3));\nfloat f = 0.015 / (dot(p - b1, p - b1) + 0.002) + 0.015 / (dot(p - b2, p - b2) + 0.002);\nfloat m = smoothstep(0.95, 1.1, f);\nvec3 col = mix(vec3(0.04, 0.05, 0.09), vec3(0.95, 0.4, 0.7), m);\nreturn vec4(col, 1.0);\n",
            {"non_black": True, "has_detail": True, "motion_changes": True},
        ),
        _code_task(
            "bench_visual_17", "visual", "L4", "field-pixel",
            "Write a Field Pixel kernel with CRT scanlines, phosphor RGB subpixel stripes, and animated plasma underneath.",
            "p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5)\nw = 0.5 + 0.5 * sin(p.x * 12.0 + t * 2.0) * cos(p.y * 12.0 - t * 1.5)\nscan = 0.72 + 0.28 * sin(uv.y * res.y * 3.14159)\nsub = vec3(0.8 + 0.2 * sin(uv.x * res.x * 2.0), 0.8 + 0.2 * sin(uv.x * res.x * 2.0 + 2.094), 0.8 + 0.2 * sin(uv.x * res.x * 2.0 + 4.188))\ncol = vec3(w * 0.9, 0.45 * w + 0.2, 1.0 - w * 0.6) * scan * sub\n",
            {"non_black": True, "has_detail": True, "motion_changes": True, "must_not_contain": ["@"]},
        ),
        _code_task(
            "bench_visual_18", "visual", "L4", "field-pixel",
            "Write a Field Pixel kernel producing a ditherpunk quantized radial glow using a 4x4 Bayer-like threshold.",
            "p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5)\nlum = clamp(1.0 - length(p) * 1.6 + 0.15 * sin(t * 2.0), 0.0, 1.0)\npx = floor(uv.x * res.x) % 4.0\npy = floor(uv.y * res.y) % 4.0\nthr = ((px * 3.0 + py * 5.0) % 16.0) / 16.0\nbit = step(thr, lum)\ncol = mix(vec3(0.06, 0.05, 0.09), vec3(0.95, 0.86, 0.68), bit)\n",
            {"non_black": True, "has_detail": True, "motion_changes": True, "must_not_contain": ["@"]},
        ),
        _code_task(
            "bench_visual_19", "visual", "L4", "sketch",
            "Write a Sketch `draw(t)` rendering a Risograph halftone dot wave in coral and cobalt on cream paper.",
            'function draw(t) {\n  background(0.95, 0.92, 0.85);\n  noStroke();\n  const n = 14;\n  const step = min(width, height) / n;\n  for (let i = 0; i < n; i++) {\n    for (let j = 0; j < n; j++) {\n      const w = 0.5 + 0.5 * sin(i * 0.5 + j * 0.4 - t * 2.0);\n      fill(i % 2 === 0 ? 0.92 : 0.12, i % 2 === 0 ? 0.3 : 0.35, i % 2 === 0 ? 0.25 : 0.72);\n      circle((i + 0.5) * step, (j + 0.5) * step, step * (0.2 + 0.6 * w));\n    }\n  }\n}\n',
            {"non_black": True, "has_detail": True, "motion_changes": True},
        ),
        _code_task(
            "bench_visual_20", "visual", "L4", "formula",
            "Write a Formula GLSL body for an 8-fold kaleidoscopic polar mandala animated by `t`.",
            "float r = length(p);\nfloat a = atan(p.y, p.x);\nfloat ka = abs(mod(a + t * 0.25, 0.785398) - 0.392699);\nvec2 kp = vec2(cos(ka), sin(ka)) * r;\nfloat ring = abs(sin(kp.x * 16.0 + kp.y * 12.0 - t * 2.0));\nvec3 col = mix(vec3(0.05, 0.04, 0.12), vec3(0.25, 0.9, 0.85), smoothstep(0.65, 0.1, ring)) * smoothstep(0.65, 0.1, r);\nreturn vec4(col, 1.0);\n",
            {"non_black": True, "has_detail": True, "motion_changes": True},
        ),
    ])

    # =========================================================================
    # 3D (20): field-primitive, field-modifier, sketch3d across L0-L4
    # =========================================================================
    tasks.extend([
        _code_task(
            "bench_3d_01", "3d", "L0", "field-primitive",
            "Write a Field Primitive kernel generating a 2x2 horizontal plane in XZ from `uv` with upward normal and teal color.",
            "x = (uv.x - 0.5) * 2.0\nz = (uv.y - 0.5) * 2.0\nP = vec3(x, 0.0, z)\nN = vec3(0.0, 1.0, 0.0)\nCd = vec3(0.2, 0.75, 0.85)\n",
            {"non_black": True, "has_detail": True, "must_not_contain": ["@"]},
        ),
        _code_task(
            "bench_3d_02", "3d", "L0", "sketch3d",
            "Write a Sketch 3D `draw(t)` that draws a centered warm-orange box of size 1.0.",
            "function draw(t) {\n  fill(0.95, 0.5, 0.2);\n  box(1.0, 1.0, 1.0);\n}\n",
            {"non_black": True, "has_detail": True, "must_not_contain": ["THREE"]},
        ),
        _code_task(
            "bench_3d_03", "3d", "L0", "sketch3d",
            "Write a Sketch 3D `draw(t)` that draws a cyan sphere of radius 0.85 with 24 segments.",
            "function draw(t) {\n  fill(0.2, 0.8, 0.95);\n  sphere(0.85, 24);\n}\n",
            {"non_black": True, "has_detail": True, "must_not_contain": ["THREE"]},
        ),
        _code_task(
            "bench_3d_04", "3d", "L0", "field-modifier",
            "Write a Field Modifier kernel that offsets `P.y` with a sine wave along `P.x`.",
            "P.y += sin(P.x * 4.0) * 0.2\n",
            {"non_black": True, "has_detail": True, "must_not_contain": ["@"]},
        ),
        _code_task(
            "bench_3d_05", "3d", "L1", "field-primitive",
            "Write a Field Primitive kernel generating a parametric sphere of radius 0.9 with outward `N` and normal-mapped `Cd`.",
            "param float radius = 0.9 [0.2, 3.0]\nphi = uv.x * 6.2831853\ntheta = (uv.y - 0.5) * 3.14159265\nP = vec3(cos(theta) * cos(phi), sin(theta), cos(theta) * sin(phi)) * radius\nN = normalize(P)\nCd = N * 0.5 + 0.5\n",
            {"non_black": True, "has_detail": True, "must_not_contain": ["@"]},
        ),
        _code_task(
            "bench_3d_06", "3d", "L1", "sketch3d",
            "Write a Sketch 3D `draw(t)` drawing a gold torus (`R=0.8`, `r=0.25`) tilted 35 degrees.",
            "function draw(t) {\n  push();\n  rotateX(0.61);\n  fill(0.95, 0.78, 0.25);\n  torus(0.8, 0.25, 28, 16);\n  pop();\n}\n",
            {"non_black": True, "has_detail": True, "must_not_contain": ["THREE"]},
        ),
        _code_task(
            "bench_3d_07", "3d", "L1", "field-modifier",
            "Write a Field Modifier kernel that twists geometry around the Y axis by `twist` (default 2.5).",
            "param float twist = 2.5 [0.0, 8.0]\na = P.y * twist\npx = P.x\npz = P.z\nP.x = px * cos(a) - pz * sin(a)\nP.z = px * sin(a) + pz * cos(a)\nCd = vec3(0.4 + 0.4 * sin(a), 0.7, 0.95)\n",
            {"non_black": True, "has_detail": True, "must_not_contain": ["@"]},
        ),
        _code_task(
            "bench_3d_08", "3d", "L1", "field-modifier",
            "Write a Field Modifier kernel coloring vertices with a warm-to-cool vertical height ramp on `Cd`.",
            "h = clamp(P.y * 0.5 + 0.5, 0.0, 1.0)\nCd = mix(vec3(0.15, 0.3, 0.9), vec3(0.98, 0.45, 0.2), h)\n",
            {"non_black": True, "has_detail": True, "must_not_contain": ["@"]},
        ),
        _code_task(
            "bench_3d_09", "3d", "L2", "field-primitive",
            "Write a Field Primitive kernel building a parametric torus (`R=0.9`, `r=0.32`) with exact surface normals `N`.",
            "param float R = 0.9 [0.3, 3.0]\nparam float r = 0.32 [0.05, 1.0]\nu = uv.x * 6.2831853\nv = uv.y * 6.2831853\ncx = cos(u)\nsx = sin(u)\nring = R + r * cos(v)\nP = vec3(ring * cx, r * sin(v), ring * sx)\nN = normalize(vec3(cos(v) * cx, sin(v), cos(v) * sx))\nCd = vec3(0.3 + 0.6 * cos(u) * 0.5 + 0.3, 0.5 + 0.4 * sin(v), 0.85)\n",
            {"non_black": True, "has_detail": True, "must_not_contain": ["@"]},
        ),
        _code_task(
            "bench_3d_10", "3d", "L2", "sketch3d",
            "Write a Sketch 3D `draw(t)` placing 12 rainbow-colored cubes evenly around a ring of radius 1.1.",
            'param("count", 12, 3, 36);\nfunction draw(t) {\n  for (let i = 0; i < count; i++) {\n    push();\n    rotateY(TAU * i / count);\n    translate(1.1, 0, 0);\n    fill(hsl(i / count, 0.7, 0.6));\n    box(0.28, 0.28, 0.28);\n    pop();\n  }\n}\n',
            {"non_black": True, "has_detail": True, "must_not_contain": ["THREE"]},
        ),
        _code_task(
            "bench_3d_11", "3d", "L2", "field-modifier",
            "Write a Field Modifier kernel applying an animated radial ripple in XZ (`freq=7`, `amp=0.25`, `speed=3`) and publishing `sin(t * speed)`.",
            "param float freq = 7.0 [1.0, 20.0]\nparam float amp = 0.25 [0.0, 1.5]\nparam float speed = 3.0 [0.0, 8.0]\nd = length(vec2(P.x, P.z))\nP.y += sin(d * freq - t * speed) * amp / (1.0 + d)\nCd = vec3(0.35 + 0.5 * sin(d * freq - t * speed), 0.65, 0.95)\npublish = sin(t * speed)\n",
            {"non_black": True, "has_detail": True, "motion_changes": True, "must_not_contain": ["@"]},
        ),
        _code_task(
            "bench_3d_12", "3d", "L2", "sketch3d",
            "Write a Sketch 3D `draw(t)` building a 3x3 architectural array of stepped cylindrical columns.",
            "function draw(t) {\n  for (let i = -1; i <= 1; i++) {\n    for (let j = -1; j <= 1; j++) {\n      const h = 0.5 + 0.35 * (2 - abs(i) - abs(j));\n      push();\n      translate(i * 0.7, h * 0.5 - 0.6, j * 0.7);\n      fill(hsl(0.55 + 0.08 * (i + j), 0.5, 0.55));\n      cylinder(0.18, h, 16);\n      pop();\n    }\n  }\n}\n",
            {"non_black": True, "has_detail": True, "must_not_contain": ["THREE"]},
        ),
        _code_task(
            "bench_3d_13", "3d", "L3", "field-primitive",
            "Write a Field Primitive kernel for an animated ripple wave terrain with analytic slope normals `N`.",
            "param float size = 2.4 [0.5, 6.0]\nparam float height = 0.35 [0.0, 1.5]\nparam float freq = 3.5 [0.5, 10.0]\nx = (uv.x - 0.5) * size\nz = (uv.y - 0.5) * size\nd = sqrt(x * x + z * z)\ny = sin(d * freq - t * 2.5) * height * exp(-d * 0.35)\nP = vec3(x, y, z)\nsl = cos(d * freq - t * 2.5) * freq * height * exp(-d * 0.35)\nnx = if(d > 0.001, -(x / d) * sl, 0.0)\nnz = if(d > 0.001, -(z / d) * sl, 0.0)\nN = normalize(vec3(nx, 1.0, nz))\nCd = vec3(0.2 + 0.4 * (y + 0.5), 0.65, 0.9)\n",
            {"non_black": True, "has_detail": True, "motion_changes": True, "must_not_contain": ["@"]},
        ),
        _code_task(
            "bench_3d_14", "3d", "L3", "sketch3d",
            "Write a Sketch 3D `draw(t)` animating a rising 3-turn helix of 36 spheres spinning over `t`.",
            "function draw(t) {\n  const n = 36;\n  for (let i = 0; i < n; i++) {\n    const u = i / n;\n    const a = u * TAU * 3 + t * 1.5;\n    push();\n    translate(cos(a) * 0.85, (u - 0.5) * 2.0, sin(a) * 0.85);\n    fill(hsl(u + t * 0.1, 0.75, 0.6));\n    sphere(0.11, 10);\n    pop();\n  }\n}\n",
            {"non_black": True, "has_detail": True, "motion_changes": True, "must_not_contain": ["THREE"]},
        ),
        _code_task(
            "bench_3d_15", "3d", "L3", "field-modifier",
            "Write a Field Modifier kernel pulsing vertices along their normal `N` over time `t` and coloring peaks gold.",
            "param float amp = 0.25 [0.0, 1.0]\nparam float speed = 3.0 [0.0, 10.0]\nw = 0.5 + 0.5 * sin(P.y * 4.0 + t * speed)\nP += N * (w * amp)\nCd = mix(vec3(0.2, 0.35, 0.85), vec3(1.0, 0.78, 0.25), w)\npublish = sin(t * speed)\n",
            {"non_black": True, "has_detail": True, "motion_changes": True, "must_not_contain": ["@"]},
        ),
        _code_task(
            "bench_3d_16", "3d", "L3", "sketch3d",
            "Write a Sketch 3D `draw(t)` drawing a rotating (2,3) torus knot built from connected `tube()` segments.",
            "function draw(t) {\n  const segs = 96;\n  function pt(u) {\n    const r = 0.65 + 0.25 * cos(3 * u);\n    return [r * cos(2 * u + t * 0.8), 0.28 * sin(3 * u), r * sin(2 * u + t * 0.8)];\n  }\n  let a = pt(0);\n  for (let i = 1; i <= segs; i++) {\n    const b = pt(TAU * i / segs);\n    fill(hsl(i / segs, 0.75, 0.6));\n    tube(a[0], a[1], a[2], b[0], b[1], b[2], 0.08, 8);\n    a = b;\n  }\n}\n",
            {"non_black": True, "has_detail": True, "motion_changes": True, "must_not_contain": ["THREE"]},
        ),
        _code_task(
            "bench_3d_17", "3d", "L4", "field-primitive",
            "Write a Field Primitive kernel creating a twisted Mobius-like ribbon in 3D from `uv`.",
            "u = uv.x * 6.2831853\nv = (uv.y - 0.5) * 0.7\nhalf = u * 0.5\nR = 1.0 + v * cos(half)\nP = vec3(R * cos(u), v * sin(half), R * sin(u))\nN = normalize(vec3(cos(u) * sin(half), cos(half), sin(u) * sin(half)))\nCd = vec3(0.5 + 0.5 * cos(u), 0.6, 0.5 + 0.5 * sin(u))\n",
            {"non_black": True, "has_detail": True, "must_not_contain": ["@"]},
        ),
        _code_task(
            "bench_3d_18", "3d", "L4", "sketch3d",
            "Write a Sketch 3D `draw(t)` generating a 5x5 noise-modulated cityscape of towers that breathe gently with `t`.",
            "function draw(t) {\n  const n = 5;\n  for (let i = 0; i < n; i++) {\n    for (let j = 0; j < n; j++) {\n      const x = (i - 2) * 0.48, z = (j - 2) * 0.48;\n      const h = 0.25 + 1.3 * noise(i * 0.45, j * 0.45, t * 0.6);\n      push();\n      translate(x, h * 0.5 - 0.6, z);\n      fill(hsl(0.58 - 0.25 * h, 0.65, 0.45 + 0.2 * h));\n      box(0.34, h, 0.34);\n      pop();\n    }\n  }\n}\n",
            {"non_black": True, "has_detail": True, "motion_changes": True, "must_not_contain": ["THREE"]},
        ),
        _code_task(
            "bench_3d_19", "3d", "L4", "sketch3d",
            "Write a Sketch 3D `draw(t)` building an animated double-helix DNA ladder using spheres and `tube()` rungs.",
            "function draw(t) {\n  const n = 18;\n  for (let i = 0; i < n; i++) {\n    const u = i / n;\n    const a = u * TAU * 2.0 + t;\n    const y = (u - 0.5) * 2.2;\n    const x1 = cos(a) * 0.6, z1 = sin(a) * 0.6;\n    const x2 = -x1, z2 = -z1;\n    fill(0.25, 0.8, 0.95); push(); translate(x1, y, z1); sphere(0.09, 10); pop();\n    fill(0.95, 0.4, 0.35); push(); translate(x2, y, z2); sphere(0.09, 10); pop();\n    fill(0.85, 0.85, 0.9); tube(x1, y, z1, x2, y, z2, 0.035, 6);\n  }\n}\n",
            {"non_black": True, "has_detail": True, "motion_changes": True, "must_not_contain": ["THREE"]},
        ),
        _code_task(
            "bench_3d_20", "3d", "L4", "field-modifier",
            "Write a Field Modifier kernel combining time-animated Y-axis twist and X-axis sinusoidal pinch with height-mapped color.",
            "param float twist = 2.0 [0.0, 6.0]\na = P.y * twist * sin(t * 1.5)\npx = P.x\npz = P.z\nP.x = px * cos(a) - pz * sin(a)\nP.z = px * sin(a) + pz * cos(a)\nP.x *= 1.0 + 0.35 * sin(P.y * 3.0 + t * 2.0)\nCd = vec3(0.5 + 0.5 * sin(a), 0.5 + 0.5 * cos(P.y * 2.0), 0.9)\n",
            {"non_black": True, "has_detail": True, "motion_changes": True, "must_not_contain": ["@"]},
        ),
    ])

    # =========================================================================
    # GRAPH (20): .inf patches (6), propose JSON (5), Class D fix (5), Class E iterate (4)
    # =========================================================================
    base_shape_patch = (
        "infinite-patch 1\n"
        "node 1 Source Shape\n  id shape\n  f sizeX 0.4\n  i shapeType Star\nend\n"
        "node 2 Utility Output\n  id out\nend\n"
        "cable out 0 shape\n"
    )
    base_cube_3d_patch = (
        "infinite-patch 1\n"
        "node 1 3D Cube\n  id cube\nend\n"
        "node 2 3D Camera\n  id cam\n  f distance 3.2\nend\n"
        "node 3 3D Light\n  id sun\nend\n"
        "node 4 3D Render 3D\n  id view\n  f width 256\n  f height 256\nend\n"
        "node 5 Utility Output\n  id out\nend\n"
        "geo view 0 cube\ngeo view camera cam\ngeo view light_1 sun\ncable out 0 view\n"
    )
    base_osc_audio_patch = (
        "infinite-patch 1\n"
        "node 1 Notes Chorder\n  id notes\n  f rateBeats 0.5\nend\n"
        "node 2 Synths Oscillator\n  id osc\n  f volume 0.7\nend\n"
        "node 3 Utility Audio Out\n  id spk\nend\n"
        "note osc 0 notes\naud spk 0 osc\n"
    )

    tasks.extend([
        _graph_task(
            "bench_graph_01", "L0", "B", "inf",
            "Write a minimal valid `.inf` patch with a `Source Shape` (Hexagon, sizeX 0.45, warm coral fill) wired into `Utility Output`.",
            "infinite-patch 1\nnode 1 Source Shape\n  id shape\n  i shapeType Hexagon\n  f sizeX 0.45\n  c fillColor 0.95 0.42 0.3\nend\nnode 2 Utility Output\n  id out\nend\ncable out 0 shape\n",
            {"non_black": True, "has_detail": True, "has_nodes": ["Shape", "Output"], "has_wires": 1},
            want_visual=True,
        ),
        _graph_task(
            "bench_graph_02", "L1", "B", "inf",
            "Write an `.inf` audio patch wiring `Notes Chorder` -> `Synths Field Synth` (sine oscillator) -> `Utility Audio Out`.",
            "infinite-patch 1\nnode 1 Notes Chorder\n  id notes\n  f rateBeats 0.5\nend\nnode 2 Synths Field Synth\n  id synth\n  s code state float ph = 0\\nph = (ph + freq / sr) % 1.0\\nout = sin(6.283185 * ph) * gate * 0.35\nend\nnode 3 Utility Audio Out\n  id spk\nend\nnote synth 0 notes\naud spk 0 synth\n",
            {"audible": True, "has_nodes": ["Chorder", "Field Synth", "Audio Out"], "has_wires": 2},
            want_audio=True,
        ),
        _graph_task(
            "bench_graph_03", "L2", "B", "inf",
            "Write an `.inf` visual chain: `Source Shape` (Star) -> `Effects bloom` -> `Utility Output`.",
            "infinite-patch 1\nnode 1 Source Shape\n  id shape\n  i shapeType Star\n  f sizeX 0.42\n  c fillColor 0.95 0.75 0.25\nend\nnode 2 Effects bloom\n  id glow\n  f uThreshold 0.35\n  f uIntensity 1.6\nend\nnode 3 Utility Output\n  id out\nend\ncable glow 0 shape\ncable out 0 glow\n",
            {"non_black": True, "has_detail": True, "has_nodes": ["Shape", "bloom", "Output"], "has_wires": 2},
            want_visual=True,
        ),
        _graph_task(
            "bench_graph_04", "L2", "B", "inf",
            "Write an `.inf` 3D patch with `3D Torus Knot`, `3D Camera`, `3D Light`, `3D Render 3D`, and `Utility Output`.",
            "infinite-patch 1\nnode 1 3D Torus Knot\n  id knot\n  c color 0.35 0.75 0.95\nend\nnode 2 3D Camera\n  id cam\n  f distance 3.2\nend\nnode 3 3D Light\n  id sun\nend\nnode 4 3D Render 3D\n  id view\n  f width 256\n  f height 256\nend\nnode 5 Utility Output\n  id out\nend\ngeo view 0 knot\ngeo view camera cam\ngeo view light_1 sun\ncable out 0 view\n",
            {"non_black": True, "has_detail": True, "has_nodes": ["Torus Knot", "Camera", "Light", "Render 3D", "Output"], "has_wires": 4},
            want_visual=True,
        ),
        _graph_task(
            "bench_graph_05", "L3", "B", "inf",
            "Write an `.inf` patch with a `Source Shape` modulated by an `Modulators LFO` on `sizeX` (`rateHz 1.5`, `rateMode 2`) wired to `Utility Output`.",
            "infinite-patch 1\nnode 1 Source Shape\n  id shape\n  f sizeX 0.35\n  c fillColor 0.3 0.9 0.75\nend\nnode 2 Modulators LFO\n  id lfo\n  i rateMode 2\n  f rateHz 1.5\n  f seed 1\nend\nnode 3 Utility Output\n  id out\nend\ncable out 0 shape\nmod shape sizeX lfo 0 0 0.4 0.35\n",
            {"non_black": True, "has_detail": True, "motion_changes": True, "has_nodes": ["Shape", "LFO", "Output"]},
            want_visual=True,
        ),
        _graph_task(
            "bench_graph_06", "L3", "B", "inf",
            "Write an `.inf` audio chain: `Notes Random Note Generator` -> `Synths Oscillator` -> `AudioEffects Audio Filter` (`freq 1400`) -> `AudioEffects Delay` -> `Utility Audio Out`.",
            "infinite-patch 1\nnode 1 Notes Random Note Generator\n  id notes\nend\nnode 2 Synths Oscillator\n  id osc\n  f volume 0.7\nend\nnode 3 AudioEffects Audio Filter\n  id filt\n  f freq 1400\nend\nnode 4 AudioEffects Delay\n  id dly\n  f mix 0.35\nend\nnode 5 Utility Audio Out\n  id spk\nend\nnote osc 0 notes\naud filt 0 osc\naud dly 0 filt\naud spk 0 dly\n",
            {"audible": True, "has_nodes": ["Random Note Generator", "Oscillator", "Audio Filter", "Delay", "Audio Out"], "has_wires": 4},
            want_audio=True,
        ),
        # Propose JSON edits (5)
        _graph_task(
            "bench_graph_07", "L2", "B", "propose",
            "Return a JSON `propose` call array to insert a `bloom` node (`uIntensity 1.8`) between `shape` and `out`.",
            json.dumps([
                {"method": "add", "params": {"type": "bloom", "id": "glow", "params": {"uIntensity": 1.8}}},
                {"method": "connect", "params": {"src": "shape", "dst": "glow", "dst_slot": "0"}},
                {"method": "connect", "params": {"src": "glow", "dst": "out", "dst_slot": "0"}},
            ]),
            {"non_black": True, "has_detail": True, "has_nodes": ["Shape", "bloom", "Output"]},
            context={"start_patch": base_shape_patch},
            start_patch=base_shape_patch,
            want_visual=True,
        ),
        _graph_task(
            "bench_graph_08", "L1", "A", "propose",
            "Return a JSON `propose` call array to add a `Source Texture` node set to Brick (`textureType 6`, `scale 8`) and wire it into `cube` slot 0 (`texture`).",
            json.dumps([
                {"method": "add", "params": {"type": "Texture", "id": "tex", "params": {"textureType": 6, "scale": 8.0}}},
                {"method": "connect", "params": {"src": "tex", "dst": "cube", "dst_slot": "0"}},
            ]),
            {"non_black": True, "has_detail": True, "has_nodes": ["Cube", "Texture", "Render 3D", "Output"]},
            context={"start_patch": base_cube_3d_patch},
            start_patch=base_cube_3d_patch,
            want_visual=True,
        ),
        _graph_task(
            "bench_graph_09", "L2", "B", "propose",
            "Return a JSON `propose` call array to add a `3D Field Modifier` (`P.y += sin(P.x * 5.0 + t * 2.0) * 0.25`) after `cube` and feed it into `view` slot 0.",
            json.dumps([
                {"method": "add", "params": {"type": "Field Modifier", "id": "wave", "params": {"code": "P.y += sin(P.x * 5.0 + t * 2.0) * 0.25"}}},
                {"method": "connect", "params": {"src": "cube", "dst": "wave", "dst_slot": "0"}},
                {"method": "connect", "params": {"src": "wave", "dst": "view", "dst_slot": "0"}},
            ]),
            {"non_black": True, "has_detail": True, "motion_changes": True, "has_nodes": ["Cube", "Field Modifier", "Render 3D"]},
            context={"start_patch": base_cube_3d_patch},
            start_patch=base_cube_3d_patch,
            want_visual=True,
        ),
        _graph_task(
            "bench_graph_10", "L3", "B", "propose",
            "Return a JSON `propose` call array to add an `LFO` (`rateMode 2`, `rateHz 2.0`, `seed 3`) modulating `shape.sizeX`.",
            json.dumps([
                {"method": "add", "params": {"type": "LFO", "id": "lfo", "params": {"rateMode": 2, "rateHz": 2.0, "seed": 3}}},
                {"method": "mod", "params": {"dst": "shape", "key": "sizeX", "src": "lfo", "srcOutput": 0, "polarity": 0, "depth": 0.4, "centre": 0.35}},
            ]),
            {"non_black": True, "has_detail": True, "motion_changes": True, "has_nodes": ["Shape", "LFO", "Output"]},
            context={"start_patch": base_shape_patch},
            start_patch=base_shape_patch,
            want_visual=True,
        ),
        _graph_task(
            "bench_graph_11", "L2", "B", "propose",
            "Return a JSON `propose` call array to insert an `Audio Filter` (`freq 950`) between `osc` and `spk`.",
            json.dumps([
                {"method": "add", "params": {"type": "Audio Filter", "id": "filt", "params": {"freq": 950.0}}},
                {"method": "connect", "params": {"src": "osc", "dst": "filt", "dst_slot": "0"}},
                {"method": "connect", "params": {"src": "filt", "dst": "spk", "dst_slot": "0"}},
            ]),
            {"audible": True, "has_nodes": ["Chorder", "Oscillator", "Audio Filter", "Audio Out"]},
            context={"start_patch": base_osc_audio_patch},
            start_patch=base_osc_audio_patch,
            want_audio=True,
        ),
        # Class D Fix tasks (5)
        _graph_task(
            "bench_graph_12", "L5", "D", "field-modifier",
            "Fix this Field Modifier kernel that fails because it uses Houdini `@` sigils.",
            "P.y += sin(P.x * 4.0 + t) * 0.25\nCd = vec3(0.3, 0.7, 0.95)\n",
            {"non_black": True, "has_detail": True, "must_not_contain": ["@"]},
            prompt_domain="fix",
            context={"broken_code": "@P.y += sin(@P.x * 4.0 + t) * 0.25\n@Cd = vec3(0.3, 0.7, 0.95)", "error": "E_FIELD_COMPILE: unexpected '@' sigil"},
            want_visual=True,
        ),
        _graph_task(
            "bench_graph_13", "L5", "D", "field-pixel",
            "Fix this Field Pixel kernel that mistakenly uses `iTime` and `gl_FragColor` instead of `t` and `col`.",
            "p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5)\nd = length(p) - 0.25\ncol = mix(vec3(0.05), vec3(0.2, 0.8 + 0.2 * sin(t), 0.9), smoothstep(0.01, -0.01, d))\n",
            {"non_black": True, "has_detail": True, "must_not_contain": ["gl_FragColor", "iTime", "@"]},
            prompt_domain="fix",
            context={"broken_code": "p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5)\nd = length(p) - 0.25\ngl_FragColor = vec4(mix(vec3(0.05), vec3(0.2, 0.8 + 0.2 * sin(iTime), 0.9), smoothstep(0.01, -0.01, d)), 1.0)", "error": "E_FIELD_COMPILE: undeclared identifier 'gl_FragColor' / 'iTime'"},
            want_visual=True,
        ),
        _graph_task(
            "bench_graph_14", "L5", "D", "field-synth",
            "Fix this Field Synth kernel where `ph` feeds back without a `state float` declaration.",
            "state float ph = 0\nph = (ph + freq / sr) % 1.0\nout = sin(6.283185 * ph) * gate * 0.3\n",
            {"audible": True, "must_contain": ["state float"], "must_not_contain": ["@"]},
            prompt_domain="fix",
            context={"broken_code": "ph = (ph + freq / sr) % 1.0\nout = sin(6.283185 * ph) * gate * 0.3", "error": "E_FIELD_COMPILE: feedback cycle / undeclared identifier 'ph' requires 'state float ph = 0'"},
            want_audio=True,
        ),
        _graph_task(
            "bench_graph_15", "L5", "D", "inf",
            "Fix this `.inf` patch whose `cable` wire is reversed (source-first instead of destination-first).",
            "infinite-patch 1\nnode 1 Source Shape\n  id shape\n  f sizeX 0.4\nend\nnode 2 Utility Output\n  id out\nend\ncable out 0 shape\n",
            {"non_black": True, "has_detail": True, "has_nodes": ["Shape", "Output"]},
            prompt_domain="fix",
            context={"broken_patch": "infinite-patch 1\nnode 1 Source Shape\n  id shape\n  f sizeX 0.4\nend\nnode 2 Utility Output\n  id out\nend\ncable shape 0 out\n", "error": "W_OUTPUT_EMPTY: Output slot 0 has no input (wire was reversed: cable dst slot src)"},
            want_visual=True,
        ),
        _graph_task(
            "bench_graph_16", "L5", "D", "inf",
            "Fix this `.inf` patch that fails validation due to an unknown parameter key `f sizee` on `Shape`.",
            "infinite-patch 1\nnode 1 Source Shape\n  id shape\n  f sizeX 0.5\nend\nnode 2 Utility Output\n  id out\nend\ncable out 0 shape\n",
            {"non_black": True, "has_detail": True, "has_nodes": ["Shape", "Output"]},
            prompt_domain="fix",
            context={"broken_patch": "infinite-patch 1\nnode 1 Source Shape\n  id shape\n  f sizee 0.5\nend\nnode 2 Utility Output\n  id out\nend\ncable out 0 shape\n", "error": "E_BAD_KEY: unknown param 'sizee' on node Shape (nearest valid: sizeX, size)"},
            want_visual=True,
        ),
        # Class E Iterate tasks (4)
        _graph_task(
            "bench_graph_17", "L6", "E", "field-pixel",
            "Iterate on this Field Pixel ring pattern: double the ring frequency from 6 to 12 rings and shift the ring color to cyan.",
            "p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5)\nr = length(p)\nw = 0.5 + 0.5 * cos(r * 12.0 * 6.283185)\ncol = mix(vec3(0.04, 0.05, 0.08), vec3(0.2, 0.9, 0.95), smoothstep(0.45, 0.55, w))\n",
            {"non_black": True, "has_detail": True, "must_contain": ["12"], "must_not_contain": ["@"]},
            prompt_domain="iterate",
            context={"current_code": "p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5)\nr = length(p)\nw = 0.5 + 0.5 * cos(r * 6.0 * 6.283185)\ncol = mix(vec3(0.04, 0.05, 0.08), vec3(0.95, 0.45, 0.25), smoothstep(0.45, 0.55, w))"},
            want_visual=True,
        ),
        _graph_task(
            "bench_graph_18", "L6", "E", "sketch",
            "Iterate on this Sketch: keep the orbiting ring layout, slow the orbit speed from 2.0 to 0.5, and increase count from 8 to 14.",
            'param("count", 14, 3, 32);\nparam("speed", 0.5, 0.1, 4);\nfunction draw(t) {\n  background(0.05);\n  translate(width / 2, height / 2);\n  noStroke();\n  const R = min(width, height) * 0.32;\n  for (let i = 0; i < count; i++) {\n    const a = TAU * i / count + t * speed;\n    fill(hsl(i / count, 0.75, 0.6));\n    circle(cos(a) * R, sin(a) * R, min(width, height) * 0.08);\n  }\n}\n',
            {"non_black": True, "has_detail": True, "motion_changes": True, "must_contain": ["14", "0.5"]},
            prompt_domain="iterate",
            context={"current_code": 'param("count", 8, 3, 32);\nparam("speed", 2.0, 0.1, 4);\nfunction draw(t) {\n  background(0.05);\n  translate(width / 2, height / 2);\n  noStroke();\n  const R = min(width, height) * 0.32;\n  for (let i = 0; i < count; i++) {\n    const a = TAU * i / count + t * speed;\n    fill(hsl(i / count, 0.75, 0.6));\n    circle(cos(a) * R, sin(a) * R, min(width, height) * 0.08);\n  }\n}'},
            want_visual=True,
        ),
        _graph_task(
            "bench_graph_19", "L6", "E", "field-modifier",
            "Iterate on this Field Modifier: increase `twist` from 1.5 to 3.5 and color `Cd` by vertical position `P.y`.",
            "param float twist = 3.5 [0.0, 8.0]\na = P.y * twist\npx = P.x\npz = P.z\nP.x = px * cos(a) - pz * sin(a)\nP.z = px * sin(a) + pz * cos(a)\nCd = mix(vec3(0.2, 0.4, 0.9), vec3(0.95, 0.5, 0.2), clamp(P.y * 0.5 + 0.5, 0.0, 1.0))\n",
            {"non_black": True, "has_detail": True, "must_contain": ["3.5", "Cd"], "must_not_contain": ["@"]},
            prompt_domain="iterate",
            context={"current_code": "param float twist = 1.5 [0.0, 8.0]\na = P.y * twist\npx = P.x\npz = P.z\nP.x = px * cos(a) - pz * sin(a)\nP.z = px * sin(a) + pz * cos(a)"},
            want_visual=True,
        ),
        _graph_task(
            "bench_graph_20", "L6", "E", "field-synth",
            "Iterate on this Field Synth: add a sub-octave sine oscillator at 0.25 amplitude alongside the main sawtooth oscillator.",
            "state float ph = 0\nstate float pSub = 0\nph = (ph + freq / sr) % 1.0\npSub = (pSub + (freq * 0.5) / sr) % 1.0\nsaw = ph * 2.0 - 1.0\nout = (saw * 0.22 + sin(6.283185 * pSub) * 0.25) * gate\n",
            {"audible": True, "must_contain": ["state float", "0.25"], "must_not_contain": ["@"]},
            prompt_domain="iterate",
            context={"current_code": "state float ph = 0\nph = (ph + freq / sr) % 1.0\nout = (ph * 2.0 - 1.0) * gate * 0.25"},
            want_audio=True,
        ),
    ])

    return tasks


def build_dev_tasks() -> List[Dict[str, Any]]:
    """Build 40 separate dev calibration tasks (10 per domain, disjoint from bench_v1)."""
    tasks: List[Dict[str, Any]] = []

    # Sound dev (10)
    tasks.extend([
        _code_task(
            "dev_sound_01", "sound", "L0", "field-synth",
            "Write a Field Synth triangle oscillator scaled by `gate` at 0.30 amplitude.",
            "state float ph = 0\nph = (ph + freq / sr) % 1.0\nout = (1.0 - 4.0 * abs(ph - 0.5)) * gate * 0.30\n",
            {"audible": True},
        ),
        _code_task(
            "dev_sound_02", "sound", "L0", "equation",
            "Write an Equation Synth formula for a simple odd-harmonic organ tone (1st + 3rd + 5th).",
            "sin(2*pi*x) + 0.5*a*sin(6*pi*x) + 0.25*b*sin(10*pi*x)",
            {"audible": True},
        ),
        _code_task(
            "dev_sound_03", "sound", "L1", "field-synth",
            "Write a Field Synth pulse oscillator with `pw` pulse-width param (0.25) and 0.28 gain.",
            "param float pw = 0.25 [0.05, 0.95]\nstate float ph = 0\nph = (ph + freq / sr) % 1.0\nout = if(ph < pw, 1.0, -1.0) * gate * 0.28\n",
            {"audible": True},
        ),
        _code_task(
            "dev_sound_04", "sound", "L1", "field-effect",
            "Write a Field Effect bitcrusher/quantizer with `steps` param (8) and dry/wet `mix`.",
            "param float steps = 8.0 [2.0, 32.0]\nparam float mix = 1.0 [0.0, 1.0]\nwet = floor(in * steps + 0.5) / steps\nout = in * (1.0 - mix) + wet * mix\n",
            {"audible": True},
        ),
        _code_task(
            "dev_sound_05", "sound", "L2", "field-effect",
            "Write a Field Effect 1-pole highpass filter with `cutoff` (600 Hz) and `mix` (1.0).",
            "param float cutoff = 600.0 [40.0, 6000.0]\nparam float mix = 1.0 [0.0, 1.0]\nstate float lp = 0\nf = clamp((cutoff / sr) * 3.14159, 0.001, 0.95)\nlp = lp + f * (in - lp)\nwet = in - lp\nout = in * (1.0 - mix) + wet * mix\n",
            {"audible": True},
        ),
        _code_task(
            "dev_sound_06", "sound", "L2", "field-notes",
            "Write a Field Notes 1/8th-note staccato rising 7-note scale sequence.",
            "state float step = 0\nif (tick(1/8) > 0.5) {\n  note(deg(step % 7), 0.82, 1/16)\n  step = (step + 1) % 7\n}\n",
            {"audible": True, "min_onsets": 2},
        ),
        _code_task(
            "dev_sound_07", "sound", "L3", "field-synth",
            "Write a Field Synth 2-operator FM voice with `ratio` (2.0) and `index` (1.5).",
            "param float ratio = 2.0 [0.5, 8.0]\nparam float index = 1.5 [0.0, 6.0]\nstate float pc = 0\nstate float pm = 0\npc = (pc + freq / sr) % 1.0\npm = (pm + (freq * ratio) / sr) % 1.0\nout = sin(6.283185 * pc + index * sin(6.283185 * pm)) * gate * 0.32\n",
            {"audible": True},
        ),
        _code_task(
            "dev_sound_08", "sound", "L3", "field-effect",
            "Write a Field Effect ring modulator multiplying input by a carrier sine at `rate` (140 Hz) with `mix`.",
            "param float rate = 140.0 [20.0, 1000.0]\nparam float mix = 0.8 [0.0, 1.0]\nstate float ph = 0\nph = (ph + rate / sr) % 1.0\nwet = in * sin(6.283185 * ph)\nout = in * (1.0 - mix) + wet * mix\n",
            {"audible": True},
        ),
        _code_task(
            "dev_sound_09", "sound", "L4", "field-notes",
            "Write a Field Notes bass-and-octave pattern alternating octave-lower root and fifth on 1/8 ticks.",
            "state float step = 0\nif (tick(1/8) > 0.5) {\n  p = if(step % 2 < 0.5, deg(0) - 12, deg(4))\n  note(p, 0.88, 1/8)\n  step = (step + 1) % 4\n}\n",
            {"audible": True, "min_onsets": 2},
        ),
        _code_task(
            "dev_sound_10", "sound", "L4", "equation",
            "Write an Equation Synth tanh-saturated harmonic waveshaper controlled by `a` and `b`.",
            "tanh((1 + a*8) * (sin(2*pi*x) + b*0.5*sin(6*pi*x)))",
            {"audible": True},
        ),
    ])

    # Visual dev (10)
    tasks.extend([
        _code_task(
            "dev_visual_01", "visual", "L0", "field-pixel",
            "Write a Field Pixel kernel generating a horizontal sunset gradient from deep violet to warm orange.",
            "col = mix(vec3(0.22, 0.08, 0.45), vec3(0.98, 0.48, 0.15), uv.x)\n",
            {"non_black": True, "has_detail": True},
        ),
        _code_task(
            "dev_visual_02", "visual", "L0", "sketch",
            "Write a Sketch `draw(t)` drawing a centered magenta triangle on a dark background.",
            "function draw(t) {\n  background(0.05);\n  noStroke();\n  fill(0.95, 0.25, 0.65);\n  const cx = width / 2, cy = height / 2, r = min(width, height) * 0.28;\n  triangle(cx, cy - r, cx - r * 0.86, cy + r * 0.6, cx + r * 0.86, cy + r * 0.6);\n}\n",
            {"non_black": True, "has_detail": True},
        ),
        _code_task(
            "dev_visual_03", "visual", "L1", "field-pixel",
            "Write a Field Pixel kernel drawing an aspect-correct glowing rounded box outline.",
            "p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5)\nq = abs(p) - vec2(0.22, 0.22)\nd = abs(length(max(q, vec2(0.0))) + min(max(q.x, q.y), 0.0) - 0.04)\ng = clamp(0.018 / (d + 0.008), 0.0, 1.0)\ncol = vec3(0.2 * g, 0.95 * g, 0.7 * g)\n",
            {"non_black": True, "has_detail": True},
        ),
        _code_task(
            "dev_visual_04", "visual", "L1", "formula",
            "Write a Formula GLSL body for a dual-ring bullseye pattern with `uA` controlling outer radius.",
            "float d1 = abs(sdCircle(p, 0.16));\nfloat d2 = abs(sdCircle(p, 0.30 + uA * 0.15));\nfloat m = smoothstep(0.025, 0.005, min(d1, d2));\nvec3 col = mix(vec3(0.04, 0.05, 0.08), vec3(0.95, 0.82, 0.3), m);\nreturn vec4(col, 1.0);\n",
            {"non_black": True, "has_detail": True},
        ),
        _code_task(
            "dev_visual_05", "visual", "L2", "field-pixel",
            "Write a Field Pixel kernel creating 12 vertical stripes drifting horizontally with `t`.",
            "param float freq = 12.0 [2.0, 32.0]\ns = step(0.5, fract(uv.x * freq + t * 0.4))\ncol = mix(vec3(0.08, 0.1, 0.16), vec3(0.92, 0.4, 0.3), s)\n",
            {"non_black": True, "has_detail": True, "motion_changes": True},
        ),
        _code_task(
            "dev_visual_06", "visual", "L2", "sketch",
            "Write a Sketch `draw(t)` drawing a 16-spoke radial burst of lines rotating slowly over `t`.",
            "function draw(t) {\n  background(0.04, 0.05, 0.08);\n  translate(width / 2, height / 2);\n  rotate(t * 0.35);\n  strokeWeight(3);\n  const R = min(width, height) * 0.4;\n  for (let i = 0; i < 16; i++) {\n    const a = TAU * i / 16;\n    stroke(hsl(i / 16, 0.75, 0.6));\n    line(cos(a) * R * 0.2, sin(a) * R * 0.2, cos(a) * R, sin(a) * R);\n  }\n}\n",
            {"non_black": True, "has_detail": True, "motion_changes": True},
        ),
        _code_task(
            "dev_visual_07", "visual", "L3", "field-pixel",
            "Write a Field Pixel kernel generating 6-fold polar symmetry ripples modulated by `t`.",
            "p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5)\nr = length(p)\na = atan2(p.y, p.x)\nv = 0.5 + 0.5 * sin(r * 24.0 - t * 3.0 + sin(a * 6.0) * 2.0)\ncol = mix(vec3(0.06, 0.08, 0.2), vec3(0.3, 0.92, 0.85), v)\n",
            {"non_black": True, "has_detail": True, "motion_changes": True},
        ),
        _code_task(
            "dev_visual_08", "visual", "L3", "formula",
            "Write a Formula GLSL body for pulsing neon rings radiating outward from the origin.",
            "float r = length(p);\nfloat w = 0.5 + 0.5 * sin(r * 30.0 - t * 4.0);\nvec3 col = mix(vec3(0.03, 0.04, 0.08), vec3(0.95, 0.25, 0.7), pow(w, 3.0));\nreturn vec4(col, 1.0);\n",
            {"non_black": True, "has_detail": True, "motion_changes": True},
        ),
        _code_task(
            "dev_visual_09", "visual", "L4", "field-pixel",
            "Write a Field Pixel kernel generating animated fBm clouds tinted in indigo and gold.",
            "p = vec2(uv.x * aspect, uv.y) * 4.5\nn = fbm(vec3(p, t * 0.35), 4.0, 2.0, 0.5) * 0.5 + 0.5\ncol = mix(vec3(0.08, 0.09, 0.28), vec3(0.98, 0.78, 0.32), clamp(n, 0.0, 1.0))\n",
            {"non_black": True, "has_detail": True, "motion_changes": True},
        ),
        _code_task(
            "dev_visual_10", "visual", "L4", "sketch",
            "Write a Sketch `draw(t)` drawing a 6x6 grid of rotating rectangles with smoothly shifting hue.",
            "function draw(t) {\n  background(0.04);\n  noStroke();\n  const n = 6, step = min(width, height) / n;\n  for (let i = 0; i < n; i++) {\n    for (let j = 0; j < n; j++) {\n      push();\n      translate((i + 0.5) * step, (j + 0.5) * step);\n      rotate(t * 0.9 + (i + j) * 0.25);\n      fill(hsl((i + j) / 12 + t * 0.08, 0.7, 0.58));\n      rect(-step * 0.32, -step * 0.32, step * 0.64, step * 0.64);\n      pop();\n    }\n  }\n}\n",
            {"non_black": True, "has_detail": True, "motion_changes": True},
        ),
    ])

    # 3D dev (10)
    tasks.extend([
        _code_task(
            "dev_3d_01", "3d", "L0", "sketch3d",
            "Write a Sketch 3D `draw(t)` drawing a green vertical cylinder (`r=0.45`, `h=1.4`).",
            "function draw(t) {\n  fill(0.25, 0.85, 0.45);\n  cylinder(0.45, 1.4, 24);\n}\n",
            {"non_black": True, "has_detail": True},
        ),
        _code_task(
            "dev_3d_02", "3d", "L0", "field-primitive",
            "Write a Field Primitive kernel for a 2x2 tilted ramp plane with upward-tilted normal.",
            "x = (uv.x - 0.5) * 2.0\nz = (uv.y - 0.5) * 2.0\nP = vec3(x, x * 0.35, z)\nN = normalize(vec3(-0.35, 1.0, 0.0))\nCd = vec3(0.85, 0.55, 0.3)\n",
            {"non_black": True, "has_detail": True},
        ),
        _code_task(
            "dev_3d_03", "3d", "L1", "field-modifier",
            "Write a Field Modifier kernel bulging vertices along normals by `strength` (0.35) near the center.",
            "param float strength = 0.35 [-1.0, 1.5]\nd = length(P)\nf = max(0.0, 1.0 - d * 0.7)\nP += N * (f * strength)\nCd = vec3(0.4 + 0.5 * f, 0.6, 0.95)\n",
            {"non_black": True, "has_detail": True},
        ),
        _code_task(
            "dev_3d_04", "3d", "L1", "sketch3d",
            "Write a Sketch 3D `draw(t)` building a stack of 5 diminishing cones like a stylized pine tree.",
            "function draw(t) {\n  for (let i = 0; i < 5; i++) {\n    push();\n    translate(0, -0.7 + i * 0.35, 0);\n    fill(hsl(0.35, 0.6, 0.35 + i * 0.07));\n    cone(0.65 - i * 0.1, 0.5, 18);\n    pop();\n  }\n}\n",
            {"non_black": True, "has_detail": True},
        ),
        _code_task(
            "dev_3d_05", "3d", "L2", "field-primitive",
            "Write a Field Primitive kernel generating a closed parametric cylinder of radius 0.65 and height 1.5.",
            "a = uv.x * 6.2831853\ny = (uv.y - 0.5) * 1.5\nP = vec3(cos(a) * 0.65, y, sin(a) * 0.65)\nN = normalize(vec3(cos(a), 0.0, sin(a)))\nCd = vec3(0.5 + 0.5 * cos(a), 0.7, 0.5 + 0.5 * sin(a))\n",
            {"non_black": True, "has_detail": True},
        ),
        _code_task(
            "dev_3d_06", "3d", "L2", "field-modifier",
            "Write a Field Modifier kernel bending geometry along Z as a quadratic curve in `P.x`.",
            "param float bend = 0.45 [-1.5, 1.5]\nP.z += P.x * P.x * bend\nCd = vec3(0.9, 0.5 + 0.3 * sin(P.x * 3.0), 0.35)\n",
            {"non_black": True, "has_detail": True},
        ),
        _code_task(
            "dev_3d_07", "3d", "L3", "sketch3d",
            "Write a Sketch 3D `draw(t)` animating 8 orbiting spheres on concentric tilted rings.",
            "function draw(t) {\n  for (let i = 0; i < 8; i++) {\n    const a = TAU * i / 8 + t * 1.2;\n    push();\n    rotateZ(0.35);\n    translate(cos(a) * 1.0, 0.25 * sin(a * 2 + t), sin(a) * 1.0);\n    fill(hsl(i / 8, 0.75, 0.6));\n    sphere(0.16, 12);\n    pop();\n  }\n}\n",
            {"non_black": True, "has_detail": True, "motion_changes": True},
        ),
        _code_task(
            "dev_3d_08", "3d", "L3", "field-primitive",
            "Write a Field Primitive kernel creating a time-rippled saddle surface `y = x*x - z*z` with animated oscillation.",
            "x = (uv.x - 0.5) * 1.8\nz = (uv.y - 0.5) * 1.8\ny = (x * x - z * z) * 0.6 * cos(t * 2.0)\nP = vec3(x, y, z)\nN = normalize(vec3(-1.2 * x * cos(t * 2.0), 1.0, 1.2 * z * cos(t * 2.0)))\nCd = vec3(0.35 + 0.4 * y, 0.65, 0.9)\n",
            {"non_black": True, "has_detail": True, "motion_changes": True},
        ),
        _code_task(
            "dev_3d_09", "3d", "L4", "sketch3d",
            "Write a Sketch 3D `draw(t)` constructing a spiky Fibonacci sphere of 64 radial cones pulsing with `t`.",
            "function draw(t) {\n  const n = 64;\n  for (let i = 0; i < n; i++) {\n    const y = 1 - 2 * (i + 0.5) / n;\n    const r = sqrt(1 - y * y);\n    const a = i * 2.39996323 + t * 0.4;\n    const dx = r * cos(a), dz = r * sin(a);\n    push();\n    translate(dx * 0.55, y * 0.55, dz * 0.55);\n    rotate(acos(y), dz, 0, -dx);\n    fill(hsl(i / n, 0.7, 0.58));\n    cone(0.05, 0.42 + 0.15 * sin(t * 2.5 + i * 0.4), 6);\n    pop();\n  }\n  fill(0.2); sphere(0.55, 16);\n}\n",
            {"non_black": True, "has_detail": True, "motion_changes": True},
        ),
        _code_task(
            "dev_3d_10", "3d", "L4", "field-modifier",
            "Write a Field Modifier kernel displacing vertices with a traveling 3D wave and publishing `sin(t * 2.0)`.",
            "param float freq = 5.0 [1.0, 14.0]\nP += N * (0.22 * sin(P.x * freq + P.y * freq - t * 2.5))\nCd = vec3(0.5 + 0.5 * sin(P.x * freq + t), 0.4, 0.95)\npublish = sin(t * 2.0)\n",
            {"non_black": True, "has_detail": True, "motion_changes": True},
        ),
    ])

    # Graph dev (10)
    dev_shape_patch = (
        "infinite-patch 1\n"
        "node 1 Source Shape\n  id shape\n  f sizeX 0.35\n  i shapeType Circle\nend\n"
        "node 2 Utility Output\n  id out\nend\n"
        "cable out 0 shape\n"
    )
    dev_audio_patch = (
        "infinite-patch 1\n"
        "node 1 Notes Chorder\n  id notes\n  f rateBeats 0.5\nend\n"
        "node 2 Synths Oscillator\n  id osc\n  f volume 0.7\nend\n"
        "node 3 Utility Audio Out\n  id spk\nend\n"
        "note osc 0 notes\naud spk 0 osc\n"
    )
    tasks.extend([
        _graph_task(
            "dev_graph_01", "L0", "B", "inf",
            "Write a minimal valid `.inf` patch wiring `Source Circle` (`sizeX 0.4`, sky blue) to `Utility Output`.",
            "infinite-patch 1\nnode 1 Source Circle\n  id circ\n  f sizeX 0.4\n  c fillColor 0.25 0.72 0.98\nend\nnode 2 Utility Output\n  id out\nend\ncable out 0 circ\n",
            {"non_black": True, "has_detail": True, "has_nodes": ["Circle", "Output"]},
            want_visual=True,
        ),
        _graph_task(
            "dev_graph_02", "L1", "B", "inf",
            "Write an `.inf` patch connecting `Notes Field Notes` -> `Synths Oscillator` -> `Utility Audio Out`.",
            "infinite-patch 1\nnode 1 Notes Field Notes\n  id seq\n  s code state float step = 0\\nif (tick(1/8) > 0.5) {\\n  note(deg(step % 4), 0.85, 1/8)\\n  step = (step + 1) % 4\\n}\nend\nnode 2 Synths Oscillator\n  id osc\n  f volume 0.7\nend\nnode 3 Utility Audio Out\n  id spk\nend\nnote osc 0 seq\naud spk 0 osc\n",
            {"audible": True, "has_nodes": ["Field Notes", "Oscillator", "Audio Out"]},
            want_audio=True,
        ),
        _graph_task(
            "dev_graph_03", "L2", "B", "inf",
            "Write an `.inf` patch wiring `Source Shape` -> `Effects halftone` -> `Utility Output`.",
            "infinite-patch 1\nnode 1 Source Shape\n  id shape\n  f sizeX 0.55\n  c fillColor 0.95 0.6 0.25\nend\nnode 2 Effects halftone\n  id ht\n  f uScale 48\nend\nnode 3 Utility Output\n  id out\nend\ncable ht 0 shape\ncable out 0 ht\n",
            {"non_black": True, "has_detail": True, "has_nodes": ["Shape", "halftone", "Output"]},
            want_visual=True,
        ),
        _graph_task(
            "dev_graph_04", "L2", "B", "propose",
            "Return a JSON `propose` call array to add `Compositing dither` (`uLevels 3`) between `shape` and `out`.",
            json.dumps([
                {"method": "add", "params": {"type": "dither", "id": "dith", "params": {"uLevels": 3}}},
                {"method": "connect", "params": {"src": "shape", "dst": "dith", "dst_slot": "0"}},
                {"method": "connect", "params": {"src": "dith", "dst": "out", "dst_slot": "0"}},
            ]),
            {"non_black": True, "has_detail": True, "has_nodes": ["Shape", "dither", "Output"]},
            context={"start_patch": dev_shape_patch},
            start_patch=dev_shape_patch,
            want_visual=True,
        ),
        _graph_task(
            "dev_graph_05", "L2", "B", "propose",
            "Return a JSON `propose` call array to insert `Reverb` (`mix 0.35`, `decay 1.8`) between `osc` and `spk`.",
            json.dumps([
                {"method": "add", "params": {"type": "Reverb", "id": "rev", "params": {"mix": 0.35, "decay": 1.8}}},
                {"method": "connect", "params": {"src": "osc", "dst": "rev", "dst_slot": "0"}},
                {"method": "connect", "params": {"src": "rev", "dst": "spk", "dst_slot": "0"}},
            ]),
            {"audible": True, "has_nodes": ["Chorder", "Oscillator", "Reverb", "Audio Out"]},
            context={"start_patch": dev_audio_patch},
            start_patch=dev_audio_patch,
            want_audio=True,
        ),
        _graph_task(
            "dev_graph_06", "L5", "D", "field-pixel",
            "Fix this Field Pixel kernel that uses `@uv` sigils and `out` instead of `uv` and `col`.",
            "p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5)\ncol = vec3(0.5 + 0.5 * sin(length(p) * 20.0), 0.4, 0.85)\n",
            {"non_black": True, "has_detail": True, "must_not_contain": ["@"]},
            prompt_domain="fix",
            context={"broken_code": "p = vec2((@uv.x - 0.5) * aspect, @uv.y - 0.5)\nout = vec3(0.5 + 0.5 * sin(length(p) * 20.0), 0.4, 0.85)", "error": "E_FIELD_COMPILE: unexpected '@' sigil / undeclared 'out' in pixel domain"},
            want_visual=True,
        ),
        _graph_task(
            "dev_graph_07", "L5", "D", "field-effect",
            "Fix this Field Effect kernel where `z` has no `state float` declaration.",
            "param float mix = 1.0 [0.0, 1.0]\nstate float z = 0\nz += (in - z) * 0.2\nout = in * (1.0 - mix) + z * mix\n",
            {"audible": True, "must_contain": ["state float"]},
            prompt_domain="fix",
            context={"broken_code": "param float mix = 1.0 [0.0, 1.0]\nz += (in - z) * 0.2\nout = in * (1.0 - mix) + z * mix", "error": "E_FIELD_COMPILE: feedback cycle on 'z' requires 'state float z = 0'"},
            want_audio=True,
        ),
        _graph_task(
            "dev_graph_08", "L5", "D", "inf",
            "Fix this `.inf` patch whose audio wire uses `cable` instead of `aud`.",
            "infinite-patch 1\nnode 1 Notes Chorder\n  id notes\n  f rateBeats 0.5\nend\nnode 2 Synths Oscillator\n  id osc\n  f volume 0.7\nend\nnode 3 Utility Audio Out\n  id spk\nend\nnote osc 0 notes\naud spk 0 osc\n",
            {"audible": True, "has_nodes": ["Chorder", "Oscillator", "Audio Out"]},
            prompt_domain="fix",
            context={"broken_patch": "infinite-patch 1\nnode 1 Notes Chorder\n  id notes\n  f rateBeats 0.5\nend\nnode 2 Synths Oscillator\n  id osc\n  f volume 0.7\nend\nnode 3 Utility Audio Out\n  id spk\nend\nnote osc 0 notes\ncable spk 0 osc\n", "error": "E_KIND_MISMATCH: expected audio wire 'aud spk 0 osc'"},
            want_audio=True,
        ),
        _graph_task(
            "dev_graph_09", "L6", "E", "field-pixel",
            "Iterate on this Field Pixel checkerboard: increase grid density from 6 to 10 and animate horizontal scroll with `t`.",
            "p = vec2(uv.x * aspect + t * 0.3, uv.y) * 10.0\nc = abs(floor(p.x) % 2.0 - floor(p.y) % 2.0)\ncol = mix(vec3(0.08, 0.12, 0.22), vec3(0.95, 0.85, 0.55), c)\n",
            {"non_black": True, "has_detail": True, "motion_changes": True, "must_contain": ["10"]},
            prompt_domain="iterate",
            context={"current_code": "p = vec2(uv.x * aspect, uv.y) * 6.0\nc = abs(floor(p.x) % 2.0 - floor(p.y) % 2.0)\ncol = mix(vec3(0.08, 0.12, 0.22), vec3(0.95, 0.85, 0.55), c)"},
            want_visual=True,
        ),
        _graph_task(
            "dev_graph_10", "L6", "E", "sketch3d",
            "Iterate on this Sketch 3D ring: change spheres to boxes and double the ring count from 6 to 12.",
            "function draw(t) {\n  for (let i = 0; i < 12; i++) {\n    push();\n    rotateY(TAU * i / 12 + t * 0.5);\n    translate(1.0, 0, 0);\n    fill(hsl(i / 12, 0.7, 0.6));\n    box(0.24, 0.24, 0.24);\n    pop();\n  }\n}\n",
            {"non_black": True, "has_detail": True, "motion_changes": True, "must_contain": ["12", "box("]},
            prompt_domain="iterate",
            context={"current_code": "function draw(t) {\n  for (let i = 0; i < 6; i++) {\n    push();\n    rotateY(TAU * i / 6 + t * 0.5);\n    translate(1.0, 0, 0);\n    fill(hsl(i / 6, 0.7, 0.6));\n    sphere(0.18, 12);\n    pop();\n  }\n}"},
            want_visual=True,
        ),
    ])

    return tasks


def verify_suite(tasks: List[Dict[str, Any]], label: str) -> Dict[str, Any]:
    """Verify every reference solution in a task suite using batched Infinite oracles."""
    passed = 0
    by_domain: Dict[str, Dict[str, int]] = {}
    failures: List[Dict[str, Any]] = []

    batch_items: List[Dict[str, Any]] = []
    for task in tasks:
        kind = task["kind"]
        ref = task["reference"]
        preds = task.get("predicates")
        if kind == "inf":
            patch_text = ref
            mode = "audio" if task.get("want_audio") else ("visual" if task.get("want_visual") else "validate")
        elif kind == "propose":
            patch_text = oracles.apply_propose_calls(task["start_patch"], ref)
            mode = "audio" if task.get("want_audio") else ("visual" if task.get("want_visual") else "validate")
        else:
            patch_text = oracles.wrap_code_as_patch(ref, kind)
            dom = oracles.KIND_META[kind]["domain"]
            mode = "audio" if dom == "sound" else "visual"
        batch_items.append({"patch_text": patch_text, "mode": mode, "predicates": preds})

    # First run strict --validate on every patch (batch_render_check runs --frame / --audio-summary)
    res_list = oracles.batch_render_check(batch_items, chunk_size=32)

    for task, res in zip(tasks, res_list):
        dom = task["domain"]
        dstat = by_domain.setdefault(dom, {"total": 0, "passed": 0})
        dstat["total"] += 1
        if res["ok"]:
            passed += 1
            dstat["passed"] += 1
        else:
            failures.append({"id": task["id"], "kind": task["kind"], "errors": res["errors"]})
            print(f"[FAIL] {label} {task['id']} ({task['kind']}): {res['errors']}", flush=True)

    return {
        "label": label,
        "total": len(tasks),
        "passed": passed,
        "pass_rate": round(passed / max(1, len(tasks)), 4),
        "by_domain": by_domain,
        "failures": failures,
    }


def write_suites() -> Dict[str, str]:
    """Generate and write bench_v1.json and dev_v1.json, returning their SHA-256 hashes."""
    DATA_DIR.mkdir(parents=True, exist_ok=True)
    bench = build_bench_tasks()
    dev = build_dev_tasks()
    assert len(bench) == 80, f"Expected 80 bench tasks, got {len(bench)}"
    assert len(dev) == 40, f"Expected 40 dev tasks, got {len(dev)}"

    bench_bytes = (json.dumps(bench, indent=2, ensure_ascii=False) + "\n").encode("utf-8")
    dev_bytes = (json.dumps(dev, indent=2, ensure_ascii=False) + "\n").encode("utf-8")
    BENCH_PATH.write_bytes(bench_bytes)
    DEV_PATH.write_bytes(dev_bytes)

    return {
        "bench_sha256": hashlib.sha256(bench_bytes).hexdigest(),
        "dev_sha256": hashlib.sha256(dev_bytes).hexdigest(),
    }


def main() -> int:
    parser = argparse.ArgumentParser(description="Build and verify frozen Field Coder benchmark suites.")
    parser.add_argument("--verify", action="store_true", help="Run Infinite oracle verification on all 120 reference solutions.")
    parser.add_argument("--write-only", action="store_true", help="Write bench_v1.json and dev_v1.json without running Infinite.")
    args = parser.parse_args()

    hashes = write_suites()
    print(f"Wrote {BENCH_PATH} (sha256={hashes['bench_sha256']})")
    print(f"Wrote {DEV_PATH} (sha256={hashes['dev_sha256']})")

    if args.verify or not args.write_only:
        bench = json.loads(BENCH_PATH.read_text(encoding="utf-8"))
        dev = json.loads(DEV_PATH.read_text(encoding="utf-8"))
        b_rep = verify_suite(bench, "bench_v1")
        d_rep = verify_suite(dev, "dev_v1")
        print(json.dumps({"bench_v1": b_rep, "dev_v1": d_rep, **hashes}, indent=2))
        assert b_rep["passed"] == b_rep["total"], f"bench_v1 failures: {b_rep['failures']}"
        assert d_rep["passed"] == d_rep["total"], f"dev_v1 failures: {d_rep['failures']}"
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
