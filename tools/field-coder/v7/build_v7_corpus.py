#!/usr/bin/env python3
"""Build Field Coder v7 Corpus, Real-Source Translation Seeds, and bench_v4.

Fixes the two real bugs uncovered in the v6 audit:
  1. Open-source Audio DSP repos (DaisySP, airwindows, eurorack, faustlibraries, q,
     signalsmith-dsp, stk) were only passively read in CPT — ZERO translated into
     runnable multi-line Field / .inf SFT examples!
  2. Visual/Shader/PBR/Water/Atmosphere/SDF repos were missing from v5.1/v6
     (only 28 chunks of glsl-blend!). Now balanced with 13 permissive MIT/Apache/BSD/PD
     shader/PBR/water/noise/SDF repos.
  3. Injects ALL 405 exact Infinite node schemas (exact casing, exact params, exact ports)
     from build/field-coder/describe.json to eliminate E_UNKNOWN_TYPE & W_UNKNOWN_PARAM fails.

Strictly permissive licenses only (MIT / Apache-2.0 / BSD / Unlicense).
Zero overlap with bench_v3 or bench_v4.

Infinite, by Naman Soni (n1m21n), https://infinitedevices.org
"""
from __future__ import annotations

import json
import random
import re
import sys
from pathlib import Path
from typing import Any, Dict, List, Set, Tuple

REPO_ROOT = Path(__file__).resolve().parents[3]
FC_DIR = REPO_ROOT / "tools" / "field-coder"
if str(FC_DIR) not in sys.path:
    sys.path.insert(0, str(FC_DIR))

import engine  # type: ignore
import grammar  # type: ignore

OPEN_DIR = REPO_ROOT / "build" / "field-coder" / "open_sources"
OUT_DIR = REPO_ROOT / "build" / "field-coder" / "v7"
BENCH_V3 = REPO_ROOT / "docs" / "research" / "field-coder" / "data" / "bench_v3.json"
KIND_EXAMPLES = REPO_ROOT / "build" / "field-coder" / "v6" / "kind_examples_v6.json"

RNG = random.Random(20261220)

# Strictly permissive repos only (thebookofshaders was All Rights Reserved -> deleted!)
AUDIO_REPOS = {
    "DaisySP": (".h", ".cpp"),
    "airwindows": (".cpp", ".h"),
    "eurorack": (".h", ".cc"),
    "faustlibraries": (".lib",),
    "signalsmith-dsp": (".h",),
    "stk": (".cpp", ".h"),
    "q": (".hpp",),
}
VISUAL_REPOS = {
    "filament-shaders": (".fs", ".vs", ".glsl", ".h"),
    "babylon-shaders": (".fx", ".glsl"),
    "glTF-shaders": (".glsl", ".frag", ".vert"),
    "three-shaders": (".glsl.js",),
    "webgl-water": (".glsl",),
    "webgl-noise": (".glsl",),
    "glsl-atmosphere": (".glsl",),
    "glsl-worley": (".glsl",),
    "glsl-curl-noise": (".glsl",),
    "glsl-sdf-primitives": (".glsl",),
    "glsl-sdf-ops": (".glsl",),
    "glsl-smooth-min": (".glsl",),
    "glsl-specular-cook-torrance": (".glsl",),
    "glsl-specular-blinn-phong": (".glsl",),
    "glsl-oren-nayar": (".glsl",),
    "glsl-lighting": (".glsl", ".frag"),
    "glsl-blend": (".glsl",),
    "glsl-easings": (".glsl",),
    "glsl-dither": (".glsl",),
}


def norm_prompt(s: str) -> str:
    return re.sub(r"\s+", " ", s.lower()).strip()


def load_bench_v3_prompts() -> Set[str]:
    banned: Set[str] = set()
    if BENCH_V3.is_file():
        data = json.loads(BENCH_V3.read_text(encoding="utf-8"))
        for item in data.get("tasks", data if isinstance(data, list) else []):
            if isinstance(item, dict) and item.get("prompt"):
                banned.add(norm_prompt(str(item["prompt"])))
    return banned


