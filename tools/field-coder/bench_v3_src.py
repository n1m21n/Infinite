"""bench_v3 source: 120 hand-written tasks for the Field Coder honest benchmark.

Written 2026-11-27 from the node docs and the owner's own patches, not from dataset_gen templates.
Each task has a reference answer and attribute checks that test what the prompt asked for, not only
that something compiled. `python bench_v3_build.py` checks every reference against its own checks,
checks that the checks reject other answers, and writes the frozen JSON with a dev/test split.

Areas: sound 25, visual 25, 3d 25, graph 25, real 20 (edits on cut-down owner patches).
"""
from __future__ import annotations

from typing import Any, Dict, List, Optional

TASKS: List[Dict[str, Any]] = []

SOUND_KINDS = ("field-synth", "field-effect", "field-notes", "equation")
PICTURE_KINDS = ("field-pixel", "sketch", "formula", "field-primitive", "field-modifier", "sketch3d")


def T(tid: str, area: str, kind: str, level: str, prompt: str, ref: str,
      checks: Optional[Dict[str, Any]] = None, start: Optional[str] = None, source: str = "docs") -> None:
    c: Dict[str, Any] = {}
    if kind in SOUND_KINDS:
        c["audible"] = True
    elif kind in PICTURE_KINDS:
        c.update({"non_black": True, "has_detail": True})
    c.update(checks or {})
    if kind not in ("inf", "propose") and kind not in ("formula", "sketch", "sketch3d"):
        c.setdefault("must_not_contain", ["@"])
    TASKS.append({
        "id": f"v3_{tid}", "domain": area, "kind": kind, "level": level, "prompt": prompt,
        "reference": ref.strip("\n") + "\n", "predicates": c, "start_patch": start, "source": source,
        # The engine shows the model the patch to edit through context, as in bench_v1.
        "context": {"start_patch": start} if start else None,
    })


# ============================================================================ sound (25)

T("snd_01", "sound", "field-synth", "L0", "A soft sine voice that follows the played note, quiet enough to sit under other parts.",
  "state float ph = 0\nph = (ph + freq / sr) % 1.0\nout = sin(6.283185 * ph) * gate * 0.12\n",
  {"rms_range": [-36, -16]})
T("snd_02", "sound", "field-synth", "L0", "Sub bass: a sine one octave below the incoming note.",
  "state float ph = 0\nph = (ph + 0.5 * freq / sr) % 1.0\nout = sin(6.283185 * ph) * gate * 0.4\n",
  {"loudest_band_range": [40, 220]})
T("snd_03", "sound", "field-synth", "L1", "Square-wave lead with a `width` knob for pulse width, 0.1 to 0.9, starting at 0.5.",
  "param float width = 0.5 [0.1, 0.9]\nstate float ph = 0\nph = (ph + freq / sr) % 1.0\nout = (if(ph < width, 1.0, -1.0)) * gate * 0.25\n",
  {"param_default": {"width": 0.5}})
T("snd_04", "sound", "field-synth", "L1", "Two saws, one detuned up by a `spread` amount in Hz (default 3), mixed together.",
  "param float spread = 3 [0, 20]\nstate float a = 0\nstate float b = 0\na = (a + freq / sr) % 1.0\nb = (b + (freq + spread) / sr) % 1.0\nout = ((2.0 * a - 1.0) + (2.0 * b - 1.0)) * 0.15 * gate\n",
  {"param_default": {"spread": 3}})
T("snd_05", "sound", "field-synth", "L1", "A sine that sounds one octave above the note being played.",
  "state float ph = 0\nph = (ph + 2.0 * freq / sr) % 1.0\nout = sin(6.283185 * ph) * gate * 0.3\n",
  {"loudest_band_range": [420, 1400]})
T("snd_06", "sound", "field-synth", "L2", "Simple FM bell: a sine carrier modulated by a sine at 3.5 times the note, with an `index` knob (0..8, default 2.5).",
  "param float index = 2.5 [0, 8]\nstate float pc = 0\nstate float pm = 0\npm = (pm + 3.5 * freq / sr) % 1.0\npc = (pc + freq / sr) % 1.0\nout = sin(6.283185 * pc + index * sin(6.283185 * pm)) * gate * 0.3\n",
  {"param_default": {"index": 2.5}})
T("snd_07", "sound", "field-synth", "L1", "A saw voice turned right down, around -30 dB, for a quiet background layer.",
  "state float ph = 0\nph = (ph + freq / sr) % 1.0\nout = (2.0 * ph - 1.0) * gate * 0.05\n",
  {"rms_range": [-40, -25]})

T("fx_01", "sound", "field-effect", "L0", "Turn the incoming sound down to about a quarter of its level.",
  "out = in * 0.25\n", {"rms_range": [-38, -25]})
T("fx_02", "sound", "field-effect", "L1", "One-pole lowpass with a `cutoff` knob in Hz (100..8000, default 600) to darken the sound.",
  "param float cutoff = 600 [100, 8000]\nstate float z = 0\na = 1.0 - exp(-6.283185 * cutoff / sr)\nz = z + a * (in - z)\nout = z\n",
  {"param_default": {"cutoff": 600}, "loudest_band_range": [40, 900]})
T("fx_03", "sound", "field-effect", "L1", "Hard clip the signal at plus or minus 0.3 after a gain of 4.",
  "out = clamp(in * 4.0, -0.3, 0.3)\n", {"must_contain": ["0.3"]})
T("fx_04", "sound", "field-effect", "L1", "Tremolo: chop the volume with a sine at 8 Hz, full depth.",
  "state float ph = 0\nph = (ph + 8.0 / sr) % 1.0\nout = in * (0.5 + 0.5 * sin(6.283185 * ph))\n",
  {"min_onsets": 7})
T("fx_05", "sound", "field-effect", "L2", "Short slapback echo: 90 ms delay mixed in at half level, with a dry/wet `mix` knob default 0.5.",
  "param float mix = 0.5 [0, 1]\nwet = delay(in, 4320)\nout = in * (1.0 - mix) + wet * mix\n",
  {"param_default": {"mix": 0.5}})
T("fx_06", "sound", "field-effect", "L2", "Bit crusher: quantise the signal to 8 levels per side, with a `mix` knob default 1.",
  "param float mix = 1 [0, 1]\nwet = floor(in * 8.0) / 8.0\nout = in * (1.0 - mix) + wet * mix\n",
  {"param_default": {"mix": 1}})

T("nt_01", "sound", "field-notes", "L0", "Play the root note on every beat.",
  "if (tick(1) > 0.5) {\n  note(deg(0), 0.8, 1/2)\n}\n", {"max_onsets": 4})
T("nt_02", "sound", "field-notes", "L0", "Fast sixteenth notes on the root, medium velocity.",
  "if (tick(1/4) > 0.5) {\n  note(deg(0), 0.6, 1/8)\n}\n", {"min_onsets": 6})
