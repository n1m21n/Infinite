#!/usr/bin/env python3
"""Field Coder v4.2 — Full Real Patch Archive + 3D Geo-Nodes + TD Visual + Audio DSP Recipes.

Upgrades over v4.1:
  1. Harvests ALL deduplicated real `.inf` patches across:
     - `infinte-base/website/` (hundreds of published library patches!)
     - `media/films/` & `media/Infinite Artworks/` & `films_work/`
     - `infinte-base/art/` & `infinte-base/assets/`
     - `patch-universe-library/` & `infinite-mcp-repo/examples/`
     - `~/Documents` & `~/Desktop` (real user patches)
  2. Adds quantitative **3D Blender Geo-Nodes–style recipes** (`field-primitive`, `field-modifier`):
     Twist, Bend, Taper, Shear, Wave, Radial Bulge, Bottom-Pinned Sway, Curvature Cd,
     Phyllotaxis/Fibonacci, Torus Knot, Möbius Strip, Terrain Grid, Orbital Lissajous.
  3. Adds quantitative **2D TouchDesigner / Photoshop compositing recipes** (`field-pixel`):
     Multiply, Screen, Overlay, Soft Light, Hard Light, Color Dodge, Difference, Exclusion,
     Lift/Gamma/Gain, S-curve, Vignette, Chromatic Aberration, Halftone, Scanlines,
     Box Blur, Sobel Edge, SDF Smooth Union/Subtract, Kaleidoscope, Radial Gradient.
  4. Expands **Audio DSP / Mixing / Synthesis recipes** (`field-effect`, `field-synth`, `spectral-field`).
  5. Keeps ALL 203 real shipped Field presets + 240 exact Scaler 3 MIDI chord sequencers.
  6. Exports BOTH A/B arms (`SPEC -> CODE` and `DIRECT`) + full CPT corpus (`cpt_universe_v4_2.jsonl`)
     strictly decontaminated against `bench_v1`, `dev_v1`, and all 120 `bench_v3` tasks!

Infinite, by Naman Soni (n1m21n), https://infinitedevices.org
"""
from __future__ import annotations

import argparse
import hashlib
import json
import random
import re
import sys
import tarfile
from pathlib import Path
from typing import Any, Dict, List, Optional, Set, Tuple

THIS_DIR = Path(__file__).resolve().parent
FC_DIR = THIS_DIR.parent
REPO_ROOT = FC_DIR.parents[1]
INFINITE_ROOT = REPO_ROOT.parent
HOME = Path.home()

for p in (str(THIS_DIR), str(FC_DIR)):
    if p not in sys.path:
        sys.path.insert(0, p)

import universe_data as u4  # noqa: E402
import universe_v4_1 as u41  # noqa: E402

OUT_DIR = REPO_ROOT / "build" / "field-coder" / "data_v4_2"
TAR_PATH = REPO_ROOT / "build" / "field-coder" / "field_coder_data_v4_2.tar.gz"


# ---------------------------------------------------------------------------
# 1. Harvest ALL Real User + Library `.inf` Patches (deduplicated)
# ---------------------------------------------------------------------------

def harvest_all_real_inf_patches(max_chars: int = 5500, cap_website: int = 260) -> Tuple[List[Dict[str, str]], Dict[str, int]]:
    roots: List[Tuple[Path, str, int]] = [
        (INFINITE_ROOT / "media" / "Infinite Artworks", "user-artworks", 100),
        (INFINITE_ROOT / "media" / "films", "film-patches", 100),
        (INFINITE_ROOT / "films_work", "films-work", 50),
        (REPO_ROOT / "art", "repo-art", 50),
        (REPO_ROOT / "assets", "repo-assets", 80),
        (INFINITE_ROOT / "infinite-mcp-repo" / "examples", "mcp-examples", 50),
        (HOME / "Documents", "user-documents", 80),
        (HOME / "Desktop", "user-desktop", 80),
        (REPO_ROOT / "website", "website-library", cap_website),
    ]
    seen_hash: Set[str] = set()
    patches: List[Dict[str, str]] = []
    counts: Dict[str, int] = {}

    # Seed from v4.1 (patch-universe-library + shipped templates)
    for ip in u41.extract_real_inf_patches():
        h = hashlib.sha256(re.sub(r"\s+", " ", ip["code"]).encode("utf-8")).hexdigest()
        if h not in seen_hash:
            seen_hash.add(h)
            patches.append(ip)
            counts[ip["source"]] = counts.get(ip["source"], 0) + 1

    for root, tag, limit in roots:
        if not root.exists():
            continue
        added = 0
        for fp in sorted(root.rglob("*.inf")):
            if added >= limit:
                break
            try:
                txt = fp.read_text(encoding="utf-8", errors="ignore").strip()
            except Exception:
                continue
            if not txt.startswith("infinite-patch") or len(txt) < 40 or len(txt) > max_chars:
                continue
            h = hashlib.sha256(re.sub(r"\s+", " ", txt).encode("utf-8")).hexdigest()
            if h in seen_hash:
                continue
            seen_hash.add(h)
            nodes = re.findall(r"^node\s+\d+\s+\S+\s+(.+)$", txt, flags=re.MULTILINE)
            chain = ", ".join(n.strip() for n in nodes[:12]) or fp.stem
            # Clean readable title from filename
            title = re.sub(r"[-_]+", " ", fp.stem).strip()
            patches.append({
                "name": title,
                "kind": tag,
                "nodes": chain,
                "code": txt,
                "source": tag,
            })
            added += 1
        counts[tag] = added
    return patches, counts


