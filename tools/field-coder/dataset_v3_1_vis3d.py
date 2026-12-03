#!/usr/bin/env python3
"""Targeted v3.1 Visual + 3D dataset generator (hue, layout, coverage, motion verified).

Builds focused SFT splits for ONLY `visual` and `3d` (to retrain those two domain
adapters on 1.5B and 3B in ~20-30 min on Colab without touching `sound` or `graph`).

Every generated candidate is verified with headless `Infinite --frame` and checked
against its exact semantic predicates (`hue_range`, `brighter_side`, `center_brighter`,
`motion_changes`, `non_black`, `has_detail`), and 100% decontaminated against
`bench_v1`, `dev_v1`, and all 120 `bench_v3` tasks.

Writes `build/field-coder/data_v3_1_vis3d/{visual,3d}/{train,valid,test}.jsonl`
and packages `build/field-coder/field_coder_data_v3_1_vis3d.tar.gz`.

Infinite, by Naman Soni (n1m21n), https://infinitedevices.org
"""
from __future__ import annotations

import argparse
import hashlib
import json
import random
import sys
import tarfile
from pathlib import Path
from typing import Any, Dict, List, Optional, Set, Tuple

THIS_DIR = Path(__file__).resolve().parent
REPO_ROOT = THIS_DIR.parents[1]
if str(THIS_DIR) not in sys.path:
    sys.path.insert(0, str(THIS_DIR))

import dataset_gen  # noqa: E402
import dataset_v3_gen  # noqa: E402
import oracles  # noqa: E402
import prompts  # noqa: E402

OUT_DIR = REPO_ROOT / "build" / "field-coder" / "data_v3_1_vis3d"
TAR_PATH = REPO_ROOT / "build" / "field-coder" / "field_coder_data_v3_1_vis3d.tar.gz"
V3_DATA_DIR = REPO_ROOT / "build" / "field-coder" / "data_v3"

# Color palette with exact RGB and expected HSV hue range (degrees 0..360)
HUE_COLORS: List[Tuple[str, Tuple[float, float, float], Tuple[int, int]]] = [
    ("bright red", (0.95, 0.12, 0.12), (340, 20)),
    ("warm orange", (0.98, 0.48, 0.08), (15, 45)),
    ("golden yellow", (0.96, 0.86, 0.10), (45, 72)),
    ("vivid green", (0.12, 0.90, 0.22), (95, 150)),
    ("bright cyan", (0.10, 0.88, 0.92), (165, 205)),
    ("deep blue", (0.14, 0.32, 0.96), (210, 250)),
    ("rich purple", (0.58, 0.16, 0.94), (260, 295)),
    ("hot magenta", (0.94, 0.16, 0.72), (300, 340)),
]


def _v3(rgb: Tuple[float, float, float]) -> str:
    return f"vec3({rgb[0]:.2f}, {rgb[1]:.2f}, {rgb[2]:.2f})"