T("nt_03", "sound", "field-notes", "L1", "Walk up the scale one degree per eighth note, wrapping after 8 steps.",
  "state float step = 0\nif (tick(1/2) > 0.5) {\n  note(deg(step), 0.8, 1/4)\n  step = (step + 1) % 8\n}\n",
  {"must_contain": ["state"], "min_onsets": 3})
T("nt_04", "sound", "field-notes", "L1", "Very soft eighth notes on the root, velocity 0.2.",
  "if (tick(1/2) > 0.5) {\n  note(deg(0), 0.2, 1/4)\n}\n",
  {"rms_range": [-60, -33], "min_onsets": 3})
T("nt_05", "sound", "field-notes", "L2", "A 3-against-8 euclidean rhythm on the root in sixteenths, with a `hits` knob (1..8, default 3).",
  "param float hits = 3 [1, 8]\nstate float step = 0\nif (tick(1/4) > 0.5) {\n  on = floor((step + 1) * hits / 8 + 0.001) - floor(step * hits / 8 + 0.001)\n  note(deg(0), 0.9 * on, 1/8)\n  step = (step + 1) % 8\n}\n",
  {"param_default": {"hits": 3}})
T("nt_06", "sound", "field-notes", "L2", "Play a three-note chord (root, third, fifth degrees) every two beats.",
  "if (tick(2) > 0.5) {\n  note(deg(0), 0.7, 1)\n  note(deg(2), 0.7, 1)\n  note(deg(4), 0.7, 1)\n}\n",
  {"max_onsets": 3, "must_contain": ["deg(2)", "deg(4)"]})

T("eq_01", "sound", "equation", "L0", "Equation for a plain triangle wave.",
  "1 - 4*abs(x - 0.5)\n", {"must_not_contain": ["out ="], "contains_any": ["abs", "asin", "acos"]})
T("eq_02", "sound", "equation", "L0", "Equation for a square wave.",
  "if(x < 0.5, 1, -1)\n", {"must_not_contain": ["out ="], "contains_any": ["if(", "if (", "sign(", "step(", "<", ">", "floor(", "round("]})
T("eq_03", "sound", "equation", "L1", "Sine plus its second harmonic at a third of the level.",
  "sin(2*pi*x) + 0.33*sin(4*pi*x)\n", {"must_not_contain": ["out ="], "must_contain": ["4*pi"]})
T("eq_04", "sound", "equation", "L1", "A sine one octave up, nothing else.",
  "sin(4*pi*x)\n", {"must_not_contain": ["out ="], "loudest_band_range": [420, 1400]})
T("eq_05", "sound", "equation", "L1", "Additive organ: first three odd harmonics at 1, 1/3 and 1/5.",
  "sin(2*pi*x) + sin(6*pi*x)/3 + sin(10*pi*x)/5\n", {"must_not_contain": ["out ="], "must_contain": ["6*pi", "10*pi"]})
T("eq_06", "sound", "equation", "L2", "A sine whose brightness is controlled by `a`: blend from pure sine at a=0 toward a saw at a=1.",
  "(1 - a)*sin(2*pi*x) + a*(2*x - 1)\n", {"must_not_contain": ["out ="], "must_contain": ["a"]})

# ============================================================================ visual (25)

T("px_01", "visual", "field-pixel", "L0", "Fill the screen with solid deep blue.",
  "col = vec3(0.08, 0.18, 0.75)\n", {"hue_range": [205, 250], "has_detail": False})
T("px_02", "visual", "field-pixel", "L0", "Dark at the bottom fading to white at the top.",
  "col = vec3(uv.y)\n", {"brighter_side": "top"})
T("px_03", "visual", "field-pixel", "L0", "Bright on the left, fading to black on the right.",
  "col = vec3(1.0 - uv.x)\n", {"brighter_side": "left"})
T("px_04", "visual", "field-pixel", "L1", "A glowing white dot in the middle on black, round even if the frame is wide.",
  "p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5)\nd = length(p)\ncol = vec3(smoothstep(0.25, 0.0, d))\n",
  {"center_brighter": True, "max_saturation": 0.15})
T("px_05", "visual", "field-pixel", "L1", "Green and black vertical stripes, eight of them across.",
  "s = step(0.5, fract(uv.x * 8.0))\ncol = vec3(0.1, 0.85, 0.3) * s\n", {"hue_range": [100, 160]})
T("px_06", "visual", "field-pixel", "L1", "Checkerboard in orange and black, 6 squares across.",
  "c = (floor(uv.x * 6.0) + floor(uv.y * 6.0)) % 2.0\ncol = vec3(1.0, 0.5, 0.1) * c\n",
  {"hue_range": [15, 45]})
T("px_07", "visual", "field-pixel", "L1", "Purple radial vignette: bright purple centre, dark edges.",
  "p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5)\nv = 1.0 - smoothstep(0.1, 0.7, length(p))\ncol = vec3(0.6, 0.2, 0.9) * v\n",
  {"center_brighter": True, "hue_range": [260, 300]})
T("px_08", "visual", "field-pixel", "L2", "Concentric rings in cyan that slowly move outward over time.",
  "p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5)\nr = 0.5 + 0.5 * sin(length(p) * 40.0 - t * 3.0)\ncol = vec3(0.1, 0.8, 0.9) * r\n",
  {"hue_range": [170, 200], "motion_changes": True})
T("px_09", "visual", "field-pixel", "L2", "A `hue` knob (0..1, default 0.0 = red) that sets a flat colour at full saturation.",
  "param float hue = 0.0 [0, 1]\nk = vec3(0.0, 0.6667, 0.3333)\nc = clamp(abs(fract(vec3(hue) + k) * 6.0 - 3.0) - 1.0, 0.0, 1.0)\ncol = c\n",
  {"param_default": {"hue": 0.0}, "hue_range": [340, 20], "has_detail": False})

T("sk_01", "visual", "sketch", "L0", "Black background with one big yellow square in the middle.",
  "function draw(t) {\n  background(0);\n  noStroke();\n  fill(1, 0.9, 0.1);\n  rect(width * 0.3, height * 0.3, width * 0.4, height * 0.4);\n}\n",
  {"center_brighter": True, "hue_range": [45, 70]})
T("sk_02", "visual", "sketch", "L0", "A small red circle near the top of the frame on black.",
  "function draw(t) {\n  background(0);\n  noStroke();\n  fill(0.95, 0.1, 0.1);\n  circle(width / 2, height * 0.2, min(width, height) * 0.45);\n}\n",
  {"brighter_side": "top", "hue_range": [345, 15]})