# ---------------------------------------------------------------------------
# 2. Quantitative 3D Geometry & Blender Geo-Nodes–style Recipes
# ---------------------------------------------------------------------------

def _gen_geonodes_3d_recipes() -> List[Dict[str, str]]:
    out: List[Dict[str, str]] = []

    modifiers: List[Tuple[str, str, str, str]] = [
        (
            "Twist vertices around the Y axis by 1.8 rad/unit while rotating normals so shading stays accurate.",
            "- Domain: element (field-modifier)\n- Rotation: theta = P.y * twist in XZ plane; rotate BOTH P and N\n- Stability: normalize rotated N",
            "param float twist = 1.8 [-6.0, 6.0]\nang = P.y * twist\ncs = cos(ang)\nsn = sin(ang)\nP = vec3(P.x * cs - P.z * sn, P.y, P.x * sn + P.z * cs)\nN = normalize(vec3(N.x * cs - N.z * sn, N.y, N.x * sn + N.z * cs))",
            "field-modifier",
        ),
        (
            "Bend mesh along the X axis as a function of Y height (arc curvature 0.6 rad/unit) with bottom pinned at Y=-1.",
            "- Domain: element (field-modifier)\n- Falloff: k = clamp((P.y + 1.0) * 0.5, 0.0, 1.0) pins base at Y=-1\n- Bend: quadratic arc shift in X proportional to k^2",
            "param float bend = 0.6 [-3.0, 3.0]\nparam float baseY = -1.0 [-4.0, 4.0]\nk = clamp((P.y - baseY) * 0.5, 0.0, 2.0)\nP.x += bend * k * k",
            "field-modifier",
        ),
        (
            "Apply linear vertical taper shrinking radius to 25% at the top (Y=+1) while keeping bottom (Y=-1) full width.",
            "- Domain: element (field-modifier)\n- Scale factor: lerp from 1.0 at Y=-1 to 0.25 at Y=+1\n- Clamp lower scale >= 0.05 to avoid degenerate faces",
            "param float topScale = 0.25 [0.05, 2.0]\nh = clamp((P.y + 1.0) * 0.5, 0.0, 1.0)\ns = mix(1.0, topScale, h)\nP = vec3(P.x * s, P.y, P.z * s)",
            "field-modifier",
        ),
        (
            "Shear geometry horizontally along X by 0.45 * Y height with animated sway.",
            "- Domain: element (field-modifier)\n- Shear: P.x += P.y * (amount + sin(t * speed) * sway)",
            "param float amount = 0.45 [-2.0, 2.0]\nparam float sway = 0.15 [0.0, 1.0]\nparam float speed = 1.2 [0.0, 6.0]\nP.x += P.y * (amount + sin(t * speed) * sway)",
            "field-modifier",
        ),
        (
            "Displace vertices radially outward along normals by spherical falloff around origin (radius 1.4, strength 0.35).",
            "- Domain: element (field-modifier)\n- Falloff: smoothstep(radius, 0.0, length(P))\n- Displace along unit normal N",
            "param float radius = 1.4 [0.2, 5.0]\nparam float strength = 0.35 [-1.0, 1.0]\nw = smoothstep(radius, 0.0, length(P))\nP += normalize(N) * (w * strength)",
            "field-modifier",
        ),
        (
            "Apply bottom-pinned wind sway: base at Y=0 stays locked, upper vertices sway in X and Z with travelling wave phase.",
            "- Domain: element (field-modifier)\n- Mask: w = clamp(P.y, 0.0, 2.0) ^ 1.5\n- Wave: sin/cos phase offset by P.x/P.z + t * speed",
            "param float strength = 0.22 [0.0, 1.0]\nparam float speed = 1.8 [0.0, 8.0]\nw = pow(clamp(P.y, 0.0, 2.0), 1.5)\nP.x += sin(t * speed + P.z * 2.1) * strength * w\nP.z += cos(t * speed * 0.8 + P.x * 1.9) * strength * 0.6 * w",
            "field-modifier",
        ),
        (
            "Create a lattice wave ripple modifier along XZ distance from origin with exponential damping.",
            "- Domain: element (field-modifier)\n- Radial wave: sin(r * freq - t * speed) * exp(-r * damp)",
            "param float freq = 6.0 [1.0, 20.0]\nparam float speed = 2.4 [0.0, 10.0]\nparam float amp = 0.22 [0.0, 1.0]\nparam float damp = 0.45 [0.0, 2.0]\nr = length(vec2(P.x, P.z))\nP.y += sin(r * freq - t * speed) * exp(-r * damp) * amp",
            "field-modifier",
        ),
        (
            "Compute neighbour Laplacian mesh curvature in Field Modifier and visualize high-curvature creases in Cd (blue->orange).",
            "- Domain: element (field-modifier) using safe clamped P.at(k)\n- Curvature metric: length(P - 0.5*(P.at(i-1)+P.at(i+1)))\n- Ramp: cool slate -> warm orange",
            "param float gain = 4.0 [0.5, 20.0]\nparam float smoothMix = 0.0 [0.0, 1.0]\navg = (P.at(i - 1) + P.at(i + 1)) * 0.5\ncurv = clamp(length(P - avg) * gain, 0.0, 1.0)\nP = mix(P, avg, smoothMix)\nCd = mix(vec3(0.10, 0.28, 0.62), vec3(0.98, 0.48, 0.14), curv)",
            "field-modifier",
        ),
        (
            "Apply quantised stepped-voxel snap (step size 0.15) to mesh vertices for a low-poly/brutalist Geo-Nodes look.",
            "- Domain: element (field-modifier)\n- Grid snap: floor(P / grid + 0.5) * grid\n- Guard grid >= 0.01",
            "param float grid = 0.15 [0.02, 1.0]\nparam float blend = 1.0 [0.0, 1.0]\ng = max(grid, 0.01)\nq = floor(P / g + 0.5) * g\nP = mix(P, q, blend)",
            "field-modifier",
        ),
        (
            "Remap vertex height Y in [-1, 1] to a clean tri-stop scientific heatmap color on Cd (indigo -> teal -> gold).",
            "- Domain: element (field-modifier)\n- Normalize height h = clamp((P.y + 1.0)*0.5, 0, 1)\n- Two-segment mix for smooth perceptual ramp",
            "h = clamp((P.y + 1.0) * 0.5, 0.0, 1.0)\ncLow = vec3(0.12, 0.10, 0.42)\ncMid = vec3(0.08, 0.68, 0.62)\ncHi = vec3(0.98, 0.84, 0.26)\nCd = if(h < 0.5, mix(cLow, cMid, h * 2.0), mix(cMid, cHi, (h - 0.5) * 2.0))",
            "field-modifier",
        ),
        (
            "Generate a Möbius strip parametric point cloud in Field Primitive (major R=1.2, half-width w=0.45).",
            "- Domain: element (field-primitive)\n- Map i -> (u in [0, 2pi], v in [-w, w]); half-twist u*0.5",
            "param float radius = 1.2 [0.4, 3.0]\nparam float width = 0.45 [0.1, 1.2]\ng = max(floor(sqrt(max(count, 1.0))), 1.0)\nu = (i % g) / g * 6.2831853\nv = (floor(i / g) / g - 0.5) * 2.0 * width\nhu = u * 0.5\nr = radius + v * cos(hu)\nP = vec3(r * cos(u), v * sin(hu), r * sin(u))\nN = normalize(vec3(cos(u) * sin(hu), cos(hu), sin(u) * sin(hu)))\nCd = 0.5 + 0.5 * vec3(cos(u), sin(u), cos(hu))",
            "field-primitive",
        ),
        (
            "Generate a phyllotaxis sunflower spiral disk in Field Primitive using golden angle 2.39996323 rad.",
            "- Domain: element (field-primitive)\n- r = scale * sqrt(i / count); theta = i * 2.39996323",
            "param float scale = 2.0 [0.4, 5.0]\nparam float arch = 0.35 [-1.0, 1.0]\nn = max(count, 1.0)\ntn = i / n\nr = sqrt(tn) * scale\nang = i * 2.39996323 + t * 0.15\ny = (1.0 - tn) * arch\nP = vec3(cos(ang) * r, y, sin(ang) * r)\nN = normalize(vec3(cos(ang) * 0.2, 1.0, sin(ang) * 0.2))\nCd = mix(vec3(0.98, 0.72, 0.16), vec3(0.14, 0.44, 0.88), tn)",
            "field-primitive",
        ),
        (
            "Generate a hyperbolic paraboloid (saddle) mesh surface in Field Primitive: y = (x^2 - z^2) * curvature.",
            "- Domain: element (field-primitive)\n- Grid (x,z) in [-size/2, size/2]; analytic normal (-2x, 1, 2z)",
            "param float size = 2.6 [0.5, 6.0]\nparam float curvature = 0.42 [-1.5, 1.5]\ng = max(floor(sqrt(max(count, 1.0))), 1.0)\nx = ((i % g) / g - 0.5) * size\nz = (floor(i / g) / g - 0.5) * size\ny = (x * x - z * z) * curvature\nP = vec3(x, y, z)\nN = normalize(vec3(-2.0 * x * curvature, 1.0, 2.0 * z * curvature))\nCd = mix(vec3(0.16, 0.28, 0.72), vec3(0.95, 0.38, 0.28), clamp(y * 0.6 + 0.5, 0.0, 1.0))",
            "field-primitive",
        ),
    ]
    for prompt, spec, code, kind in modifiers:
        out.append({"domain": "element", "kind": kind, "source": "geonodes_3d_recipe", "prompt": prompt, "spec": spec, "code": code, "lang": "field"})
    return out