def gen_targeted_visual(rng: random.Random) -> List[Dict[str, Any]]:
    out: List[Dict[str, Any]] = []

    # 1. Field Pixel: hue-specific shapes, directional gradients, motion
    for cname, rgb, hrange in HUE_COLORS:
        cvec = _v3(rgb)
        # Centered disc / ring / star-burst with exact hue
        for shape_kind in ("disc", "ring", "diamond"):
            for moving in (False, True):
                if shape_kind == "disc":
                    off = "vec2(0.12 * sin(t * 2.0), 0.0)" if moving else "vec2(0.0)"
                    code = (
                        f"p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5) - {off}\n"
                        "m = smoothstep(0.32, 0.26, length(p))\n"
                        f"col = mix(vec3(0.03, 0.03, 0.04), {cvec}, m)\n"
                    )
                    pr = f"A {cname} glowing disc in the middle" + (" drifting side to side." if moving else ".")
                elif shape_kind == "ring":
                    rad = "0.28 + 0.06 * sin(t * 2.5)" if moving else "0.28"
                    code = (
                        "p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5)\n"
                        f"d = abs(length(p) - ({rad}))\n"
                        "m = smoothstep(0.06, 0.01, d)\n"
                        f"col = mix(vec3(0.02, 0.02, 0.03), {cvec}, m)\n"
                    )
                    pr = f"A {cname} neon ring" + (" pulsing over time." if moving else " centered in the frame.")
                else:
                    ang = "t * 1.4" if moving else "0.0"
                    code = (
                        "p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5)\n"
                        f"a = {ang}\n"
                        "q = vec2(p.x * cos(a) - p.y * sin(a), p.x * sin(a) + p.y * cos(a))\n"
                        "d = abs(q.x) + abs(q.y)\n"
                        "m = smoothstep(0.36, 0.30, d)\n"
                        f"col = mix(vec3(0.03, 0.03, 0.04), {cvec}, m)\n"
                    )
                    pr = f"A {cname} diamond shape" + (" spinning in the center." if moving else " on a dark background.")
                preds: Dict[str, Any] = {"non_black": True, "has_detail": True, "hue_range": list(hrange)}
                if moving:
                    preds["motion_changes"] = True
                out.append({"domain": "visual", "kind": "field-pixel", "prompt": pr, "code": code, "predicates": preds, "source": "v31:visual"})

        # Directional brightness gradients (left / right / top / bottom)
        for side, expr in (
            ("left", "1.0 - uv.x"),
            ("right", "uv.x"),
            ("top", "1.0 - uv.y"),
            ("bottom", "uv.y"),
        ):
            code = (
                f"g = clamp({expr}, 0.0, 1.0)\n"
                f"col = {cvec} * (0.08 + 0.92 * g * g)\n"
            )
            pr = f"A smooth {cname} gradient that is brightest on the {side} and fades to dark on the opposite side."
            preds = {"non_black": True, "has_detail": True, "hue_range": list(hrange), "brighter_side": side}
            out.append({"domain": "visual", "kind": "field-pixel", "prompt": pr, "code": code, "predicates": preds, "source": "v31:visual"})

        # Animated scrolling stripes
        for freq in (5, 9):
            code = (
                f"w = 0.5 + 0.5 * sin(uv.x * {freq}.0 * 6.283185 + t * 3.0)\n"
                f"col = mix(vec3(0.03, 0.03, 0.04), {cvec}, smoothstep(0.35, 0.65, w))\n"
            )
            pr = f"Scrolling vertical {cname} stripes ({freq} bands) moving horizontally over time."
            preds = {"non_black": True, "has_detail": True, "hue_range": list(hrange), "motion_changes": True}
            out.append({"domain": "visual", "kind": "field-pixel", "prompt": pr, "code": code, "predicates": preds, "source": "v31:visual"})

    # 2. Sketch (2D JS draw(t)): hue, position, spinning/moving shapes
    for cname, rgb, hrange in HUE_COLORS:
        r, g, b = rgb
        for shape in ("circle", "square", "bars"):
            for moving in (False, True):
                if shape == "circle":
                    cx = "width * (0.5 + 0.18 * Math.sin(t * 2.0))" if moving else "width * 0.5"
                    code = (
                        "function draw(t) {\n"
                        "  background(0.04);\n"
                        "  noStroke();\n"
                        f"  fill({r:.2f}, {g:.2f}, {b:.2f});\n"
                        f"  circle({cx}, height * 0.5, width * 0.42);\n"
                        "}\n"
                    )
                    pr = f"Draw a large {cname} circle" + (" oscillating left and right." if moving else " in the center of a dark canvas.")
                elif shape == "square":
                    rot = "rotate(t * 1.6);" if moving else "rotate(0.2);"
                    code = (
                        "function draw(t) {\n"
                        "  background(0.04);\n"
                        "  noStroke();\n"
                        f"  fill({r:.2f}, {g:.2f}, {b:.2f});\n"
                        "  push();\n"
                        "  translate(width * 0.5, height * 0.5);\n"
                        f"  {rot}\n"
                        "  rect(-width * 0.22, -width * 0.22, width * 0.44, width * 0.44);\n"
                        "  pop();\n"
                        "}\n"
                    )
                    pr = f"Draw a {cname} square" + (" rotating continuously in the middle." if moving else " tilted slightly in the center.")
                else:
                    phase = "t * 2.2" if moving else "0.0"
                    code = (
                        "function draw(t) {\n"
                        "  background(0.04);\n"
                        "  noStroke();\n"
                        f"  fill({r:.2f}, {g:.2f}, {b:.2f});\n"
                        "  for (let i = 0; i < 5; i++) {\n"
                        "    let x = width * (0.14 + i * 0.18);\n"
                        f"    let h = height * (0.25 + 0.35 * (0.5 + 0.5 * Math.sin({phase} + i * 1.1)));\n"
                        "    rect(x - width * 0.05, height * 0.5 - h * 0.5, width * 0.10, h);\n"
                        "  }\n"
                        "}\n"
                    )
                    pr = f"Draw 5 {cname} vertical equalizer bars" + (" animating smoothly over time." if moving else ".")
                preds = {"non_black": True, "has_detail": True, "hue_range": list(hrange)}
                if moving:
                    preds["motion_changes"] = True
                out.append({"domain": "visual", "kind": "sketch", "prompt": pr, "code": code, "predicates": preds, "source": "v31:visual"})

        # Side-placed shape in sketch
        for side, fx in (("left", "0.26"), ("right", "0.74")):
            code = (
                "function draw(t) {\n"
                "  background(0.03);\n"
                "  noStroke();\n"
                f"  fill({r:.2f}, {g:.2f}, {b:.2f});\n"
                f"  circle(width * {fx}, height * 0.5, width * 0.38);\n"
                "}\n"
            )
            pr = f"Draw a {cname} circle positioned on the {side} side of the frame."
            preds = {"non_black": True, "has_detail": True, "hue_range": list(hrange), "brighter_side": side}
            out.append({"domain": "visual", "kind": "sketch", "prompt": pr, "code": code, "predicates": preds, "source": "v31:visual"})

    # 3. Formula (GLSL body returning vec4)
    for cname, rgb, hrange in HUE_COLORS:
        cvec = _v3(rgb)
        for pat in ("radial_glow", "wave_rings", "checker"):
            if pat == "radial_glow":
                code = (
                    "float d = length(p);\n"
                    "float m = smoothstep(0.65, 0.12, d);\n"
                    f"vec3 col = mix(vec3(0.03, 0.03, 0.04), {cvec}, m);\n"
                    "return vec4(col, 1.0);\n"
                )
                pr = f"A Formula shader with a bright {cname} radial glow in the center fading to dark edges."
                preds = {"non_black": True, "has_detail": True, "hue_range": list(hrange), "center_brighter": True}
            elif pat == "wave_rings":
                code = (
                    "float r = length(p);\n"
                    "float w = 0.5 + 0.5 * sin(r * 16.0 - t * 3.0);\n"
                    f"vec3 col = mix(vec3(0.03, 0.03, 0.04), {cvec}, smoothstep(0.35, 0.65, w));\n"
                    "return vec4(col, 1.0);\n"
                )
                pr = f"A Formula shader showing expanding animated {cname} concentric wave rings."
                preds = {"non_black": True, "has_detail": True, "hue_range": list(hrange), "motion_changes": True}
            else:
                code = (
                    "vec2 g = floor((p + vec2(t * 0.2, 0.0)) * 4.0);\n"
                    "float c = mod(g.x + g.y, 2.0);\n"
                    f"vec3 col = mix(vec3(0.04, 0.04, 0.05), {cvec}, c);\n"
                    "return vec4(col, 1.0);\n"
                )
                pr = f"A Formula shader rendering a moving {cname} checkerboard pattern."
                preds = {"non_black": True, "has_detail": True, "hue_range": list(hrange), "motion_changes": True}
            out.append({"domain": "visual", "kind": "formula", "prompt": pr, "code": code, "predicates": preds, "source": "v31:visual"})

    return out