T("sk_03", "visual", "sketch", "L1", "Ten white horizontal lines evenly spaced on black.",
  "function draw(t) {\n  background(0);\n  stroke(1);\n  strokeWeight(3);\n  for (let k = 0; k < 10; k++) {\n    const y = (k + 0.5) * height / 10;\n    line(0, y, width, y);\n  }\n}\n",
  {"coverage_range": [0.05, 0.5], "max_coloured_fraction": 0.05})
T("sk_04", "visual", "sketch", "L1", "A green circle that moves left to right across the frame over time.",
  "function draw(t) {\n  background(0.02);\n  noStroke();\n  fill(0.2, 0.9, 0.3);\n  const x = (t * 0.4 % 1) * width;\n  circle(x, height / 2, min(width, height) * 0.4);\n}\n",
  {"motion_changes": True, "hue_range": [110, 150]})
T("sk_05", "visual", "sketch", "L1", "A grid of 5 by 5 blue dots.",
  "function draw(t) {\n  background(0);\n  noStroke();\n  fill(0.2, 0.4, 1.0);\n  for (let i = 0; i < 5; i++) for (let j = 0; j < 5; j++) {\n    circle((i + 0.5) * width / 5, (j + 0.5) * height / 5, width / 10);\n  }\n}\n",
  {"hue_range": [210, 240], "coverage_range": [0.15, 0.5]})
T("sk_06", "visual", "sketch", "L2", "A ring of 12 orange circles around the centre, slowly rotating.",
  "function draw(t) {\n  background(0);\n  noStroke();\n  fill(1, 0.55, 0.1);\n  translate(width / 2, height / 2);\n  rotate(t * 0.5);\n  for (let k = 0; k < 12; k++) {\n    const a = k * TAU / 12;\n    circle(cos(a) * width * 0.35, sin(a) * width * 0.35, width * 0.12);\n  }\n}\n",
  {"hue_range": [20, 45], "motion_changes": True})

T("fm_01", "visual", "formula", "L0", "A solid teal disc of radius 0.3 on black.",
  "float d = sdCircle(p, 0.3);\nfloat m = step(d, 0.0);\nreturn vec4(vec3(0.1, 0.7, 0.65) * m, 1.0);\n",
  {"center_brighter": True, "hue_range": [165, 185]})
T("fm_02", "visual", "formula", "L1", "A thin white ring of radius 0.35 on black.",
  "float d = abs(sdCircle(p, 0.35));\nfloat m = smoothstep(0.02, 0.0, d);\nreturn vec4(vec3(m), 1.0);\n",
  {"coverage_range": [0.02, 0.3], "max_saturation": 0.15})
T("fm_03", "visual", "formula", "L1", "A horizontal gradient from magenta on the left to black on the right.",
  "return vec4(vec3(0.9, 0.1, 0.8) * (1.0 - uv.x), 1.0);\n",
  {"brighter_side": "left", "hue_range": [290, 320]})
T("fm_04", "visual", "formula", "L2", "A pulsing red disc: radius breathes between 0.2 and 0.35 over time.",
  "float r = 0.275 + 0.075 * sin(t * 2.0);\nfloat m = smoothstep(0.01, -0.01, sdCircle(p, r));\nreturn vec4(vec3(0.9, 0.1, 0.1) * m, 1.0);\n",
  {"motion_changes": True, "hue_range": [350, 10]})
T("fm_05", "visual", "formula", "L2", "Soft amber glow that falls off from the centre.",
  "float g = exp(-length(p) * 4.0);\nreturn vec4(vec3(1.0, 0.7, 0.2) * g, 1.0);\n",
  {"center_brighter": True, "hue_range": [30, 50]})
T("fm_06", "visual", "formula", "L1", "A solid yellow square of half-width 0.25 in the centre, black around it.",
  "vec2 q = abs(p) - vec2(0.25);\nfloat d = length(max(q, 0.0)) + min(max(q.x, q.y), 0.0);\nfloat m = step(d, 0.0);\nreturn vec4(vec3(1.0, 0.9, 0.1) * m, 1.0);\n",
  {"center_brighter": True, "hue_range": [45, 70]})
T("fm_07", "visual", "formula", "L2", "Bright at the top of the frame fading to black at the bottom, in green.",
  "return vec4(vec3(0.2, 0.9, 0.3) * uv.y, 1.0);\n",
  {"brighter_side": "top", "hue_range": [110, 150]})

T("px_10", "visual", "field-pixel", "L0", "Make the whole frame solid red.",
  "col = vec3(0.9, 0.05, 0.05)\n", {"hue_range": [345, 15], "has_detail": False})
T("px_11", "visual", "field-pixel", "L1", "A red disc on the right side of the frame, black elsewhere.",
  "p = vec2((uv.x - 0.75) * aspect, uv.y - 0.5)\ncol = vec3(0.95, 0.1, 0.1) * step(length(p), 0.18)\n",
  {"brighter_side": "right", "hue_range": [345, 15]})
T("px_12", "visual", "field-pixel", "L2", "White horizontal stripes on black, with a `bands` knob for how many (2..20, default 6).",
  "param float bands = 6 [2, 20]\ns = step(0.5, fract(uv.y * bands))\ncol = vec3(s)\n",
  {"param_default": {"bands": 6}, "max_coloured_fraction": 0.05})

# ============================================================================ 3d (25)

T("s3_01", "3d", "sketch3d", "L0", "A single red sphere in the middle.",
  "function draw(t) {\n  fill(0.9, 0.1, 0.1);\n  sphere(0.8, 32);\n}\n",
  {"center_brighter": True, "hue_range": [345, 15]})
T("s3_02", "3d", "sketch3d", "L0", "A green cube slowly spinning.",
  "function draw(t) {\n  rotateY(t * 0.8);\n  rotateX(t * 0.3);\n  fill(0.2, 0.8, 0.3);\n  box(1, 1, 1);\n}\n",
  {"hue_range": [110, 150], "motion_changes": True})
T("s3_03", "3d", "sketch3d", "L1", "Three blue boxes in a row from left to right.",
  "function draw(t) {\n  fill(0.15, 0.35, 0.95);\n  for (let k = -1; k <= 1; k++) {\n    push();\n    translate(k * 1.2, 0, 0);\n    box(0.6, 0.6, 0.6);\n    pop();\n  }\n}\n",
  {"hue_range": [210, 240], "coverage_range": [0.08, 0.6]})
T("s3_04", "3d", "sketch3d", "L1", "A yellow torus lying flat, tilted so we see it from slightly above.",
  "function draw(t) {\n  rotateX(1.1);\n  fill(1.0, 0.85, 0.1);\n  torus(0.8, 0.25, 32, 16);\n}\n",
  {"hue_range": [40, 65]})
T("s3_05", "3d", "sketch3d", "L1", "A small orange sphere sitting high in the frame, above the centre.",
  "function draw(t) {\n  translate(0, 1.0, 0);\n  fill(1.0, 0.5, 0.1);\n  sphere(0.4, 24);\n}\n",
  {"brighter_side": "top", "hue_range": [15, 40]})