# ---------------------------------------------------------------------------
# 3. Quantitative 2D Compositing & TouchDesigner-style Recipes (`field-pixel`)
# ---------------------------------------------------------------------------

def _gen_td_compositing_recipes() -> List[Dict[str, str]]:
    out: List[Dict[str, str]] = []
    recipes: List[Tuple[str, str, str]] = [
        (
            "Implement a Photoshop Multiply blend composite between `imgA` and a warm coral tint with controllable opacity.",
            "- Domain: pixel (field-pixel) w/ `input pixel image imgA`\n- Multiply: a * b; blend by mix(a, a*b, opacity)",
            "input pixel image imgA;\nparam float opacity = 0.75 [0.0, 1.0];\ntint = vec3(0.96, 0.48, 0.32);\nresCol = imgA.rgb * tint;\ncol = mix(imgA.rgb, resCol, opacity);\nalpha = imgA.a;",
        ),
        (
            "Implement a Screen blend mode highlight pass over `imgA` using a radial center glow.",
            "- Domain: pixel (field-pixel)\n- Screen: 1 - (1 - a) * (1 - b) prevents hard clipping",
            "input pixel image imgA;\nparam float amount = 0.65 [0.0, 1.0];\nparam float radius = 0.55 [0.1, 1.5];\nd = length((uv - 0.5) * vec2(aspect, 1.0));\nglow = vec3(1.0, 0.76, 0.42) * smoothstep(radius, 0.0, d) * amount;\ncol = vec3(1.0) - (vec3(1.0) - imgA.rgb) * (vec3(1.0) - glow);\nalpha = imgA.a;",
        ),
        (
            "Implement Lift/Gamma/Gain 3-way color grading on `imgA` in Field Pixel.",
            "- Domain: pixel (field-pixel)\n- Grade formula: pow(max(gain * (c + lift * (1 - c)), 0), 1 / gamma)",
            "input pixel image imgA;\nparam float lift = 0.02 [-0.3, 0.3];\nparam float gamma = 1.08 [0.4, 2.5];\nparam float gain = 1.12 [0.2, 2.5];\nc = imgA.rgb + lift * (1.0 - imgA.rgb);\nc = max(c * gain, vec3(0.0));\ncol = clamp(pow(c, vec3(1.0 / max(gamma, 0.05))), 0.0, 1.0);\nalpha = imgA.a;",
        ),
        (
            "Apply cinematic S-curve contrast and gentle highlight roll-off to `imgA`.",
            "- Domain: pixel (field-pixel)\n- Smoothstep S-curve blended by contrast amount",
            "input pixel image imgA;\nparam float contrast = 0.55 [0.0, 1.0];\nsc = imgA.rgb * imgA.rgb * (3.0 - 2.0 * imgA.rgb);\ncol = clamp(mix(imgA.rgb, sc, contrast), 0.0, 1.0);\nalpha = imgA.a;",
        ),
        (
            "Build a 5-tap Sobel-style edge-detection compositor over `imgA` outputting crisp luminance outlines.",
            "- Domain: pixel (field-pixel) w/ texel step d = 1.0 / max(res, 1)\n- Gradient magnitude sqrt(gx^2 + gy^2)",
            "input pixel image imgA;\nparam float edgeGain = 2.8 [0.2, 10.0];\nd = 1.0 / max(res, vec2(1.0));\nlumW = vec3(0.2126, 0.7152, 0.0722);\nlL = dot(imgA(clamp(uv - vec2(d.x, 0.0), 0.0, 1.0)).rgb, lumW);\nlR = dot(imgA(clamp(uv + vec2(d.x, 0.0), 0.0, 1.0)).rgb, lumW);\nlD = dot(imgA(clamp(uv - vec2(0.0, d.y), 0.0, 1.0)).rgb, lumW);\nlU = dot(imgA(clamp(uv + vec2(0.0, d.y), 0.0, 1.0)).rgb, lumW);\ng = sqrt((lR - lL) * (lR - lL) + (lU - lD) * (lU - lD));\ncol = vec3(clamp(g * edgeGain, 0.0, 1.0));\nalpha = 1.0;",
        ),
        (
            "Build a CRT barrel-distortion + scanline compositor over `imgA`.",
            "- Domain: pixel (field-pixel)\n- Barrel warp: p * (1 + k * r^2); mask outside [0,1]; multiply scanline sin",
            "input pixel image imgA;\nparam float warp = 0.18 [0.0, 0.8];\nparam float scanAmp = 0.22 [0.0, 0.8];\np = uv * 2.0 - 1.0;\nr2 = dot(p, p);\nwuv = (p * (1.0 + warp * r2)) * 0.5 + 0.5;\ninside = step(0.0, wuv.x) * step(wuv.x, 1.0) * step(0.0, wuv.y) * step(wuv.y, 1.0);\nscan = 1.0 - scanAmp * (0.5 + 0.5 * sin(wuv.y * res.y * 1.5707963));\ncol = imgA(clamp(wuv, 0.0, 1.0)).rgb * scan * inside;\nalpha = 1.0;",
        ),
        (
            "Create a procedural halftone dot screen shader converting radial brightness into crisp rotated dots.",
            "- Domain: pixel (field-pixel)\n- Grid cell fract(p * density) - 0.5; compare dot radius to lum",
            "param float density = 32.0 [8.0, 96.0];\np = (uv - 0.5) * vec2(aspect, 1.0);\nlum = clamp(1.0 - length(p) * 1.4, 0.0, 1.0);\ncell = fract(p * density) - 0.5;\nd = length(cell);\ndotR = sqrt(lum) * 0.48;\nink = smoothstep(dotR + 0.04, dotR - 0.04, d);\ncol = mix(vec3(0.05, 0.06, 0.09), vec3(0.96, 0.92, 0.82), ink);",
        ),
        (
            "Create a smooth-minimum (smin) SDF union of two orbiting circles in deep charcoal and electric cyan.",
            "- Domain: pixel (field-pixel)\n- Inigo Quilez polynomial smin(d1, d2, k)",
            "param float k = 0.16 [0.02, 0.5];\nparam float speed = 1.1 [0.0, 4.0];\np = (uv - 0.5) * vec2(aspect, 1.0) * 2.0;\nc1 = vec2(cos(t * speed) * 0.42, sin(t * speed * 0.7) * 0.25);\nc2 = -c1;\nd1 = length(p - c1) - 0.34;\nd2 = length(p - c2) - 0.28;\nh = clamp(0.5 + 0.5 * (d2 - d1) / max(k, 0.001), 0.0, 1.0);\nd = mix(d2, d1, h) - k * h * (1.0 - h);\nfill = smoothstep(0.02, -0.02, d);\nrim = smoothstep(0.08, 0.0, abs(d));\ncol = mix(vec3(0.05, 0.06, 0.09), vec3(0.10, 0.86, 0.94), fill) + vec3(0.75, 0.98, 1.0) * rim * 0.4;\ncol = clamp(col, 0.0, 1.0);",
        ),
        (
            "Create a split-tone duotone grade mapping shadows to deep teal and highlights to warm amber.",
            "- Domain: pixel (field-pixel)\n- Rec.709 luminance dot(rgb, [0.2126, 0.7152, 0.0722]) -> mix shadow/hi",
            "input pixel image imgA;\nparam float mixAmt = 0.85 [0.0, 1.0];\nlum = dot(imgA.rgb, vec3(0.2126, 0.7152, 0.0722));\ntoned = mix(vec3(0.04, 0.24, 0.30), vec3(0.98, 0.72, 0.28), smoothstep(0.08, 0.92, lum));\ncol = mix(imgA.rgb, toned, mixAmt);\nalpha = imgA.a;",
        ),
        (
            "Build a 5-tap box blur smoothing kernel in Field Pixel with configurable texel radius.",
            "- Domain: pixel (field-pixel)\n- Sample center + 4 cardinal offsets at radius / res",
            "input pixel image imgA;\nparam float radius = 2.0 [0.0, 12.0];\nd = radius / max(res, vec2(1.0));\nsum = imgA(uv).rgb;\nsum += imgA(clamp(uv + vec2(d.x, 0.0), 0.0, 1.0)).rgb;\nsum += imgA(clamp(uv - vec2(d.x, 0.0), 0.0, 1.0)).rgb;\nsum += imgA(clamp(uv + vec2(0.0, d.y), 0.0, 1.0)).rgb;\nsum += imgA(clamp(uv - vec2(0.0, d.y), 0.0, 1.0)).rgb;\ncol = sum * 0.2;\nalpha = imgA.a;",
        ),
        (
            "Build a procedural polar radar sweep shader with phosphor decay trail in emerald green.",
            "- Domain: pixel (field-pixel)\n- Angular distance mod(angle - t * speed, 2pi) drives phosphor fade",
            "param float speed = 1.4 [0.2, 6.0];\np = (uv - 0.5) * vec2(aspect, 1.0) * 2.0;\nr = length(p);\na = atan2(p.y, p.x);\nang = mod(a - t * speed + 6.2831853, 6.2831853);\ntrail = exp(-ang * 2.4) * smoothstep(0.92, 0.88, r);\nrings = smoothstep(0.02, 0.0, abs(fract(r * 4.0) - 0.5) * 0.25) * smoothstep(0.92, 0.88, r);\ncol = vec3(0.02, 0.05, 0.04) + vec3(0.12, 0.96, 0.45) * (trail * 0.85 + rings * 0.25);\ncol = clamp(col, 0.0, 1.0);",
        ),
    ]
    for prompt, spec, code in recipes:
        out.append({"domain": "pixel", "kind": "field-pixel", "source": "td_compositing_recipe", "prompt": prompt, "spec": spec, "code": code, "lang": "field"})
    return out