def gen_targeted_3d(rng: random.Random) -> List[Dict[str, Any]]:
    out: List[Dict[str, Any]] = []

    # 1. Field Primitive: hue-colored parametric shapes (sphere, torus, cylinder, cone, wavy sheet)
    for cname, rgb, hrange in HUE_COLORS:
        cvec = _v3(rgb)
        for geom in ("sphere", "torus", "cylinder", "wave"):
            for moving in (False, True):
                if geom == "sphere":
                    rad = "1.0 + 0.14 * sin(t * 2.5)" if moving else "1.0"
                    code = (
                        "a = uv.x * 6.2831853\n"
                        "b = uv.y * 3.14159265\n"
                        f"r = {rad}\n"
                        "P = vec3(sin(b) * cos(a), cos(b), sin(b) * sin(a)) * r\n"
                        "N = normalize(P)\n"
                        f"Cd = {cvec}\n"
                    )
                    pr = f"A {cname} 3D sphere" + (" pulsing in radius over time." if moving else ".")
                elif geom == "torus":
                    spin = " + t * 1.5" if moving else ""
                    code = (
                        f"u = uv.x * 6.2831853{spin}\n"
                        "v = uv.y * 6.2831853\n"
                        "ring = 0.95 + 0.32 * cos(v)\n"
                        "P = vec3(ring * cos(u), 0.32 * sin(v), ring * sin(u))\n"
                        "N = normalize(vec3(cos(v) * cos(u), sin(v), cos(v) * sin(u)))\n"
                        f"Cd = {cvec}\n"
                    )
                    pr = f"A {cname} 3D torus" + (" rotating smoothly." if moving else ".")
                elif geom == "cylinder":
                    wob = " + 0.12 * sin(y * 4.0 + t * 2.5)" if moving else ""
                    code = (
                        "a = uv.x * 6.2831853\n"
                        "y = (uv.y - 0.5) * 1.8\n"
                        f"r = 0.72{wob}\n"
                        "P = vec3(cos(a) * r, y, sin(a) * r)\n"
                        "N = normalize(vec3(cos(a), 0.0, sin(a)))\n"
                        f"Cd = {cvec}\n"
                    )
                    pr = f"A {cname} 3D cylinder" + (" rippling vertically over time." if moving else ".")
                else:
                    tterm = " + t * 2.5" if moving else ""
                    code = (
                        "x = (uv.x - 0.5) * 2.4\n"
                        "z = (uv.y - 0.5) * 2.4\n"
                        f"y = 0.25 * sin(x * 3.0{tterm}) * cos(z * 3.0)\n"
                        "P = vec3(x, y, z)\n"
                        "N = normalize(vec3(-0.75 * cos(x * 3.0), 1.0, 0.75 * sin(z * 3.0)))\n"
                        f"Cd = {cvec}\n"
                    )
                    pr = f"A {cname} wavy 3D surface grid" + (" animating over time." if moving else ".")
                preds: Dict[str, Any] = {"non_black": True, "has_detail": True, "hue_range": list(hrange)}
                if moving:
                    preds["motion_changes"] = True
                out.append({"domain": "3d", "kind": "field-primitive", "prompt": pr, "code": code, "predicates": preds, "source": "v31:3d"})

    # 2. Field Modifier: hue coloring, scale/shrink/expand, twist, wave
    for cname, rgb, hrange in HUE_COLORS:
        cvec = _v3(rgb)
        for mod_kind in ("tint", "twist_tint", "shrink_tint", "pulse_tint"):
            if mod_kind == "tint":
                code = f"Cd = {cvec}\n"
                pr = f"Color the 3D mesh solid {cname}."
                preds = {"non_black": True, "has_detail": True, "hue_range": list(hrange)}
            elif mod_kind == "twist_tint":
                code = (
                    "a = P.y * 2.2 + t * 1.4\n"
                    "px = P.x\npz = P.z\n"
                    "P.x = px * cos(a) - pz * sin(a)\n"
                    "P.z = px * sin(a) + pz * cos(a)\n"
                    f"Cd = {cvec}\n"
                )
                pr = f"Twist the mesh around the Y axis over time and color it {cname}."
                preds = {"non_black": True, "has_detail": True, "hue_range": list(hrange), "motion_changes": True}
            elif mod_kind == "shrink_tint":
                code = f"P = P * 0.45\nCd = {cvec}\n"
                pr = f"Shrink the mesh to less than half its size and color it {cname}."
                preds = {"non_black": True, "has_detail": True, "hue_range": list(hrange)}
            else:
                code = f"s = 1.0 + 0.22 * sin(t * 2.5)\nP = P * s\nCd = {cvec}\n"
                pr = f"Make the mesh breathe/pulse in scale over time and tint it {cname}."
                preds = {"non_black": True, "has_detail": True, "hue_range": list(hrange), "motion_changes": True}
            out.append({"domain": "3d", "kind": "field-modifier", "prompt": pr, "code": code, "predicates": preds, "source": "v31:3d"})

    # 3. Sketch 3D: colored spinning/orbiting boxes, spheres, stacked towers
    for cname, rgb, hrange in HUE_COLORS:
        r, g, b = rgb
        for sc_kind in ("box", "sphere", "pair"):
            for moving in (False, True):
                rot = "  rotateY(t * 1.4);\n  rotateX(t * 0.7);\n" if moving else "  rotateY(0.5);\n  rotateX(0.3);\n"
                if sc_kind == "box":
                    code = (
                        "function draw(t) {\n"
                        "  push();\n"
                        f"{rot}"
                        f"  fill({r:.2f}, {g:.2f}, {b:.2f});\n"
                        "  box(1.2, 1.2, 1.2);\n"
                        "  pop();\n"
                        "}\n"
                    )
                    pr = f"A {cname} 3D cube" + (" tumbling slowly." if moving else " viewed at an angle.")
                elif sc_kind == "sphere":
                    tr = "  translate(0.5 * Math.sin(t * 2.0), 0.2 * Math.cos(t * 2.0), 0);\n" if moving else ""
                    code = (
                        "function draw(t) {\n"
                        "  push();\n"
                        f"{tr}"
                        f"  fill({r:.2f}, {g:.2f}, {b:.2f});\n"
                        "  sphere(0.85);\n"
                        "  pop();\n"
                        "}\n"
                    )
                    pr = f"A {cname} 3D sphere" + (" orbiting smoothly in view." if moving else " centered in the 3D scene.")
                else:
                    code = (
                        "function draw(t) {\n"
                        "  push();\n"
                        f"{rot}"
                        f"  fill({r:.2f}, {g:.2f}, {b:.2f});\n"
                        "  push(); translate(-0.7, 0, 0); box(0.7, 0.7, 0.7); pop();\n"
                        "  push(); translate(0.7, 0, 0); sphere(0.45); pop();\n"
                        "  pop();\n"
                        "}\n"
                    )
                    pr = f"A {cname} cube and sphere side by side" + (" rotating together." if moving else ".")
                preds = {"non_black": True, "has_detail": True, "hue_range": list(hrange)}
                if moving:
                    preds["motion_changes"] = True
                out.append({"domain": "3d", "kind": "sketch3d", "prompt": pr, "code": code, "predicates": preds, "source": "v31:3d"})

    return out