T("s3_06", "3d", "sketch3d", "L1", "A purple cylinder standing upright.",
  "function draw(t) {\n  fill(0.55, 0.2, 0.85);\n  cylinder(0.4, 1.6, 32);\n}\n",
  {"hue_range": [260, 300]})
T("s3_07", "3d", "sketch3d", "L2", "A ring of 8 white spheres around the centre that rotates over time.",
  "function draw(t) {\n  rotateZ(t * 0.6);\n  fill(0.95, 0.95, 0.95);\n  for (let k = 0; k < 8; k++) {\n    const a = k * TAU / 8;\n    push();\n    translate(cos(a) * 1.2, sin(a) * 1.2, 0);\n    sphere(0.2, 16);\n    pop();\n  }\n}\n",
  {"motion_changes": True, "max_coloured_fraction": 0.06})
T("s3_08", "3d", "sketch3d", "L2", "A staircase of 5 cyan boxes rising to the right.",
  "function draw(t) {\n  fill(0.1, 0.8, 0.9);\n  for (let k = 0; k < 5; k++) {\n    push();\n    translate((k - 2) * 0.5, (k - 2) * 0.35, 0);\n    box(0.45, 0.3, 0.45);\n    pop();\n  }\n}\n",
  {"hue_range": [175, 200]})
T("s3_09", "3d", "sketch3d", "L2", "A pink cone pointing up with a `height` knob (0.5..3, default 1.5).",
  "param(\"height\", 1.5, 0.5, 3);\nfunction draw(t) {\n  fill(1.0, 0.4, 0.7);\n  cone(0.5, height, 32);\n}\n",
  {"hue_range": [310, 345], "must_contain": ["param(\"height\", 1.5"]})

T("pr_01", "3d", "field-primitive", "L0", "A flat 2 by 2 square facing the camera, coloured green.",
  "x = (uv.x - 0.5) * 2.0\ny = (uv.y - 0.5) * 2.0\nP = vec3(x, y, 0.0)\nN = vec3(0.0, 0.0, 1.0)\nCd = vec3(0.3, 0.8, 0.35)\n",
  {"hue_range": [100, 170]})
T("pr_02", "3d", "field-primitive", "L1", "A unit sphere built from uv with outward normals, coloured red.",
  "th = uv.x * 6.283185\nph = uv.y * 3.141593\nP = vec3(sin(ph) * cos(th), cos(ph), sin(ph) * sin(th))\nN = normalize(P)\nCd = vec3(0.9, 0.15, 0.1)\n",
  {"center_brighter": True, "hue_range": [350, 15]})
T("pr_03", "3d", "field-primitive", "L1", "A vertical cylinder wall of radius 0.6 and height 1.5, blue.",
  "a = uv.x * 6.283185\nP = vec3(0.6 * cos(a), (uv.y - 0.5) * 1.5, 0.6 * sin(a))\nN = vec3(cos(a), 0.0, sin(a))\nCd = vec3(0.2, 0.35, 0.9)\n",
  {"hue_range": [215, 240]})
T("pr_04", "3d", "field-primitive", "L1", "A wavy sheet: a plane whose height is a sine of x, coloured orange.",
  "x = (uv.x - 0.5) * 2.5\nz = (uv.y - 0.5) * 2.5\ny = 0.2 * sin(x * 4.0)\nP = vec3(x, y, z)\nN = normalize(vec3(-0.8 * cos(x * 4.0), 1.0, 0.0))\nCd = vec3(1.0, 0.55, 0.15)\n",
  {"hue_range": [20, 45]})
T("pr_05", "3d", "field-primitive", "L2", "A torus (ring radius 0.8, tube 0.25) from uv, gold coloured.",
  "a = uv.x * 6.283185\nb = uv.y * 6.283185\nc = vec3(cos(a), 0.0, sin(a))\nn = vec3(cos(a) * cos(b), sin(b), sin(a) * cos(b))\nP = c * 0.8 + n * 0.25\nN = n\nCd = vec3(0.95, 0.75, 0.2)\n",
  {"hue_range": [35, 55]})
T("pr_06", "3d", "field-primitive", "L2", "A cone of height 1.5 and base radius 0.7, teal, normals pointing outward.",
  "a = uv.x * 6.283185\nh = uv.y\nr = 0.7 * (1.0 - h)\nP = vec3(r * cos(a), h * 1.5 - 0.75, r * sin(a))\nN = normalize(vec3(cos(a) * 1.5, 0.7, sin(a) * 1.5))\nCd = vec3(0.1, 0.7, 0.65)\n",
  {"hue_range": [160, 200]})
T("pr_07", "3d", "field-primitive", "L2", "A sphere coloured by height: blue at the bottom fading to white at the top.",
  "th = uv.x * 6.283185\nph = uv.y * 3.141593\nP = vec3(sin(ph) * cos(th), cos(ph), sin(ph) * sin(th))\nN = normalize(P)\nk = P.y * 0.5 + 0.5\nCd = mix(vec3(0.1, 0.2, 0.9), vec3(1.0, 1.0, 1.0), k)\n",
  {"brighter_side": "top", "hue_range": [205, 250]})

T("md_01", "3d", "field-modifier", "L0", "Make the whole mesh red.",
  "Cd = vec3(0.9, 0.1, 0.1)\n", {"hue_range": [345, 15]})
T("md_02", "3d", "field-modifier", "L0", "Scale the mesh up to twice its size.",
  "P *= 2.0\n", {"coverage_range": [0.2, 1.0]})
T("md_03", "3d", "field-modifier", "L0", "Squash the mesh to a quarter of its height.",
  "P.y *= 0.25\n", {"coverage_range": [0.0, 0.08]})
T("md_04", "3d", "field-modifier", "L1", "Move the mesh up by 0.8 units.",
  "P.y += 0.8\n", {"brighter_side": "top", "coverage_range": [0.06, 0.25]})
T("md_05", "3d", "field-modifier", "L1", "Colour the mesh by height: dark at the bottom, bright yellow at the top.",
  "k = clamp(P.y + 0.5, 0.0, 1.0)\nCd = vec3(1.0, 0.9, 0.2) * k\n", {"hue_range": [40, 65]})
T("md_06", "3d", "field-modifier", "L1", "Push every point outward along its normal by 0.15.",
  "P += N * 0.15\n", {"must_contain": ["N"]})
T("md_07", "3d", "field-modifier", "L2", "A ripple that travels over time: offset P.y by a sine of the distance from the centre minus time.",
  "r = length(vec2(P.x, P.z))\nP.y += 0.15 * sin(r * 10.0 - t * 3.0)\n", {"motion_changes": True})