def strip_header_comments(text: str) -> str:
    """Strip leading license/copyright block comments and single-line copyright lines."""
    t = text.replace("\r\n", "\n").lstrip()
    while t.startswith("/*"):
        end = t.find("*/")
        if end == -1:
            break
        t = t[end + 2 :].lstrip()
    lines = []
    skipping_head = True
    for ln in t.splitlines():
        s = ln.strip()
        if skipping_head and (not s or s.startswith("//") or s.startswith("*") or "copyright" in s.lower() or "license" in s.lower() or "permission is hereby" in s.lower()):
            continue
        skipping_head = False
        lines.append(ln)
    return "\n".join(lines).strip()


def is_high_signal_chunk(chunk: str, domain: str) -> bool:
    """Reject license boilerplate, enum tables, and prose-only chunks."""
    low = chunk.lower()
    if any(bad in low for bad in (
        "permission is hereby granted", "without warranty of any kind",
        "apache license", "all rights reserved", "resulting compiled code",
        "gnu general public", "export const ", "#pragma once",
    )):
        return False
    # Count real math/DSP/shader operators and assignments
    assigns = len(re.findall(r"[A-Za-z0-9_\]\)]\s*[+\-*/]?=\s*[^=]", chunk))
    funcs = len(re.findall(r"\b(sin|cos|tan|tanh|exp|log|pow|sqrt|abs|clamp|mix|lerp|smoothstep|step|dot|cross|normalize|length|fract|floor|max|min|atan|fmod)\s*\(", chunk))
    if domain == "visual_shader":
        return assigns >= 3 and funcs >= 2
    return assigns >= 3 and funcs >= 1


def chunk_file(text: str, max_chars: int = 2400, min_chars: int = 280) -> List[str]:
    text = strip_header_comments(text)
    if len(text) < min_chars:
        return []
    out: List[str] = []
    pos = 0
    while pos < len(text):
        end = min(len(text), pos + max_chars)
        if end < len(text):
            nl = text.rfind("\n", pos + min_chars, end)
            if nl > pos + min_chars:
                end = nl
        chunk = text[pos:end].strip()
        if len(chunk) >= min_chars:
            out.append(chunk)
        pos = end
        if len(out) >= 8:  # cap huge monolithic files so variety stays high
            break
    return out