def verify_semantic_batch(cands: List[Dict[str, Any]]) -> List[Dict[str, Any]]:
    """Verify every candidate with headless Infinite --frame + exact semantic predicates."""
    from concurrent.futures import ThreadPoolExecutor

    def _check(c: Dict[str, Any]) -> Optional[Dict[str, Any]]:
        res = oracles.verify_code(
            c["code"],
            c["kind"],
            want_render=True,
            predicates=c.get("predicates"),
        )
        if res.get("ok"):
            return c
        return None

    verified: List[Dict[str, Any]] = []
    with ThreadPoolExecutor(max_workers=4) as ex:
        for hit in ex.map(_check, cands):
            if hit is not None:
                verified.append(hit)
    return verified


def _load_existing_v3_domain(dom: str) -> List[Dict[str, Any]]:
    rows: List[Dict[str, Any]] = []
    for sp in ("train", "valid", "test"):
        p = V3_DATA_DIR / dom / f"{sp}.jsonl"
        if p.exists():
            for ln in p.read_text(encoding="utf-8").splitlines():
                if ln.strip():
                    rows.append(json.loads(ln))
    return rows


def main(argv: Optional[List[str]] = None) -> int:
    ap = argparse.ArgumentParser(description="Generate v3.1 targeted visual + 3D dataset")
    ap.add_argument("--seed", type=int, default=20261202)
    args = ap.parse_args(argv)

    rng = random.Random(args.seed)
    forbid_hashes, forbid_p9, forbid_c16 = dataset_v3_gen.build_v3_forbidden_index()

    raw_vis = gen_targeted_visual(rng)
    raw_3d = gen_targeted_3d(rng)

    def _decontam(cands: List[Dict[str, Any]]) -> List[Dict[str, Any]]:
        kept = []
        seen: Set[str] = set()
        for c in cands:
            norm = dataset_gen.normalize_code(c["code"])
            h = hashlib.sha256((c["kind"] + ":" + norm).encode("utf-8")).hexdigest()
            if h in seen:
                continue
            if dataset_gen.is_contaminated(c["code"], c["prompt"], forbid_hashes, forbid_p9, forbid_c16):
                continue
            seen.add(h)
            kept.append(c)
        return kept

    filt_vis = _decontam(raw_vis)
    filt_3d = _decontam(raw_3d)
    print(f"[1/3] Decontaminated candidates: visual={len(filt_vis)}, 3d={len(filt_3d)}", flush=True)

    print(f"[2/3] Verifying exact hue/layout/motion predicates via Infinite --frame...", flush=True)
    ver_vis = verify_semantic_batch(filt_vis)
    ver_3d = verify_semantic_batch(filt_3d)
    print(f"      Verified semantic PASS: visual={len(ver_vis)}/{len(filt_vis)}, 3d={len(ver_3d)}/{len(filt_3d)}", flush=True)

    print(f"[3/3] Merging with existing v3 visual/3d SFT and packaging {TAR_PATH}...", flush=True)
    OUT_DIR.mkdir(parents=True, exist_ok=True)
    card: Dict[str, Any] = {"version": "v3.1_vis3d", "splits": {}}

    for dom, new_cands in (("visual", ver_vis), ("3d", ver_3d)):
        new_recs = [dataset_gen._to_sft_record(c, use_unified_prompt=False) for c in new_cands]
        # Upweight new semantic examples 2x alongside existing v3 SFT rows
        old_recs = _load_existing_v3_domain(dom)
        combined = new_recs + new_recs + old_recs
        rng.shuffle(combined)
        n = len(combined)
        n_valid = max(20, int(n * 0.08))
        n_test = max(20, int(n * 0.08))
        n_train = max(0, n - n_valid - n_test)
        splits = {
            "train": combined[:n_train],
            "valid": combined[n_train : n_train + n_valid],
            "test": combined[n_train + n_valid :],
        }
        dom_dir = OUT_DIR / dom
        dom_dir.mkdir(parents=True, exist_ok=True)
        for sp, srows in splits.items():
            (dom_dir / f"{sp}.jsonl").write_text(
                "".join(json.dumps(r, ensure_ascii=False) + "\n" for r in srows),
                encoding="utf-8",
            )
        card["splits"][dom] = {k: len(v) for k, v in splits.items()}
        card[f"{dom}_new_semantic"] = len(new_cands)

    (OUT_DIR / "data_card_v3_1.json").write_text(json.dumps(card, indent=2) + "\n", encoding="utf-8")
    with tarfile.open(TAR_PATH, "w:gz") as tar:
        for item in sorted(OUT_DIR.iterdir()):
            tar.add(item, arcname=item.name)

    print(json.dumps(card, indent=2), flush=True)
    print(f"Packaged: {TAR_PATH} ({TAR_PATH.stat().st_size / 1024:.1f} KB)", flush=True)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