T("md_08", "3d", "field-modifier", "L2", "Twist the mesh around the Y axis, more twist higher up.",
  "a = P.y * 2.0\nc = cos(a)\ns = sin(a)\nx = P.x * c - P.z * s\nz = P.x * s + P.z * c\nP.x = x\nP.z = z\n",
  {"must_contain": ["cos", "sin"]})
T("md_09", "3d", "field-modifier", "L2", "Colour the left half of the mesh blue and the right half orange.",
  "Cd = if(P.x < 0.0, vec3(0.1, 0.3, 0.95), vec3(1.0, 0.5, 0.1))\n", {"must_contain": ["P.x"], "min_saturation": 0.05})

# ============================================================================ graph (25)

_SHAPE_OUT = """infinite-patch 1
node 1 Source Shape
  id shape
  i shapeType Circle
  f size 0.4
  c fillColor 0.9 0.4 0.2
end
node 2 Utility Output
  id out
end
cable out 0 shape
"""
_SYNTH_OUT = """infinite-patch 1
node 1 Notes Random Note Generator
  id notes
end
node 2 Synths Oscillator
  id osc
  f volume 0.6
end
node 3 Utility Audio Out
  id spk
end
note osc 0 notes
aud spk 0 osc
"""
_NOISE_BLUR = """infinite-patch 1
node 1 Source Noise
  id noise
  f scale 6
end
node 2 Effects gaussianblur
  id blur
  f uRadius 2
end
node 3 Utility Output
  id out
end
cable blur 0 noise
cable out 0 blur
"""

T("inf_01", "graph", "inf", "L0", "Patch: a white triangle shape shown on the output.",
  "infinite-patch 1\nnode 1 Source Shape\n  id shape\n  i shapeType Triangle\n  c fillColor 1 1 1\nend\nnode 2 Utility Output\n  id out\nend\ncable out 0 shape\n",
  {"non_black": True, "has_nodes": ["Shape", "Output"], "has_wire": [["Shape", "Output"]], "param_equals": {"Shape.shapeType": "Triangle"}})
T("inf_02", "graph", "inf", "L0", "Patch: an Oscillator playing random notes out of the speakers.",
  _SYNTH_OUT, {"audible": True, "has_nodes": ["Oscillator", "Audio Out"], "has_wire": [["Oscillator", "Audio Out"]]})
T("inf_03", "graph", "inf", "L0", "Patch: Noise straight to the output, scale 12.",
  "infinite-patch 1\nnode 1 Source Noise\n  id noise\n  f scale 12\nend\nnode 2 Utility Output\n  id out\nend\ncable out 0 noise\n",
  {"non_black": True, "has_wire": [["Noise", "Output"]], "param_equals": {"Noise.scale": 12}})
T("inf_04", "graph", "inf", "L1", "Patch: a blue circle with bloom on it, then the output.",
  "infinite-patch 1\nnode 1 Source Shape\n  id shape\n  i shapeType Circle\n  c fillColor 0.2 0.4 1\nend\nnode 2 Effects bloom\n  id glow\nend\nnode 3 Utility Output\n  id out\nend\ncable glow 0 shape\ncable out 0 glow\n",
  {"non_black": True, "has_wire": [["Shape", "bloom"], ["bloom", "Output"]], "hue_range": [205, 240]})
T("inf_05", "graph", "inf", "L1", "Patch: random notes into an Oscillator, through a Reverb with mix 0.5, to the speakers.",
  "infinite-patch 1\nnode 1 Notes Random Note Generator\n  id notes\nend\nnode 2 Synths Oscillator\n  id osc\n  f volume 0.6\nend\nnode 3 AudioEffects Reverb\n  id verb\n  f mix 0.5\nend\nnode 4 Utility Audio Out\n  id spk\nend\nnote osc 0 notes\naud verb 0 osc\naud spk 0 verb\n",
  {"audible": True, "has_wire": [["Oscillator", "Reverb"], ["Reverb", "Audio Out"]], "param_equals": {"Reverb.mix": 0.5}})
T("inf_06", "graph", "inf", "L1", "Patch: Noise through a pixelate effect with 24-pixel blocks to the output.",
  "infinite-patch 1\nnode 1 Source Noise\n  id noise\nend\nnode 2 Effects pixelate\n  id px\n  f uBlockSize 24\nend\nnode 3 Utility Output\n  id out\nend\ncable px 0 noise\ncable out 0 px\n",
  {"non_black": True, "has_wire": [["Noise", "pixelate"], ["pixelate", "Output"]], "param_equals": {"pixelate.uBlockSize": 24}})
T("inf_07", "graph", "inf", "L1", "Patch: an orange hexagon run through a kaleidoscope with 8 segments.",
  "infinite-patch 1\nnode 1 Source Shape\n  id shape\n  i shapeType Hexagon\n  f posX 0.35\n  c fillColor 1 0.5 0.1\nend\nnode 2 Effects kaleidoscope\n  id kal\n  f uSegments 8\nend\nnode 3 Utility Output\n  id out\nend\ncable kal 0 shape\ncable out 0 kal\n",
  {"non_black": True, "has_wire": [["Shape", "kaleidoscope"], ["kaleidoscope", "Output"]], "param_equals": {"kaleidoscope.uSegments": 8, "Shape.shapeType": "Hexagon"}})
T("inf_08", "graph", "inf", "L1", "Patch: the word HELLO in white text on the output.",
  "infinite-patch 1\nnode 1 Source Text\n  id txt\n  s text HELLO\nend\nnode 2 Utility Output\n  id out\nend\ncable out 0 txt\n",
  {"non_black": True, "has_wire": [["Text", "Output"]], "param_equals": {"Text.text": "HELLO"}})
T("inf_09", "graph", "inf", "L1", "Patch: an Oscillator through an Audio Filter set to 400 Hz into the speakers, played by random notes.",
  "infinite-patch 1\nnode 1 Notes Random Note Generator\n  id notes\nend\nnode 2 Synths Oscillator\n  id osc\n  f volume 0.6\nend\nnode 3 AudioEffects Audio Filter\n  id lp\n  f freq 400\nend\nnode 4 Utility Audio Out\n  id spk\nend\nnote osc 0 notes\naud lp 0 osc\naud spk 0 lp\n",
  {"audible": True, "has_wire": [["Oscillator", "Audio Filter"], ["Audio Filter", "Audio Out"]], "param_equals": {"Audio Filter.freq": 400}})
T("inf_10", "graph", "inf", "L2", "Patch: blend a red square over Noise with the Blend node at mix 0.5, then output.",
  "infinite-patch 1\nnode 1 Source Noise\n  id noise\nend\nnode 2 Source Shape\n  id sq\n  i shapeType Rectangle\n  c fillColor 1 0.1 0.1\nend\nnode 3 Compositing Blend\n  id mixer\n  f mix 0.5\nend\nnode 4 Utility Output\n  id out\nend\ncable mixer 0 noise\ncable mixer 1 sq\ncable out 0 mixer\n",
  {"non_black": True, "has_wire": [["Noise", "Blend"], ["Shape", "Blend"], ["Blend", "Output"]], "param_equals": {"Blend.mix": 0.5}})