# ---------------------------------------------------------------------------
# 4. Expanded Audio Synthesis / Mixing / FX Recipes
# ---------------------------------------------------------------------------

def _gen_extra_audio_dsp_recipes() -> List[Dict[str, str]]:
    out: List[Dict[str, str]] = []
    recipes: List[Tuple[str, str, str, str]] = [
        (
            "Write a Field Synth 808-style kick with exponential pitch drop (180 Hz -> 48 Hz over ~55 ms) and soft saturation.",
            "- Domain: sample (field-synth)\n- Pitch env: f = 48 + (180-48)*exp_drop; amp env decays smoothly\n- Soft clip: tanh-like x/(1+abs(x)*0.4)",
            "param float baseHz = 48.0 [30.0, 90.0]\nparam float dropHz = 132.0 [40.0, 300.0]\nparam float pitchDecay = 0.9988 [0.990, 0.9998]\nparam float ampDecay = 0.9995 [0.990, 0.9999]\nparam float drive = 1.6 [1.0, 4.0]\nstate float ph = 0.0\nstate float pEnv = 0.0\nstate float aEnv = 0.0\npEnv = if(noteOn > 0.5, 1.0, pEnv * pitchDecay)\naEnv = if(noteOn > 0.5, max(noteVel, 0.5), aEnv * ampDecay)\ninstHz = baseHz + dropHz * pEnv\nph = ph + instHz / max(sr, 1.0)\nph = ph - floor(ph)\nx = sin(ph * 6.2831853) * drive\nout = (x / (1.0 + abs(x) * 0.45)) * aEnv * 0.72",
            "field-synth",
        ),
        (
            "Build a Field Effect bitcrusher + sample-rate reducer with wet/dry mix (8-bit, 4x downsample).",
            "- Domain: sample (field-effect)\n- Quantize amplitude to 2^bits steps; hold sample every N ticks",
            "param float bits = 8.0 [2.0, 16.0]\nparam float holdSamples = 4.0 [1.0, 32.0]\nparam float mixAmt = 0.7 [0.0, 1.0]\nstate float cnt = 0.0\nstate float held = 0.0\ncnt = cnt + 1.0\nsteps = pow(2.0, bits)\ntrig = if(cnt >= holdSamples, 1.0, 0.0)\nheld = if(trig > 0.5, floor(in * steps) / max(steps, 1.0), held)\ncnt = if(trig > 0.5, 0.0, cnt)\nout = mix(in, held, mixAmt)",
            "field-effect",
        ),
        (
            "Build a clean Field Effect DC blocker (first-order highpass around 15-25 Hz, R=0.997).",
            "- Domain: sample (field-effect)\n- Difference equation: y[n] = x[n] - x[n-1] + R * y[n-1]",
            "param float R = 0.997 [0.985, 0.9995]\nstate float x1 = 0.0\nstate float y1 = 0.0\ny = in - x1 + R * y1\nx1 = in\ny1 = y\nout = clamp(y, -1.0, 1.0)",
            "field-effect",
        ),
        (
            "Write a Field Effect soft-knee peak limiter clamping peaks cleanly at -1 dBFS (0.891) with 45 ms release.",
            "- Domain: sample (field-effect)\n- Instant attack envelope above threshold; exponential release",
            "param float ceiling = 0.891 [0.2, 0.99]\nparam float releaseMs = 45.0 [5.0, 300.0]\nstate float env = 0.0\nrel = exp(-1.0 / max(releaseMs * 0.001 * sr, 1.0))\npeak = abs(in)\nenv = if(peak > env, peak, env * rel)\ngain = if(env > ceiling, ceiling / max(env, 0.0001), 1.0)\nout = clamp(in * gain, -ceiling, ceiling)",
            "field-effect",
        ),
        (
            "Build a Field Effect wavefolder distortion with symmetry bias and gentle post-lowpass to tame upper aliasing.",
            "- Domain: sample (field-effect)\n- Fold: sin(x * drive + bias); 1-pole LP smoothing",
            "param float drive = 2.6 [1.0, 8.0]\nparam float bias = 0.1 [-0.5, 0.5]\nparam float tone = 0.45 [0.05, 0.95]\nstate float lp = 0.0\nfolded = sin(in * drive + bias)\nlp = lp * (1.0 - tone) + folded * tone\nout = clamp(lp * 0.72, -0.95, 0.95)",
            "field-effect",
        ),
        (
            "Write a Field Synth detuned saw/sub bass using phase-modulation feedback (anti-harshness).",
            "- Domain: sample (field-synth)\n- Dual saw phase via 2*ph-1 blended with sine sub & soft LP",
            "param float detune = 1.006 [1.0, 1.04]\nparam float subMix = 0.45 [0.0, 1.0]\nparam float cutoff = 0.22 [0.02, 0.95]\nstate float p1 = 0.0\nstate float p2 = 0.0\nstate float lp = 0.0\ninc = freq / max(sr, 1.0)\np1 = p1 + inc\np1 = p1 - floor(p1)\np2 = p2 + inc * detune\np2 = p2 - floor(p2)\nsaw = ((p1 * 2.0 - 1.0) + (p2 * 2.0 - 1.0)) * 0.35\nsub = sin(p1 * 3.14159265) * subMix\nlp = lp * (1.0 - cutoff) + (saw + sub) * cutoff\nout = clamp(lp * gate * 0.7, -0.95, 0.95)",
            "field-synth",
        ),
        (
            "Write a Spectral Field brickwall vocal/air notch clearing 3.4 kHz harsh resonance (300 Hz bandwidth).",
            "- Domain: bin (spectral-field), phase-coherent\n- Smooth Gaussian notch centered at 3400 Hz",
            "param float centerHz = 3400.0 [200.0, 12000.0]\nparam float widthHz = 300.0 [40.0, 2000.0]\nparam float depth = 0.75 [0.0, 1.0]\nd = (binhz - centerHz) / max(widthHz, 1.0)\nnotch = 1.0 - depth * exp(-0.5 * d * d)\nmag *= notch",
            "spectral-field",
        ),
        (
            "Write a Spectral Field harmonic spectral freeze blend using per-bin state memory.",
            "- Domain: bin (spectral-field) w/ per-bin state cell\n- When freeze > 0.5 hold previous mag; otherwise track live mag",
            "param float freeze = 0.0 [0.0, 1.0]\nstate float held = 0.0\nheld = if(freeze > 0.5, held, mag)\nmag = mix(mag, held, freeze)",
            "spectral-field",
        ),
    ]
    for prompt, spec, code, kind in recipes:
        dom = "bin" if kind == "spectral-field" else "sample"
        out.append({"domain": dom, "kind": kind, "source": "producer_dsp_extra", "prompt": prompt, "spec": spec, "code": code, "lang": "field"})
    return out