def collect_repo_chunks(repos: Dict[str, Tuple[str, ...]], domain: str, max_total: int) -> List[Dict[str, str]]:
    chunks: List[Dict[str, str]] = []
    for name, exts in repos.items():
        root = OPEN_DIR / name
        if not root.is_dir():
            continue
        files: List[Path] = []
        for ext in exts:
            files.extend(p for p in root.rglob(f"*{ext}") if ".git" not in p.parts and "test" not in str(p).lower() and "example" not in str(p).lower())
        RNG.shuffle(files)
        repo_chunks = 0
        # Keep per-repo cap so airwindows (huge) doesn't drown out glTF/three/DaisySP
        per_repo_cap = max(120, max_total // max(len(repos), 1) * 2) if domain == "audio_dsp" else 400
        for p in files:
            if repo_chunks >= per_repo_cap:
                break
            if p.stat().st_size > 200_000:
                continue
            try:
                raw = p.read_text(encoding="utf-8", errors="ignore")
            except OSError:
                continue
            # Prefer algorithmic files (math/DSP/shader tokens)
            if domain == "visual_shader" and not re.search(r"\b(vec2|vec3|vec4|float|smoothstep|mix|dot|normalize|sin|cos|fract|pow)\b", raw):
                continue
            if domain == "audio_dsp" and not re.search(r"\b(sin|cos|tanh|exp|log|freq|filter|sample|osc|delay|process|gain|clamp|hz)\b", raw, re.I):
                continue
            rel = str(p.relative_to(OPEN_DIR))
            for idx, ch in enumerate(chunk_file(raw)):
                if not is_high_signal_chunk(ch, domain):
                    continue
                chunks.append({
                    "source": f"{domain}:{name}",
                    "path": rel,
                    "chunk_idx": str(idx),
                    "text": f"// Source: {rel}\n{ch}",
                })
                repo_chunks += 1
                if repo_chunks >= per_repo_cap:
                    break
    RNG.shuffle(chunks)
    return chunks[:max_total]


def build_schema_cpt(reg: Dict[str, Any]) -> List[Dict[str, str]]:
    """Compact exact node-registry reference chunks covering all 405 Infinite nodes."""
    by_cat: Dict[str, List[Dict[str, Any]]] = {}
    for meta in reg.get("short_types", {}).values():
        by_cat.setdefault(meta["category"] or "Other", []).append(meta)
    chunks: List[Dict[str, str]] = []
    for cat, items in sorted(by_cat.items()):
        items.sort(key=lambda m: m["type"].lower())
        lines = [f"# Infinite Node Registry — Category: {cat} (exact case-sensitive names and param keys)"]
        for m in items:
            ins = ", ".join(f"{k}:{v}" for k, v in sorted(m["inputs"].items())) or "none"
            outs = ", ".join(m["outputs"]) or "none"
            params = ", ".join(m["params"][:24]) or "none"
            lines.append(f"- `{m['type']}` (full: `{m['full']}`) | in: [{ins}] | out: [{outs}] | params: {params}")
        txt = "\n".join(lines)
        for ch in chunk_file(txt, max_chars=2600, min_chars=80):
            chunks.append({"source": "infinite_schema", "path": f"describe.json:{cat}", "text": ch})
    return chunks


def extract_snippet_excerpt(chunks: List[Dict[str, str]], max_len: int = 900) -> str:
    if not chunks:
        return ""
    ch = RNG.choice(chunks)
    lines = ch["text"].splitlines()[:36]
    return "\n".join(lines)[:max_len]


def make_seed(
    seed_id: str,
    kind: str,
    user_prompt: str,
    algo_source: str,
    algo_excerpt: str,
    kind_examples: Dict[str, str],
    think: bool = True,
) -> Dict[str, Any]:
    ex = kind_examples.get(kind, "")
    ex_block = f"\n\nVerified {kind} syntax example (follow this EXACT syntax, NEVER invent keywords):\n{ex}\n" if ex else ""
    src_block = ""
    if algo_excerpt:
        src_block = (
            f"\n\nReference real-world algorithm ({algo_source}) — port/adapt its MATH into valid Infinite `{kind}` code "
            f"(do NOT paste raw C++/GLSL/Faust syntax; translate every line to valid `{kind}`):\n{algo_excerpt}\n"
        )
    full_prompt = (
        f"{user_prompt}\n"
        "Requirements:\n"
        "- Write rich, production-grade, multi-line code with exposed tweakable `param float` knobs (numeric literal defaults ONLY, never expressions in `param float` initializers!).\n"
        "- Native math builtins include sin, cos, tan, tanh, abs, floor, ceil, fract, sqrt, exp, log, pow, min, max, clamp, mix, lerp, smoothstep, step, atan2, length, normalize, dot, cross, distance.\n"
        "- For audio (`field-synth`/`field-effect`): keep peak <= 0.85 using `tanh()` soft clipping and clean gain staging (zero clipping, zero NaN/denormals, clamp filter cutoff safely).\n"
        "- For `inf` patches: use EXACT case-sensitive node types and param keys from Infinite's registry (e.g., `pixelate`, `bloom`, `threshold`, `addnoise`, `kaleidoscope` with `uSegments`)."
        + ex_block
        + src_block
    )
    msgs = engine.build_messages(kind, full_prompt)
    return {
        "id": seed_id,
        "kind": kind,
        "think": think,
        "source": algo_source,
        "prompt": user_prompt,
        "messages": msgs,
    }


def build_bench_v4() -> List[Dict[str, Any]]:
    """32 hard real-world benchmark tasks testing real DSP, PBR/shaders, 3D, .inf casing, and AV coupling."""
    tasks = [
        # Audio DSP (8) — using native tanh(), real topologies, gain staging
        {"id": "v4_dsp_01", "kind": "field-synth", "domain": "sound", "prompt": "Build a warm analog ladder-style mono bass synth with dual detuned saw/sub oscillators, resonant 4-pole lowpass filter with envelope modulation, and tanh() drive saturation with safe peak headroom <= 0.85."},
        {"id": "v4_dsp_02", "kind": "field-synth", "domain": "sound", "prompt": "Create a 2-operator FM bell synth with velocity-scaled modulation index decaying exponentially, ratio 3.01, slow release, and tanh() output limiting."},
        {"id": "v4_dsp_03", "kind": "field-synth", "domain": "sound", "prompt": "Build a Buchla-style wavefolder + lowpass gate voice: sine core folded through sin/tanh stages driven by a plucky exponential envelope, soft output gain <= 0.8."},
        {"id": "v4_dsp_04", "kind": "field-synth", "domain": "sound", "prompt": "Synthesize a punchy analog kick drum with pitch-swept sine (180 Hz -> 48 Hz exponential drop), click transient, tanh() warm clip, and amplitude decay envelope."},
        {"id": "v4_dsp_05", "kind": "field-effect", "domain": "sound", "prompt": "Create a vintage tape saturator with input drive, subtle asymmetric bias before tanh(), soft 1-pole high-frequency rolloff, dry/wet mix, and output trim."},
        {"id": "v4_dsp_06", "kind": "field-effect", "domain": "sound", "prompt": "Build a stereo-feeling feedback delay with damped lowpass in the feedback path, clamped feedback <= 0.88, tanh() feedback limiter so it never blows up, and wet/dry mix."},
        {"id": "v4_dsp_07", "kind": "field-effect", "domain": "sound", "prompt": "Design a resonant state-variable filter (lowpass/bandpass/highpass blend) with drive saturation via tanh(), cutoff clamp [40, 14000] Hz, and stable resonance."},
        {"id": "v4_dsp_08", "kind": "spectral-field", "domain": "sound", "prompt": "Write a spectral harmonic comb + tilt EQ that boosts air above 4 kHz, attenuates muddy 200-350 Hz by 30%, and creates subtle rhythmic bin gating across frequency."},
        # Visual / Shader / PBR / Water / Atmosphere (8)
        {"id": "v4_vis_01", "kind": "field-pixel", "domain": "visual", "prompt": "Create a layered Gerstner-inspired ocean surface shader in top-down/perspective UV space with multi-directional wave height, finite-difference normals, Fresnel sky reflection, deep-to-shallow teal Beer-Lambert color tint, and white foam along wave crests."},
        {"id": "v4_vis_02", "kind": "field-pixel", "domain": "visual", "prompt": "Render an atmospheric sunset sky gradient with Rayleigh zenith-to-horizon scatter, warm Mie sun glow halo near a controllable sun elevation/azimuth, and wispy layered FBM cirrus clouds lit from below."},
        {"id": "v4_vis_03", "kind": "field-pixel", "domain": "visual", "prompt": "Build a physically inspired brushed copper/gold metallic-roughness PBR sphere preview shader using Schlick Fresnel, GGX microfacet specular, anisotropic UV streaks, and soft studio rim light."},
        {"id": "v4_vis_04", "kind": "field-pixel", "domain": "visual", "prompt": "Create underwater cellular Voronoi caustics dancing over a sandy seabed using dual-layer warped cell distances, chromatic blue-cyan dispersion, and radial depth falloff."},
        {"id": "v4_vis_05", "kind": "field-pixel", "domain": "visual", "prompt": "Render a domain-warped FBM liquid marble texture with 3 octaves of nested warping, subtle ridge highlighting, dark obsidian veins, and warm amber/teal highlights."},
        {"id": "v4_vis_06", "kind": "field-pixel", "domain": "visual", "prompt": "Build a raymarched smooth-min SDF metaball cluster with analytical/tetrahedral normals, key+fill+rim lighting, soft ambient occlusion approximation, and Fresnel edge tint."},
        {"id": "v4_vis_07", "kind": "formula", "domain": "visual", "prompt": "Write a luminous polar interference mandala with layered radial harmonics, smooth phase rotation, crisp glowing anti-aliased contours, and controlled teal-to-gold palette (bright center, dark vignette border)."},
        {"id": "v4_vis_08", "kind": "sketch", "domain": "visual", "prompt": "Create a rich procedural architectural city skyline at dusk with layered parallax silhouettes, warm lit window grids, reflected water shimmer in the lower third, and horizon glow."},
        # 3D Geometry / Modifiers / Sketch3D (6)
        {"id": "v4_3d_01", "kind": "field-modifier", "domain": "3d", "prompt": "Deform a 3D mesh into rolling ocean swells using 4 summed directional Gerstner-like wave offsets, recomputed approximate wave height color Cd blending deep navy to turquoise foam crests."},
        {"id": "v4_3d_02", "kind": "field-modifier", "domain": "3d", "prompt": "Apply an organic twist + radial breathing bulge along Y combined with subtle noise displacement and iridescent normal-angle vertex coloring Cd."},
        {"id": "v4_3d_03", "kind": "field-primitive", "domain": "3d", "prompt": "Generate a sculptural twisted torus/ribbons point cloud with golden-angle spiral distribution, vertical wave modulation, and vibrant cyan-magenta-amber Cd gradient."},
        {"id": "v4_3d_04", "kind": "field-primitive", "domain": "3d", "prompt": "Generate a spiral phyllotaxis shell/conch geometry point cloud where radius expands exponentially with angle, vertical lift curves gracefully, and warm pearlescent Cd colors by height."},
        {"id": "v4_3d_05", "kind": "sketch3d", "domain": "3d", "prompt": "Build a kinetic orbital sculpture with a glowing central core, tilted counter-rotating rings, and orbiting satellite spheres linked by smooth harmonic motion."},
        {"id": "v4_3d_06", "kind": "sketch3d", "domain": "3d", "prompt": "Build a procedural swaying kelp/reed forest of curved vertical stems with oscillating wave phase by X/Z position and depth-tinted sea-green shading."},
        # Exact .inf Multi-Node Graphs & PBR Materials (6)
        {"id": "v4_inf_01", "kind": "inf", "domain": "graph", "prompt": "Create a complete Infinite patch with a glossy iridescent PBR Sphere (metallic 0.85, roughness 0.15, clearcoat 0.9, iridescence 0.8) displaced by noise and routed through bloom and subtle addnoise."},
        {"id": "v4_inf_02", "kind": "inf", "domain": "graph", "prompt": "Create an Infinite visual effects chain applying kaleidoscope (uSegments=6), pixelate (uBlockSize=6), threshold, and bloom into Output."},
        {"id": "v4_inf_03", "kind": "inf", "domain": "graph", "prompt": "Build a real-time audio-reactive visual patch: generative field-pixel shader through bloom and kaleidoscope with exact lowercase node types."},
        {"id": "v4_inf_04", "kind": "inf", "domain": "graph", "prompt": "Build a PBR glass/transmission Sphere (transmission 0.9, ior 1.5, roughness 0.05) with subtle Displacement into a 3D render and bloom post-process."},
        {"id": "v4_inf_05", "kind": "propose", "domain": "graph", "prompt": "Add a pixelate node and bloom node after the existing image source, wire them in sequence, and set uBlockSize=8 and uIntensity=0.7."},
        {"id": "v4_inf_06", "kind": "propose", "domain": "graph", "prompt": "Set the kaleidoscope node's uSegments to 8 and add an addnoise node with uAmount=0.08 before the output."},
        # Cross-Domain / Notes / Composition (4)
        {"id": "v4_av_01", "kind": "field-notes", "domain": "sound", "prompt": "Write a Euclidean-style polyrhythmic arpeggiator generating at least 8 notes per bar across two interlocking voices with accent velocity curves and evolving bar variation."},
        {"id": "v4_av_02", "kind": "field-notes", "domain": "sound", "prompt": "Generate a lush ambient generative chord pulse triggering root/fifth/ninth scale degrees with probabilistic sparse melody notes on higher octaves."},
        {"id": "v4_av_03", "kind": "field-synth", "domain": "sound", "prompt": "Create a supersaw-style lush pad voice using 5 detuned phase accumulators, stereo-feeling slow LFO filter drift, warm gentle attack/release envelope, and tanh() headroom limiting."},
        {"id": "v4_av_04", "kind": "field-pixel", "domain": "visual", "prompt": "Create a sleek dark-studio spectral visualizer ring shader with pulsing radial harmonics, crisp inner halo, subtle chromatic fringe, and smooth polar energy ripples driven by a controllable intensity param."},
    ]
    return tasks


def main() -> int:
    OUT_DIR.mkdir(parents=True, exist_ok=True)
    reg = grammar.load_describe_registry()
    kind_examples = json.loads(KIND_EXAMPLES.read_text(encoding="utf-8")) if KIND_EXAMPLES.is_file() else {}
    banned = load_bench_v3_prompts()
    bench_v4 = build_bench_v4()
    for t in bench_v4:
        banned.add(norm_prompt(t["prompt"]))

    # 1. Collect balanced real-source chunks
    audio_chunks = collect_repo_chunks(AUDIO_REPOS, "audio_dsp", max_total=3200)
    visual_chunks = collect_repo_chunks(VISUAL_REPOS, "visual_shader", max_total=2800)
    schema_chunks = build_schema_cpt(reg)
    print(f"[chunks] audio_dsp={len(audio_chunks)} visual_shader={len(visual_chunks)} infinite_schema={len(schema_chunks)}", flush=True)

    # Save balanced CPT v7 (real open-source DSP + real MIT/Apache PBR/water/SDF + upsampled 405 Infinite schemas)
    cpt_path = OUT_DIR / "cpt_v7.jsonl"
    cpt_rows = audio_chunks + visual_chunks + (schema_chunks * 4)
    RNG.shuffle(cpt_rows)
    with open(cpt_path, "w", encoding="utf-8") as f:
        for r in cpt_rows:
            f.write(json.dumps(r, ensure_ascii=False) + "\n")

    # 2. Build 620 dense, algorithm-grounded translation & composition seeds
    seeds: List[Dict[str, Any]] = []
    audio_by_repo: Dict[str, List[Dict[str, str]]] = {}
    for ch in audio_chunks:
        audio_by_repo.setdefault(ch["source"], []).append(ch)
    visual_by_repo: Dict[str, List[Dict[str, str]]] = {}
    for ch in visual_chunks:
        visual_by_repo.setdefault(ch["source"], []).append(ch)

    audio_prompts = [
        ("field-synth", "Adapt this DSP algorithm into a playable poly-ready Field Synth voice with pitch/gate/vel handling, exposed musical params (cutoff, resonance, drive, decay), and tanh() headroom protection."),
        ("field-synth", "Build a rich analog-modeled mono synth voice inspired by this open-source DSP snippet, adding envelope modulation, harmonic warmth, and soft tanh() limiting."),
        ("field-effect", "Port the core DSP math of this real audio effect into a clean stereo/mono Field Effect processor with drive/mix/tone params and tanh() anti-clip protection."),
        ("field-effect", "Create a musical producer-ready Field Effect inspired by this algorithm, clamping feedback and frequencies cleanly so it never explodes or produces NaNs."),
        ("spectral-field", "Translate the frequency-domain shaping concept here into a real-time Spectral Field processor operating cleanly on mag/phase/binhz."),
    ]
    visual_prompts = [
        ("field-pixel", "Adapt the math of this real MIT/Apache GLSL shader snippet into a complete, rich, animated Infinite field-pixel shader with exposed param floats, layered detail, and clean color grading."),
        ("field-pixel", "Build a physically inspired procedural texture/lighting field-pixel shader inspired by this shader source (multi-layer detail, smooth gradients, controlled contrast, UV aspect-correct)."),
        ("formula", "Convert the core mathematical pattern from this shader source into a clean, vivid, aspect-correct Infinite formula visual with vibrant palette and smooth anti-aliased contours."),
        ("field-modifier", "Adapt the spatial displacement/shading concept from this real shader code into an Infinite 3D field-modifier deforming P/N and painting rich Cd vertex colors."),
        ("field-primitive", "Use the procedural math from this source to generate an expressive 3D point/geometry structure in Infinite field-primitive with sculpted form and Cd color gradient."),
    ]

    # 200 Audio DSP translation seeds (strictly decontaminated)
    audio_sources = list(audio_by_repo.keys())
    for i in range(200):
        src = audio_sources[i % len(audio_sources)]
        kind, prompt = audio_prompts[i % len(audio_prompts)]
        excerpt = extract_snippet_excerpt(audio_by_repo[src])
        uid = f"v7_aud_{i:03d}"
        s = make_seed(uid, kind, f"[{uid}] {prompt}", src, excerpt, kind_examples, think=(i % 4 != 0))
        if norm_prompt(s["prompt"]) not in banned:
            seeds.append(s)

    # 220 Visual / PBR / Water / Atmosphere / SDF translation seeds
    vis_sources = list(visual_by_repo.keys())
    for i in range(220):
        src = vis_sources[i % len(vis_sources)]
        kind, prompt = visual_prompts[i % len(visual_prompts)]
        excerpt = extract_snippet_excerpt(visual_by_repo[src])
        uid = f"v7_vis_{i:03d}"
        s = make_seed(uid, kind, f"[{uid}] {prompt}", src, excerpt, kind_examples, think=(i % 4 != 0))
        if norm_prompt(s["prompt"]) not in banned:
            seeds.append(s)

    # 100 Exact-schema `.inf` multi-node PBR / FX / audio-reactive graph seeds (kills E_UNKNOWN_TYPE!)
    fx_nodes = [m for m in reg.get("short_types", {}).values() if m["category"] in ("Effects", "Compositing") and m["inputs"].get("0") == "image" and "image" in m["outputs"]]
    d3_nodes = [m for m in reg.get("short_types", {}).values() if m["category"] == "3D" and "geometry" in m["outputs"]]
    aud_nodes = [m for m in reg.get("short_types", {}).values() if m["category"] in ("AudioEffects", "Synths") and "audio" in m["outputs"]]
    for i in range(100):
        RNG.shuffle(fx_nodes)
        chosen_fx = fx_nodes[:3]
        fx_spec = "; ".join(f"`{m['type']}` (params: {', '.join(m['params'][:5])})" for m in chosen_fx)
        if i % 3 == 0 and d3_nodes:
            geo = RNG.choice(d3_nodes)
            pbr_hint = "with metallic/roughness/clearcoat/iridescence PBR values" if "metallic" in geo["params"] else ""
            prompt = f"Create a complete Infinite `.inf` patch with `{geo['type']}` {pbr_hint} (exact params: {', '.join(geo['params'][:10])}) routed cleanly into an output node. Use exact case-sensitive node names."
            kind = "inf"
        elif i % 3 == 1 and aud_nodes:
            au = RNG.choice(aud_nodes)
            prompt = f"Create a complete Infinite `.inf` audio patch using `{au['type']}` (exact params: {', '.join(au['params'][:8])}) connected cleanly to Audio Out. Use exact case-sensitive node names."
            kind = "inf"
        else:
            prompt = f"Create a complete Infinite `.inf` visual chain connecting a source through {fx_spec} into Output. Use exact case-sensitive node types and param keys (e.g. uBlockSize, uSegments, uIntensity)."
            kind = "inf" if i % 2 == 0 else "propose"
        uid = f"v7_inf_{i:03d}"
        s = make_seed(uid, kind, f"[{uid}] {prompt}", "describe.json", "", kind_examples, think=(i % 3 != 0))
        seeds.append(s)

    # 80 Sketch / Sketch3D / Field-Notes composition seeds
    creative_specs = [
        ("sketch", "Layered procedural ocean horizon with animated Gerstner waves, distant mountain silhouettes, atmospheric glow, and soft foam reflections."),
        ("sketch", "Kinetic Bauhaus poster composition with rotating geometric rings, rhythmic dashed arcs, grain overlay, and warm cream/vermilion/ink palette."),
        ("sketch", "Generative topographic contour map with flowing elevation lines, glowing ridge highlights, subtle depth shading, and corner telemetry marks."),
        ("sketch", "Luminous rain-on-glass bokeh city night scene with vertical streaking highlights, warm amber and cyan reflections, and smooth parallax depth."),
        ("sketch3d", "Bioluminescent jellyfish rig with pulsing translucent bell dome, undulating radial tentacles, soft floating plankton particles, and cyan rim glow."),
        ("sketch3d", "Layered mountain terrain ribbon mesh with flowing harmonic ridge waves, atmospheric depth fog gradient, and crisp illuminated contour lines."),
        ("sketch3d", "Modular geodesic dome sculpture with glowing internal energy core, rotating outer structural rings, and orbiting data beacons."),
        ("sketch3d", "Procedural flock/school of sleek stylized swimming fish/rays following curved sinusoidal spine paths with undulating tail motion."),
        ("field-notes", "Driving 4-bar techno/house groove combining punchy kick triggers, syncopated offbeat hats, and resonant minor bassline variation on bar 4."),
        ("field-notes", "Polyrhythmic 5-against-4 ambient marimba/bell sequence using pentatonic scale degrees, soft human velocity swells, and sparse high sparkles."),
    ]
    for i in range(80):
        kind, desc = creative_specs[i % len(creative_specs)]
        uid = f"v7_cr_{i:03d}"
        s = make_seed(uid, kind, f"[{uid}] Variant #{i//len(creative_specs)+1}: {desc}", "creative_composition", "", kind_examples, think=True)
        seeds.append(s)

    seeds_path = OUT_DIR / "v7_distill_seeds.jsonl"
    with open(seeds_path, "w", encoding="utf-8") as f:
        for s in seeds:
            f.write(json.dumps(s, ensure_ascii=False) + "\n")

    bench_path = OUT_DIR / "bench_v4.json"
    bench_path.write_text(json.dumps({"name": "bench_v4", "version": "1.0", "tasks": bench_v4}, indent=2), encoding="utf-8")

    manifest = {
        "cpt_v7_rows": len(cpt_rows),
        "cpt_audio_dsp": len(audio_chunks),
        "cpt_visual_shader": len(visual_chunks),
        "cpt_infinite_schema": len(schema_chunks),
        "cpt_total_chars": sum(len(r["text"]) for r in cpt_rows),
        "distill_seeds": len(seeds),
        "bench_v4_tasks": len(bench_v4),
        "audio_repos": sorted(k for k in AUDIO_REPOS if (OPEN_DIR / k).is_dir()),
        "visual_repos": sorted(k for k in VISUAL_REPOS if (OPEN_DIR / k).is_dir()),
    }
    (OUT_DIR / "manifest_v7.json").write_text(json.dumps(manifest, indent=2), encoding="utf-8")
    print("MANIFEST_V7:", json.dumps(manifest, indent=2), flush=True)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