T("inf_11", "graph", "inf", "L2", "Patch: a shape whose width is moved by an LFO, then output.",
  "infinite-patch 1\nnode 1 Modulators LFO\n  id lfo\nend\nnode 2 Source Shape\n  id shape\n  c fillColor 1 1 1\nend\nnode 3 Utility Output\n  id out\nend\ncable out 0 shape\nmod shape sizeX lfo 0 0 1 0.5\n",
  {"non_black": True, "has_nodes": ["LFO", "Shape", "Output"], "must_contain": ["mod "], "contains_any": ["sizeX", "width"]})
T("inf_12", "graph", "inf", "L2", "Patch: a sphere with a red material rendered by Render 3D to the output.",
  "infinite-patch 1\nnode 1 3D Sphere\n  id ball\nend\nnode 2 3D Material\n  id mat\n  c color 0.9 0.1 0.1\nend\nnode 3 3D Render 3D\n  id view\nend\nnode 4 Utility Output\n  id out\nend\ngeo mat 0 ball\ngeo view 0 mat\ncable out 0 view\n",
  {"non_black": True, "has_wire": [["Sphere", "Material"], ["Material", "Render 3D"], ["Render 3D", "Output"]], "hue_range": [345, 20]})
T("inf_13", "graph", "inf", "L2", "Patch: Noise, then threshold at 0.5, then invert, to the output.",
  "infinite-patch 1\nnode 1 Source Noise\n  id noise\nend\nnode 2 Compositing threshold\n  id th\n  f uThreshold 0.5\nend\nnode 3 Compositing invert\n  id inv\nend\nnode 4 Utility Output\n  id out\nend\ncable th 0 noise\ncable inv 0 th\ncable out 0 inv\n",
  {"non_black": True, "has_wire": [["Noise", "threshold"], ["threshold", "invert"], ["invert", "Output"]]})
T("inf_14", "graph", "inf", "L2", "Patch: random notes into an Oscillator, then a Delay with feedback 50 and a Reverb, to the speakers.",
  "infinite-patch 1\nnode 1 Notes Random Note Generator\n  id notes\nend\nnode 2 Synths Oscillator\n  id osc\n  f volume 0.6\nend\nnode 3 AudioEffects Delay\n  id dly\n  f feedback 50\nend\nnode 4 AudioEffects Reverb\n  id verb\nend\nnode 5 Utility Audio Out\n  id spk\nend\nnote osc 0 notes\naud dly 0 osc\naud verb 0 dly\naud spk 0 verb\n",
  {"audible": True, "has_wire": [["Oscillator", "Delay"], ["Delay", "Reverb"], ["Reverb", "Audio Out"]], "param_equals": {"Delay.feedback": 50}})
T("inf_15", "graph", "inf", "L2", "Patch: a green circle through halftone with scale 40, then output.",
  "infinite-patch 1\nnode 1 Source Shape\n  id shape\n  i shapeType Circle\n  f size 0.6\n  c fillColor 0.2 0.9 0.3\nend\nnode 2 Effects halftone\n  id ht\n  f uScale 40\nend\nnode 3 Utility Output\n  id out\nend\ncable ht 0 shape\ncable out 0 ht\n",
  {"non_black": True, "has_wire": [["Shape", "halftone"], ["halftone", "Output"]], "param_equals": {"halftone.uScale": 40}})

T("pp_01", "graph", "propose", "L0", "Make the shape green.",
  '[{"method": "set", "params": {"node": "shape", "key": "fillColor", "value": [0.2, 0.9, 0.3]}}]',
  {"non_black": True, "hue_range": [110, 150]}, start=_SHAPE_OUT)
T("pp_02", "graph", "propose", "L0", "Make the shape bigger, size 0.7.",
  '[{"method": "set", "params": {"node": "shape", "key": "size", "value": 0.7}}]',
  {"non_black": True, "param_equals": {"shape.size": 0.7}}, start=_SHAPE_OUT)
T("pp_03", "graph", "propose", "L1", "Add a gaussian blur between the shape and the output.",
  '[{"method": "add", "params": {"type": "gaussianblur", "id": "blur"}}, {"method": "connect", "params": {"src": "shape", "dst": "blur", "dst_slot": "0"}}, {"method": "connect", "params": {"src": "blur", "dst": "out", "dst_slot": "0"}}]',
  {"non_black": True, "has_wire": [["Shape", "gaussianblur"], ["gaussianblur", "Output"]]}, start=_SHAPE_OUT)
T("pp_04", "graph", "propose", "L1", "Put a Reverb between the oscillator and the speakers.",
  '[{"method": "add", "params": {"type": "Reverb", "id": "verb"}}, {"method": "connect", "params": {"src": "osc", "dst": "verb", "dst_slot": "0"}}, {"method": "connect", "params": {"src": "verb", "dst": "spk", "dst_slot": "0"}}]',
  {"audible": True, "has_wire": [["Oscillator", "Reverb"], ["Reverb", "Audio Out"]]}, start=_SYNTH_OUT)
T("pp_05", "graph", "propose", "L1", "Blur more: set the blur radius to 10.",
  '[{"method": "set", "params": {"node": "blur", "key": "uRadius", "value": 10}}]',
  {"non_black": True, "param_equals": {"blur.uRadius": 10}}, start=_NOISE_BLUR)
T("pp_06", "graph", "propose", "L1", "Turn the oscillator down to volume 0.2.",
  '[{"method": "set", "params": {"node": "osc", "key": "volume", "value": 0.2}}]',
  {"audible": True, "param_equals": {"osc.volume": 0.2}}, start=_SYNTH_OUT)
T("pp_07", "graph", "propose", "L2", "Replace the blur with a pixelate effect (block size 16).",
  '[{"method": "remove", "params": {"node": "blur"}}, {"method": "add", "params": {"type": "pixelate", "id": "px", "params": {"uBlockSize": 16}}}, {"method": "connect", "params": {"src": "noise", "dst": "px", "dst_slot": "0"}}, {"method": "connect", "params": {"src": "px", "dst": "out", "dst_slot": "0"}}]',
  {"non_black": True, "has_wire": [["Noise", "pixelate"], ["pixelate", "Output"]], "param_equals": {"pixelate.uBlockSize": 16}}, start=_NOISE_BLUR)