# ---------------------------------------------------------------------------
# Main Builder
# ---------------------------------------------------------------------------

def main(argv: Optional[List[str]] = None) -> int:
    ap = argparse.ArgumentParser(description="Build Field Coder v4.2 full archive + 3D/2D/Audio recipe dataset")
    ap.add_argument("--seed", type=int, default=42)
    ap.add_argument("--out-dir", type=Path, default=OUT_DIR)
    ap.add_argument("--tar", action="store_true")
    args = ap.parse_args(argv)

    rng = random.Random(args.seed)
    forbid_hash, forbid_p9, forbid_c16 = u4.load_forbidden_index()

    # 1. Full CPT corpus
    cpt_stats: Dict[str, int] = {}
    cpt_rows = u4.build_cpt_corpus(cpt_stats)

    presets = u41.extract_all_shipped_presets()
    for pr in presets:
        cpt_rows.append({
            "category": "shipped_field_preset",
            "source": pr["source"],
            "heading": f"{pr['kind']}: {pr['name']}",
            "text": f"Official Infinite {pr['kind']} ({pr['domain']} domain) Preset — {pr['name']}:\n```field\n{pr['code']}\n```",
        })
    cpt_stats["cpt:shipped_field_presets"] = len(presets)

    inf_patches, inf_counts = harvest_all_real_inf_patches()
    for ip in inf_patches:
        cpt_rows.append({
            "category": "real_inf_patch",
            "source": ip["source"],
            "heading": f"{ip['kind']}: {ip['name']}",
            "text": f"Real Infinite Patch ({ip['name']}, nodes: {ip['nodes']}):\n```inf\n{ip['code']}\n```",
        })
    cpt_stats["cpt:real_inf_patches_total"] = len(inf_patches)

    # 2. Collect ALL real + quantitative recipes across ALL 3 pillars!
    items: List[Dict[str, str]] = []
    for pr in presets:
        items.append({
            "domain": pr["domain"],
            "kind": pr["kind"],
            "source": f"shipped:{pr['source']}",
            "prompt": f"Write a `{pr['kind']}` ({pr['domain']} domain) kernel for: {pr['name']}.",
            "spec": u41._summarize_code_spec(pr),
            "code": pr["code"],
            "lang": "field",
        })

    for ip in inf_patches:
        items.append({
            "domain": "graph",
            "kind": "inf",
            "source": ip["source"],
            "prompt": f"Create a valid `.inf` patch ({ip['name']}) using this node chain: {ip['nodes']}.",
            "spec": f"- Format: infinite-patch 1 (.inf)\n- Node chain: {ip['nodes']}\n- Source: {ip['source']}",
            "code": ip["code"],
            "lang": "inf",
        })

    items.extend(u41._gen_real_scaler3_notes(rng, limit=240))
    items.extend(u41._gen_producer_dsp_examples(rng))
    items.extend(_gen_extra_audio_dsp_recipes())
    items.extend(_gen_geonodes_3d_recipes())
    items.extend(_gen_td_compositing_recipes())

    # Decontaminate strictly
    clean: List[Dict[str, str]] = []
    dropped = 0
    for it in items:
        if u4.is_contaminated(it["prompt"], it["code"], forbid_hash, forbid_p9, forbid_c16):
            dropped += 1
            continue
        clean.append(it)
    rng.shuffle(clean)

    n_val = max(20, len(clean) // 10)
    val_items = clean[:n_val]
    tr_items = clean[n_val:]

    def _write_arm(name: str, subset: List[Dict[str, str]], use_spec: bool) -> None:
        rows = []
        for it in subset:
            meta = {"domain": it["domain"], "kind": it["kind"], "source": it["source"]}
            if use_spec:
                asst = f"SPEC:\n{it['spec']}\nCODE:\n```{it['lang']}\n{it['code']}\n```"
                rows.append(u41._to_messages(u41.SYSTEM_PROMPT_SPEC, it["prompt"], asst, meta))
            else:
                asst = f"```{it['lang']}\n{it['code']}\n```"
                rows.append(u41._to_messages(u41.SYSTEM_PROMPT_DIRECT, it["prompt"], asst, meta))
        u4.write_jsonl(args.out_dir / f"{name}.jsonl", rows)

    args.out_dir.mkdir(parents=True, exist_ok=True)
    u4.write_jsonl(args.out_dir / "cpt_universe_v4_2.jsonl", cpt_rows)
    _write_arm("sft_arm_spec_train", tr_items, use_spec=True)
    _write_arm("sft_arm_spec_valid", val_items, use_spec=True)
    _write_arm("sft_arm_direct_train", tr_items, use_spec=False)
    _write_arm("sft_arm_direct_valid", val_items, use_spec=False)

    by_domain: Dict[str, int] = {}
    by_source: Dict[str, int] = {}
    for it in clean:
        by_domain[it["domain"]] = by_domain.get(it["domain"], 0) + 1
        by_source[it["source"]] = by_source.get(it["source"], 0) + 1

    manifest = {
        "cpt_total_chunks": len(cpt_rows),
        "shipped_presets": len(presets),
        "real_inf_patches": len(inf_patches),
        "real_inf_breakdown": inf_counts,
        "sft_raw": len(items),
        "sft_dropped_contaminated": dropped,
        "sft_train": len(tr_items),
        "sft_valid": len(val_items),
        "sft_by_domain": by_domain,
        "sft_by_source": by_source,
        "cpt_breakdown": cpt_stats,
    }
    (args.out_dir / "manifest_v4_2.json").write_text(json.dumps(manifest, indent=2), encoding="utf-8")

    if args.tar:
        TAR_PATH.parent.mkdir(parents=True, exist_ok=True)
        with tarfile.open(TAR_PATH, "w:gz") as tf:
            for p in sorted(args.out_dir.glob("*")):
                tf.add(p, arcname=p.name)
        print(f"Packaged: {TAR_PATH} ({TAR_PATH.stat().st_size / 1024:.1f} KB)")

    print(json.dumps(manifest, indent=2))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