T("pp_08", "graph", "propose", "L2", "Add a Delay after the oscillator and then a Reverb after the delay, before the speakers.",
  '[{"method": "add", "params": {"type": "Delay", "id": "dly"}}, {"method": "add", "params": {"type": "Reverb", "id": "verb"}}, {"method": "connect", "params": {"src": "osc", "dst": "dly", "dst_slot": "0"}}, {"method": "connect", "params": {"src": "dly", "dst": "verb", "dst_slot": "0"}}, {"method": "connect", "params": {"src": "verb", "dst": "spk", "dst_slot": "0"}}]',
  {"audible": True, "has_wire": [["Oscillator", "Delay"], ["Delay", "Reverb"], ["Reverb", "Audio Out"]]}, start=_SYNTH_OUT)
T("pp_09", "graph", "propose", "L2", "Make the shape a star and move it to the left side of the frame.",
  '[{"method": "set", "params": {"node": "shape", "key": "shapeType", "value": "Star"}}, {"method": "set", "params": {"node": "shape", "key": "posX", "value": 0.25}}]',
  {"non_black": True, "param_equals": {"shape.shapeType": "Star"}, "brighter_side": "left"}, start=_SHAPE_OUT)
T("pp_10", "graph", "propose", "L2", "Add an invert after the blur so the picture is negative.",
  '[{"method": "add", "params": {"type": "invert", "id": "inv"}}, {"method": "connect", "params": {"src": "blur", "dst": "inv", "dst_slot": "0"}}, {"method": "connect", "params": {"src": "inv", "dst": "out", "dst_slot": "0"}}]',
  {"non_black": True, "has_wire": [["gaussianblur", "invert"], ["invert", "Output"]]}, start=_NOISE_BLUR)

# ============================================================================ real (20)
# Cut-down chains from the owner's own patches (Desktop/nov15.inf, Desktop/nov25.inf,
# Downloads/nov 7 9-20.inf), with the owner's parameter values. Image Source and Piano Roll
# inputs are replaced by Noise and Random Note Generator so the chains render headless.

_R_NOV15_FX = """infinite-patch 1
node 1 Source Noise
  id src
  f scale 4
end
node 2 Compositing threshold
  id th
  f uThreshold 0.248358339
end
node 3 Compositing invert
  id inv
end
node 4 Effects bloom
  id glow
  f uThreshold 0.516157269
  f uIntensity 0
end
node 5 Compositing gradientmap
  id grad
  c uShadowColor 0.32235688 0.0793300569 0.808411241
  c uHighlightColor 0.399999976 1 0.495327115
  f uMix 0.558671832
end
node 6 Utility Output
  id out
end
cable th 0 src
cable inv 0 th
cable glow 0 inv
cable grad 0 glow
cable out 0 grad
"""
_R_NOV15_LENS = """infinite-patch 1
node 1 Source Shape
  id flower
  i shapeType Star
  f size 0.6
  c fillColor 0.35 0.45 0.95
end
node 2 Effects lensdistortion
  id lens
  f uBarrel -0.184678048
  f uChroma 2.75963283
end
node 3 Compositing dither
  id dith
  f uMode 3
  f uLevels 2.62907505
end
node 4 Utility Output
  id out
end
cable lens 0 flower
cable dith 0 lens
cable out 0 dith
"""
_R_NOV25 = """infinite-patch 1
node 1 Source FieldPixel
  id field
  s code col = vec3(uv.x, uv.y, 0.5);
end
node 2 Effects gaussianblur
  id blur
  f uRadius 4.30000019
end
node 3 Effects bloom
  id glow
  f uIntensity 3.6400001
end
node 4 Utility Output
  id out
end
cable blur 0 field
cable glow 0 blur
cable out 0 glow
"""
_R_NOV7_STRING = """infinite-patch 1
node 1 Notes Random Note Generator
  id notes
end
node 2 Notes Note Filter
  id filt
  i scale 13
  f chance 50
end
node 3 Notes Note Stack
  id stack
  i semi0 -12
  b enabled0 1
  i semi1 7
  b enabled1 1
end
node 4 Synths String
  id str
  i exciter 2
  f position 0.275999367
  f tone 0.649999976
  f decay 0.991777062
  f body 0.699999988
end
node 5 AudioEffects Reverb
  id verb
  f mix 0.744999588
  f size 0.754999757
  f decay 4.92271471
  f analog 1
end
node 6 Utility Audio Out
  id spk
end
note filt 0 notes
note stack 0 filt
note str 0 stack
aud verb 0 str
aud spk 0 verb
"""
_R_NOV7_PIANO = """infinite-patch 1
node 1 Notes Random Note Generator
  id notes
end
node 2 Synths Piano
  id piano
  f volume 0.800000012
end
node 3 AudioEffects Delay
  id dly
  f mix 0.400000006
  f bounce 1
  f rateDiv 6
  f feedback 70
  f tone -0.400000006
end
node 4 AudioEffects Reverb
  id room
  f mix 0.400000006
  f size 1
  f decay 8
  f damping 0.25
  f predelay 60
end
node 5 Utility Audio Out
  id spk
end
note piano 0 notes
aud dly 0 piano
aud room 0 dly
aud spk 0 room
"""

S = "real"
T("re_01", S, "propose", "L0", "In my threshold patch, lower the threshold to 0.15 so more of the noise shows.",
  '[{"method": "set", "params": {"node": "th", "key": "uThreshold", "value": 0.15}}]',
  {"non_black": True, "param_equals": {"th.uThreshold": 0.15}}, start=_R_NOV15_FX, source="owner:nov15")
T("re_02", S, "propose", "L1", "Turn the bloom on: intensity 1.5.",
  '[{"method": "set", "params": {"node": "glow", "key": "uIntensity", "value": 1.5}}]',
  {"non_black": True, "param_equals": {"glow.uIntensity": 1.5}}, start=_R_NOV15_FX, source="owner:nov15")
T("re_03", S, "propose", "L1", "Make the gradient map fully applied (mix 1) and change the highlight to warm orange.",
  '[{"method": "set", "params": {"node": "grad", "key": "uMix", "value": 1}}, {"method": "set", "params": {"node": "grad", "key": "uHighlightColor", "value": [1.0, 0.55, 0.15]}}]',
  {"non_black": True, "param_equals": {"grad.uMix": 1, "grad.uHighlightColor": [1.0, 0.55, 0.15]}, "param_tol": 0.02}, start=_R_NOV15_FX, source="owner:nov15")
T("re_04", S, "propose", "L2", "Take the invert out of the chain; threshold should feed the bloom directly.",
  '[{"method": "remove", "params": {"node": "inv"}}, {"method": "connect", "params": {"src": "th", "dst": "glow", "dst_slot": "0"}}]',
  {"non_black": True, "has_wire": [["threshold", "bloom"]], "node_count_max": 5}, start=_R_NOV15_FX, source="owner:nov15")
T("re_05", S, "propose", "L0", "Fewer dither levels: set levels to 2.",
  '[{"method": "set", "params": {"node": "dith", "key": "uLevels", "value": 2}}]',
  {"non_black": True, "param_equals": {"dith.uLevels": 2}}, start=_R_NOV15_LENS, source="owner:nov15")
T("re_06", S, "propose", "L1", "Remove the chromatic fringe from the lens distortion (chroma 0) but keep the barrel.",
  '[{"method": "set", "params": {"node": "lens", "key": "uChroma", "value": 0}}]',
  {"non_black": True, "param_equals": {"lens.uChroma": 0, "lens.uBarrel": -0.184678048}}, start=_R_NOV15_LENS, source="owner:nov15")
T("re_07", S, "propose", "L1", "Make the star red.",
  '[{"method": "set", "params": {"node": "flower", "key": "fillColor", "value": [0.9, 0.1, 0.1]}}]',
  {"non_black": True, "hue_range": [340, 20]}, start=_R_NOV15_LENS, source="owner:nov15")
T("re_08", S, "propose", "L2", "Add a kaleidoscope with 6 segments right after the star, before the lens.",
  '[{"method": "add", "params": {"type": "kaleidoscope", "id": "kal", "params": {"uSegments": 6}}}, {"method": "connect", "params": {"src": "flower", "dst": "kal", "dst_slot": "0"}}, {"method": "connect", "params": {"src": "kal", "dst": "lens", "dst_slot": "0"}}]',
  {"non_black": True, "has_wire": [["Shape", "kaleidoscope"], ["kaleidoscope", "lensdistortion"]], "param_equals": {"kaleidoscope.uSegments": 6}}, start=_R_NOV15_LENS, source="owner:nov15")
T("re_09", S, "propose", "L0", "Less blur: radius 1.",
  '[{"method": "set", "params": {"node": "blur", "key": "uRadius", "value": 1}}]',
  {"non_black": True, "param_equals": {"blur.uRadius": 1}}, start=_R_NOV25, source="owner:nov25")
T("re_10", S, "propose", "L1", "Change the field pixel code so the picture is a plain red-to-black gradient from left to right.",
  '[{"method": "set", "params": {"node": "field", "key": "code", "value": "col = vec3(1.0 - uv.x, 0.0, 0.0);"}}]',
  {"non_black": True, "brighter_side": "left", "hue_range": [345, 15]}, start=_R_NOV25, source="owner:nov25")
T("re_11", S, "propose", "L1", "Bring the bloom down to intensity 1.",
  '[{"method": "set", "params": {"node": "glow", "key": "uIntensity", "value": 1}}]',
  {"non_black": True, "param_equals": {"glow.uIntensity": 1}}, start=_R_NOV25, source="owner:nov25")
T("re_12", S, "propose", "L2", "Add a pixelate (block size 12) between the blur and the bloom.",
  '[{"method": "add", "params": {"type": "pixelate", "id": "px", "params": {"uBlockSize": 12}}}, {"method": "connect", "params": {"src": "blur", "dst": "px", "dst_slot": "0"}}, {"method": "connect", "params": {"src": "px", "dst": "glow", "dst_slot": "0"}}]',
  {"non_black": True, "has_wire": [["gaussianblur", "pixelate"], ["pixelate", "bloom"]]}, start=_R_NOV25, source="owner:nov25")
T("re_13", S, "propose", "L0", "Make the string reverb drier: mix 0.3.",
  '[{"method": "set", "params": {"node": "verb", "key": "mix", "value": 0.3}}]',
  {"audible": True, "param_equals": {"verb.mix": 0.3}}, start=_R_NOV7_STRING, source="owner:nov7")
T("re_14", S, "propose", "L1", "Let every note through the note filter (chance 100).",
  '[{"method": "set", "params": {"node": "filt", "key": "chance", "value": 100}}]',
  {"audible": True, "param_equals": {"filt.chance": 100}}, start=_R_NOV7_STRING, source="owner:nov7")
T("re_15", S, "propose", "L1", "In the note stack, change the upper voice from a fifth (7) to an octave (12).",
  '[{"method": "set", "params": {"node": "stack", "key": "semi1", "value": 12}}]',
  {"audible": True, "param_equals": {"stack.semi1": 12, "stack.semi0": -12}}, start=_R_NOV7_STRING, source="owner:nov7")
T("re_16", S, "propose", "L2", "Add a Chorus between the string and the reverb.",
  '[{"method": "add", "params": {"type": "Chorus", "id": "cho"}}, {"method": "connect", "params": {"src": "str", "dst": "cho", "dst_slot": "0"}}, {"method": "connect", "params": {"src": "cho", "dst": "verb", "dst_slot": "0"}}]',
  {"audible": True, "has_wire": [["String", "Chorus"], ["Chorus", "Reverb"]]}, start=_R_NOV7_STRING, source="owner:nov7")
T("re_17", S, "propose", "L0", "Shorter echo tail: delay feedback 35.",
  '[{"method": "set", "params": {"node": "dly", "key": "feedback", "value": 35}}]',
  {"audible": True, "param_equals": {"dly.feedback": 35}}, start=_R_NOV7_PIANO, source="owner:nov7")
T("re_18", S, "propose", "L1", "Make the room smaller: reverb size 0.4 and decay 2.",
  '[{"method": "set", "params": {"node": "room", "key": "size", "value": 0.4}}, {"method": "set", "params": {"node": "room", "key": "decay", "value": 2}}]',
  {"audible": True, "param_equals": {"room.size": 0.4, "room.decay": 2}}, start=_R_NOV7_PIANO, source="owner:nov7")
T("re_19", S, "propose", "L2", "Skip the delay: piano straight into the reverb, and remove the delay node.",
  '[{"method": "remove", "params": {"node": "dly"}}, {"method": "connect", "params": {"src": "piano", "dst": "room", "dst_slot": "0"}}]',
  {"audible": True, "has_wire": [["Piano", "Reverb"]], "node_count_max": 4}, start=_R_NOV7_PIANO, source="owner:nov7")
T("re_20", S, "propose", "L2", "Add an Audio Filter at 1200 Hz after the reverb, before the speakers.",
  '[{"method": "add", "params": {"type": "Audio Filter", "id": "lp", "params": {"freq": 1200}}}, {"method": "connect", "params": {"src": "room", "dst": "lp", "dst_slot": "0"}}, {"method": "connect", "params": {"src": "lp", "dst": "spk", "dst_slot": "0"}}]',
  {"audible": True, "has_wire": [["Reverb", "Audio Filter"], ["Audio Filter", "Audio Out"]], "param_equals": {"Audio Filter.freq": 1200}}, start=_R_NOV7_PIANO, source="owner:nov7")


assert len(TASKS) == 120, len(TASKS)
assert len({t["id"] for t in TASKS}) == 120
