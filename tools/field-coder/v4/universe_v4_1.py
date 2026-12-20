#!/usr/bin/env python3
"""Field Coder v4.1 — Real Shipped Presets + Producer-Grade Universe Builder.

Key upgrades over v4.0 (zero fluff, zero fake TRUE stamps, zero fake rand() chords):
  1. Extracts ALL real production Field presets straight from Infinite's 8 C++ node files:
     FieldPixelNode.cpp, FieldSynthNode.cpp, FieldPrimitiveNode.cpp, FieldSampleNode.cpp,
     FieldElementNode.cpp, FieldNotesNode.cpp, FieldGraphNode.cpp, SpectralFieldNode.cpp
     (plus FieldPatcherStarters.h).
  2. Extracts ALL 81 verified `.inf` patches from `patch-universe-library/` and 17 shipped
     templates from `Infinite.app/Contents/Resources/templates/`.
  3. Encodes REAL Scaler 3 chord voicings using exact `example_root_C4_midi` MIDI note arrays
     (indexed over `beat` — zero fake `rand()*7`!).
  4. Adds quantitative producer-language DSP/EQ/Spectral recipes using real audio engineering
     terms (sub 20-60 Hz, mud 200-450 Hz, harsh presence 2.5-4.5 kHz, air 8-16 kHz, Q, dB, ms).
  5. Exports TWO clean A/B training arms (so Colab Pro tests real hypotheses without wasting credits):
     - Arm A (`sft_arm_spec_*.jsonl`): compact 2-4 line quantitative Engineering Spec -> Code
     - Arm B (`sft_arm_direct_*.jsonl`): direct code (ideal seed for verifier-emergent RLVR/GRPO)
  6. Packages `field_coder_data_v4_1.tar.gz` for Colab Pro.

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
from typing import Any, Dict, List, Optional, Sequence, Set, Tuple

THIS_DIR = Path(__file__).resolve().parent
FC_DIR = THIS_DIR.parent
REPO_ROOT = FC_DIR.parents[1]
INFINITE_ROOT = REPO_ROOT.parent

for p in (str(THIS_DIR), str(FC_DIR)):
    if p not in sys.path:
        sys.path.insert(0, p)

import universe_data as u4  # reuse CPT builders & decontamination

OUT_DIR = REPO_ROOT / "build" / "field-coder" / "data_v4_1"
TAR_PATH = REPO_ROOT / "build" / "field-coder" / "field_coder_data_v4_1.tar.gz"
PATCH_UNIVERSE_DIR = INFINITE_ROOT / "patch-universe-library"
TEMPLATES_DIR = REPO_ROOT / "build-dev" / "Infinite.app" / "Contents" / "Resources" / "templates"

SYSTEM_PROMPT_SPEC = (
    "You are Field Coder, a technical audiovisual DSP/3D/compositing engineer for Infinite.\n"
    "Target audience: experienced producers and technical artists using exact engineering terms "
    "(Hz, dB, Q, ms, MIDI notes, UV/NDC coords, radians, STFT bins, node pins).\n"
    "Field invariants: bare identifiers (no @); `^` is power; `pixel` ends statements with `;`, "
    "`element`/`sample` do not; `param float name = def [lo, hi]`; `state` for memory; "
    "`if(cond,a,b)` ternary; `pi` only in frame (use 3.14159265 in kernels); never mix .xyzw/.rgba.\n"
    "Output format:\n"
    "SPEC:\n<2-4 concise engineering lines: domain, exact math/frequencies/coords, stability>\n"
    "CODE:\n```field\n<runnable code>\n```"
)

SYSTEM_PROMPT_DIRECT = (
    "You are Field Coder, a technical audiovisual DSP/3D/compositing engineer for Infinite.\n"
    "Field invariants: bare identifiers (no @); `^` is power; `pixel` ends statements with `;`, "
    "`element`/`sample` do not; `param float name = def [lo, hi]`; `state` for memory; "
    "`if(cond,a,b)` ternary; `pi` only in frame (use 3.14159265 in kernels); never mix .xyzw/.rgba.\n"
    "Respond ONLY with the runnable code block."
)

FIELD_CPP_SOURCES: List[Tuple[str, str, str]] = [
    ("src/nodes/FieldPixelNode.cpp", "pixel", "field-pixel"),
    ("src/nodes/FieldSynthNode.cpp", "sample", "field-synth"),
    ("src/nodes/FieldSampleNode.cpp", "sample", "field-effect"),
    ("src/nodes/FieldPrimitiveNode.cpp", "element", "field-primitive"),
    ("src/nodes/FieldElementNode.cpp", "element", "field-modifier"),
    ("src/nodes/FieldNotesNode.cpp", "notes", "field-notes"),
    ("src/nodes/FieldGraphNode.cpp", "graph", "field-graph"),
    ("src/nodes/SpectralFieldNode.cpp", "bin", "spectral-field"),
]


# ---------------------------------------------------------------------------
# 1. C++ String-Literal Preset Extractor (real production Field code!)
# ---------------------------------------------------------------------------

def _unescape_cpp_str(s: str) -> str:
    return (
        s.replace("\\n", "\n")
        .replace("\\t", "\t")
        .replace('\\"', '"')
        .replace("\\\\", "\\")
    )


def _extract_cpp_presets_from_file(path: Path, domain: str, kind: str) -> List[Dict[str, str]]:
    """Parse `{ "Name", "line1\\n" "line2\\n" }` entries inside `Presets()` blocks."""
    if not path.exists():
        return []
    text = path.read_text(encoding="utf-8", errors="ignore")
    results: List[Dict[str, str]] = []

    # Locate every `Presets()` table initializer `{ ... };`
    for m in re.finditer(r"k\w*Presets\s*=\s*\{", text):
        start = m.end()
        depth = 1
        i = start
        while i < len(text) and depth > 0:
            ch = text[i]
            if ch == '"':
                i += 1
                while i < len(text):
                    if text[i] == "\\" and i + 1 < len(text):
                        i += 2
                        continue
                    if text[i] == '"':
                        break
                    i += 1
            elif ch == "{":
                depth += 1
            elif ch == "}":
                depth -= 1
            i += 1
        block = text[start : i - 1]

        # Extract top-level `{ "name", "code..." }` pairs
        j = 0
        while j < len(block):
            if block[j] == "{":
                entry_start = j + 1
                ed = 1
                k = entry_start
                while k < len(block) and ed > 0:
                    c = block[k]
                    if c == '"':
                        k += 1
                        while k < len(block):
                            if block[k] == "\\" and k + 1 < len(block):
                                k += 2
                                continue
                            if block[k] == '"':
                                break
                            k += 1
                    elif c == "{":
                        ed += 1
                    elif c == "}":
                        ed -= 1
                    k += 1
                entry = block[entry_start : k - 1]
                # Extract string literals inside entry
                lits = re.findall(r'"((?:\\.|[^"\\])*)"', entry)
                if len(lits) >= 2:
                    name = _unescape_cpp_str(lits[0]).strip()
                    code = "".join(_unescape_cpp_str(x) for x in lits[1:]).strip()
                    # Sanity check: real Field code has `=` or `(` and isn't just a short label
                    if name and len(code) >= 12 and ("=" in code or "(" in code):
                        results.append({
                            "name": name,
                            "code": code,
                            "domain": domain,
                            "kind": kind,
                            "source": path.name,
                        })
                j = k
            else:
                j += 1

    # Deduplicate by (kind, name, code hash)
    seen: Set[str] = set()
    unique: List[Dict[str, str]] = []
    for r in results:
        h = hashlib.sha256((r["kind"] + r["name"] + r["code"]).encode("utf-8")).hexdigest()
        if h not in seen:
            seen.add(h)
            unique.append(r)
    return unique


def extract_all_shipped_presets() -> List[Dict[str, str]]:
    all_presets: List[Dict[str, str]] = []
    for rel, dom, kind in FIELD_CPP_SOURCES:
        all_presets.extend(_extract_cpp_presets_from_file(REPO_ROOT / rel, dom, kind))
    return all_presets


def _summarize_code_spec(preset: Dict[str, str]) -> str:
    """Derive a genuine, non-templated engineering spec directly from the real code AST/text."""
    code = preset["code"]
    params = re.findall(r"param\s+float\s+(\w+)\s*=\s*([^\s\[;]+)\s*(\[[^\]]+\])?", code)
    states = re.findall(r"state\s+float\s+(\w+(?:\[\d+\])?)", code)
    inputs = re.findall(r"input\s+\w+\s+\w+\s+(\w+)", code)
    first_comment = ""
    for ln in code.splitlines():
        st = ln.strip()
        if st.startswith("#") or st.startswith("//"):
            first_comment = st.lstrip("#/").strip()
            break
    lines = [f"- Domain/node: {preset['domain']} ({preset['kind']})"]
    if first_comment:
        lines.append(f"- Mechanism: {first_comment[:140]}")
    if inputs:
        lines.append(f"- Extra inputs: {', '.join(inputs[:6])}")
    if params:
        p_txt = ", ".join(f"{n}={d}{(' ' + r) if r else ''}" for n, d, r in params[:8])
        lines.append(f"- Params: {p_txt}")
    if states:
        lines.append(f"- State cells: {', '.join(states[:6])}")
    return "\n".join(lines[:4])


# ---------------------------------------------------------------------------
# 2. Real Verified `.inf` Patches (patch-universe-library + shipped templates)
# ---------------------------------------------------------------------------

def extract_real_inf_patches() -> List[Dict[str, str]]:
    patches: List[Dict[str, str]] = []
    # Manifest-annotated patch-universe-library
    manifest = PATCH_UNIVERSE_DIR / "manifest.jsonl"
    if manifest.exists():
        for line in manifest.read_text(encoding="utf-8", errors="ignore").splitlines():
            line = line.strip()
            if not line:
                continue
            try:
                rec = json.loads(line)
            except Exception:
                continue
            fp = PATCH_UNIVERSE_DIR / str(rec.get("file", ""))
            if not fp.exists() or not rec.get("stable", True):
                continue
            txt = fp.read_text(encoding="utf-8", errors="ignore").strip()
            nodes = rec.get("nodes") or []
            if len(txt) < 30 or len(txt) > 5000 or not nodes:
                continue
            patches.append({
                "name": fp.stem,
                "kind": str(rec.get("kind", "audio")),
                "nodes": " -> ".join(str(x) for x in nodes[:12]),
                "code": txt,
                "source": "patch-universe-library",
            })
    # Shipped app templates
    if TEMPLATES_DIR.exists():
        for fp in sorted(TEMPLATES_DIR.rglob("*.inf")):
            txt = fp.read_text(encoding="utf-8", errors="ignore").strip()
            if 30 <= len(txt) <= 5000:
                nodes = re.findall(r"^node\s+\d+\s+\S+\s+(.+)$", txt, flags=re.MULTILINE)
                patches.append({
                    "name": fp.stem,
                    "kind": "template",
                    "nodes": ", ".join(n.strip() for n in nodes[:12]) or fp.stem,
                    "code": txt,
                    "source": "shipped-template",
                })
    return patches


# ---------------------------------------------------------------------------
# 3. REAL Scaler 3 MIDI Chord Voicing Encoders (NO fake rand()*7!)
# ---------------------------------------------------------------------------

def _gen_real_scaler3_notes(rng: random.Random, limit: int = 240) -> List[Dict[str, str]]:
    """Generate Field Notes sequencers encoding EXACT Scaler 3 MIDI chord voicings over `beat`."""
    chord_json = u4.SCALER3_DIR / "scaler3_chord_progressions.json"
    if not chord_json.exists():
        return []
    items = json.loads(chord_json.read_text(encoding="utf-8", errors="ignore"))
    valid = [
        x for x in items
        if isinstance(x, dict) and isinstance(x.get("voicings"), list) and len(x["voicings"]) >= 2
        and all(isinstance(v, dict) and v.get("example_root_C4_midi") for v in x["voicings"][:4])
    ]
    rng.shuffle(valid)
    out: List[Dict[str, str]] = []
    for item in valid[:limit]:
        name = str(item.get("name", "progression"))
        scale = str(item.get("scale_mode", "C minor"))
        genre = str(item.get("genre", "electronic"))
        chords = item["voicings"][:4]
        n_chords = len(chords)
        step_beats = rng.choice([2, 4])
        cycle = n_chords * step_beats
        vel = round(rng.uniform(0.68, 0.88), 2)

        desc_parts = []
        code_lines = [
            f"bar = floor(beat / {step_beats}) % {n_chords}",
            f"if (tick({step_beats}) > 0.5) {{",
        ]
        for ci, ch in enumerate(chords):
            midi_list = [int(m) for m in ch["example_root_C4_midi"][:4] if 24 <= int(m) <= 108]
            note_names = ch.get("example_root_C4_notes") or [str(m) for m in midi_list]
            if not midi_list:
                continue
            desc_parts.append(f"chord {ci+1}: {note_names[:4]} (MIDI {midi_list})")
            cond = f"bar == {ci}"
            code_lines.append(f"    if ({cond}) {{")
            for m in midi_list:
                code_lines.append(f"        note({m}, {vel}, {step_beats})")
            code_lines.append("    }")
        code_lines.append("}")
        code = "\n".join(code_lines)

        prompt = (
            f"Program a Field Notes chord sequencer playing the exact {n_chords}-chord '{name}' "
            f"progression ({genre}, {scale}), {step_beats} beats per chord: {'; '.join(desc_parts)}."
        )
        spec = (
            f"- Domain/node: notes (field-notes)\n"
            f"- Cycle: {n_chords} chords x {step_beats} beats = {cycle} beats total via `floor(beat / {step_beats}) % {n_chords}`\n"
            f"- Exact MIDI voicings: {'; '.join(str(ch['example_root_C4_midi'][:4]) for ch in chords)}\n"
            f"- Trigger: edge-only `tick({step_beats}) > 0.5` at velocity {vel}"
        )
        out.append({"domain": "notes", "kind": "field-notes", "source": "scaler3_exact_midi", "prompt": prompt, "spec": spec, "code": code, "lang": "field"})
    return out


# ---------------------------------------------------------------------------
# 4. Producer-Language Audio DSP / EQ / STFT / Dynamics Recipes (real Hz/dB/Q/ms!)
# ---------------------------------------------------------------------------

def _gen_producer_dsp_examples(rng: random.Random) -> List[Dict[str, str]]:
    """Quantitative producer prompts translating real mixing/synthesis jargon into Field DSP."""
    out: List[Dict[str, str]] = []

    # A. Spectral Field EQ moves using REAL producer frequency bands
    eq_bands = [
        ("sub-rumble below 35 Hz", 35.0, "highpass", "remove DC/sub rumble below 35 Hz to free limiter headroom"),
        ("low-end mud around 250-350 Hz", 300.0, "cut", "attenuate boxiness/mud (-4.5 dB bell) in 200-400 Hz"),
        ("boxy lower-mids at 480 Hz", 480.0, "cut", "carve vocal/synth space at 480 Hz"),
        ("harsh upper-mid resonance at 3.2 kHz", 3200.0, "cut", "tame ear-fatiguing 2.5-4.5 kHz presence spike"),
        ("nasal peak at 1.4 kHz", 1400.0, "cut", "smooth nasal midrange buildup"),
        ("sibilance band around 6.8 kHz", 6800.0, "cut", "de-ess harsh sibilant energy above 6 kHz"),
        ("presence clarity at 2.8 kHz", 2800.0, "boost", "bring lead forward slightly in mix"),
        ("high-end air shelf above 11 kHz", 11000.0, "shelf", "add silky brilliance/air above 11 kHz"),
    ]
    for desc, hz, mode, reason in eq_bands:
        for db in ([3.0, 4.5, 6.0] if mode in ("cut", "boost", "shelf") else [0.0]):
            gain_lin = round(10.0 ** ((-db if mode == "cut" else db) / 20.0), 4)
            if mode == "highpass":
                code = (
                    f"param float cutoffHz = {hz} [20.0, 400.0]\n"
                    f"param float slopeHz = 18.0 [4.0, 120.0]\n"
                    f"mag *= smoothstep(cutoffHz - slopeHz, cutoffHz + slopeHz, binhz)"
                )
                prompt = f"In Spectral Field (`bin` domain), {desc}: high-pass cleanly to save headroom."
                spec = f"- Domain: bin (spectral-field), phase-coherent mag-only\n- Cutoff: {hz} Hz via smoothstep transition\n- Purpose: {reason}"
            elif mode == "shelf":
                code = (
                    f"param float shelfHz = {hz} [4000.0, 16000.0]\n"
                    f"param float gainDb = {db} [-12.0, 12.0]\n"
                    f"w = smoothstep(shelfHz * 0.7, shelfHz * 1.25, binhz)\n"
                    f"mag *= mix(1.0, pow(10.0, gainDb / 20.0), w)"
                )
                prompt = f"In Spectral Field, boost {desc} by +{db} dB for sheen without touching low mids."
                spec = f"- Domain: bin (spectral-field), phase-coherent\n- High shelf: {hz} Hz, +{db} dB ({gain_lin}x linear)\n- Purpose: {reason}"
            else:
                signed_db = -db if mode == "cut" else db
                q_val = round(rng.uniform(1.1, 2.8), 2)
                bw_hz = round(hz / q_val, 1)
                code = (
                    f"param float centerHz = {hz} [60.0, 14000.0]\n"
                    f"param float widthHz = {bw_hz} [20.0, 2500.0]\n"
                    f"param float gainDb = {signed_db} [-18.0, 12.0]\n"
                    f"d = (binhz - centerHz) / max(widthHz, 1.0)\n"
                    f"bell = exp(-0.5 * d * d)\n"
                    f"mag *= pow(10.0, (gainDb * bell) / 20.0)"
                )
                verb = "cut" if mode == "cut" else "boost"
                prompt = f"In Spectral Field, {verb} {desc} by {signed_db:+.1f} dB (Q ≈ {q_val}, BW ≈ {bw_hz} Hz)."
                spec = f"- Domain: bin (spectral-field), Gaussian bell curve\n- Center: {hz} Hz, BW: {bw_hz} Hz (Q={q_val}), Gain: {signed_db:+.1f} dB ({gain_lin}x)\n- Purpose: {reason}"
            out.append({"domain": "bin", "kind": "spectral-field", "source": "producer_spectral_eq", "prompt": prompt, "spec": spec, "code": code, "lang": "field"})

    # B. Producer dynamics / saturation / filter / sidechain moves in Field Effect
    for cutoff in (180.0, 320.0, 650.0, 1200.0, 2800.0, 6000.0):
        drive_db = rng.choice([3.0, 6.0, 9.0, 12.0])
        drive_lin = round(10.0 ** (drive_db / 20.0), 3)
        trim_lin = round(min(0.85, 1.0 / (0.65 + 0.25 * drive_lin)), 3)
        code = (
            f"param float cutoffHz = {cutoff} [40.0, 16000.0]\n"
            f"param float res = 0.65 [0.0, 3.2]\n"
            f"param float drive = {drive_lin} [0.5, 6.0]\n"
            f"param float trim = {trim_lin} [0.1, 1.0]\n"
            f"state float s1 = 0.0\n"
            f"state float s2 = 0.0\n"
            f"fc = clamp(cutoffHz, 40.0, sr * 0.42)\n"
            f"g = clamp(tan(3.14159265 * fc / max(sr, 1.0)), 0.001, 2.0)\n"
            f"x = in * drive - res * s2\n"
            f"x = x / (1.0 + abs(x) * 0.5)\n"
            f"v1 = (x - s1) * (g / (1.0 + g))\n"
            f"y1 = v1 + s1\n"
            f"s1 = y1 + v1\n"
            f"v2 = (y1 - s2) * (g / (1.0 + g))\n"
            f"y2 = v2 + s2\n"
            f"s2 = y2 + v2\n"
            f"out = clamp(y2 * trim, -0.95, 0.95)"
        )
        prompt = (
            f"Write a Field Effect 2-pole ZDF lowpass filter at {int(cutoff)} Hz with +{int(drive_db)} dB "
            f"input drive, resonance 0.65, soft-clipped feedback, and gain-matched trim ({trim_lin})."
        )
        spec = (
            f"- Domain: sample (field-effect), trapezoidal 2-pole ZDF integrator\n"
            f"- Cutoff: {cutoff} Hz clamped <= 0.42*sr; drive={drive_lin}x (+{drive_db} dB)\n"
            f"- Stability: rational soft-clip on feedback + trim={trim_lin} + hard ceiling ±0.95"
        )
        out.append({"domain": "sample", "kind": "field-effect", "source": "producer_zdf_filter", "prompt": prompt, "spec": spec, "code": code, "lang": "field"})

    # C. Sidechain ducking with exact ms release
    for rel_ms in (80.0, 120.0, 180.0, 250.0, 350.0):
        code = (
            f"input sample audio sidechain\n"
            f"param float releaseMs = {rel_ms} [20.0, 800.0]\n"
            f"param float depth = 0.85 [0.0, 1.0]\n"
            f"state float env = 0.0\n"
            f"relCoeff = exp(-1.0 / max(releaseMs * 0.001 * sr, 1.0))\n"
            f"lvl = abs(sidechain)\n"
            f"env = if(lvl > env, env * 0.8 + lvl * 0.2, env * relCoeff)\n"
            f"out = in * clamp(1.0 - env * depth * 2.5, 0.06, 1.0)"
        )
        prompt = f"Write a Field Effect sidechain ducker reading `sidechain` audio input with {int(rel_ms)} ms exponential release and 85% depth."
        spec = (
            f"- Domain: sample (field-effect) w/ `input sample audio sidechain`\n"
            f"- Release coef: exp(-1 / (releaseMs * 0.001 * sr)) -> {rel_ms} ms\n"
            f"- Gain floor clamped at 0.06 (-24 dB) to keep tail audible"
        )
        out.append({"domain": "sample", "kind": "field-effect", "source": "producer_sidechain", "prompt": prompt, "spec": spec, "code": code, "lang": "field"})

    return out


# ---------------------------------------------------------------------------
# Build & Package Two A/B Arms
# ---------------------------------------------------------------------------

def _to_messages(system: str, user: str, assistant: str, meta: Dict[str, Any]) -> Dict[str, Any]:
    return {
        **meta,
        "messages": [
            {"role": "system", "content": system},
            {"role": "user", "content": user},
            {"role": "assistant", "content": assistant},
        ],
    }


def main(argv: Optional[List[str]] = None) -> int:
    ap = argparse.ArgumentParser(description="Build Field Coder v4.1 real-preset + producer-grade dataset")
    ap.add_argument("--seed", type=int, default=42)
    ap.add_argument("--out-dir", type=Path, default=OUT_DIR)
    ap.add_argument("--tar", action="store_true")
    args = ap.parse_args(argv)

    rng = random.Random(args.seed)
    forbid_hash, forbid_p9, forbid_c16 = u4.load_forbidden_index()

    # 1. Full rich CPT corpus (base v4.0 CPT + ALL real shipped Field presets + ALL real .inf patches!)
    cpt_stats: Dict[str, int] = {}
    cpt_rows = u4.build_cpt_corpus(cpt_stats)

    presets = extract_all_shipped_presets()
    for pr in presets:
        cpt_rows.append({
            "category": "shipped_field_preset",
            "source": pr["source"],
            "heading": f"{pr['kind']}: {pr['name']}",
            "text": f"Official Infinite {pr['kind']} ({pr['domain']} domain) Preset — {pr['name']}:\n```field\n{pr['code']}\n```",
        })
    cpt_stats["cpt:shipped_field_presets"] = len(presets)

    inf_patches = extract_real_inf_patches()
    for ip in inf_patches:
        cpt_rows.append({
            "category": "real_inf_patch",
            "source": ip["source"],
            "heading": f"{ip['kind']}: {ip['name']}",
            "text": f"Verified Infinite Patch ({ip['name']}, nodes: {ip['nodes']}):\n```inf\n{ip['code']}\n```",
        })
    cpt_stats["cpt:real_inf_patches"] = len(inf_patches)

    # 2. Collect ALL real, non-templated SFT examples
    items: List[Dict[str, str]] = []

    for pr in presets:
        prompt = f"Write a `{pr['kind']}` ({pr['domain']} domain) kernel for: {pr['name']}."
        items.append({
            "domain": pr["domain"],
            "kind": pr["kind"],
            "source": f"shipped:{pr['source']}",
            "prompt": prompt,
            "spec": _summarize_code_spec(pr),
            "code": pr["code"],
            "lang": "field",
        })

    for ip in inf_patches:
        prompt = f"Create a valid `.inf` patch ({ip['kind']}) using this node chain: {ip['nodes']}."
        spec = f"- Format: infinite-patch 1 (.inf)\n- Node chain: {ip['nodes']}\n- Source: verified {ip['source']}"
        items.append({
            "domain": "graph",
            "kind": "inf",
            "source": ip["source"],
            "prompt": prompt,
            "spec": spec,
            "code": ip["code"],
            "lang": "inf",
        })

    items.extend(_gen_real_scaler3_notes(rng, limit=240))
    items.extend(_gen_producer_dsp_examples(rng))

    # Decontaminate strictly against bench_v1, dev_v1, bench_v3
    clean: List[Dict[str, str]] = []
    dropped = 0
    for it in items:
        if u4.is_contaminated(it["prompt"], it["code"], forbid_hash, forbid_p9, forbid_c16):
            dropped += 1
            continue
        clean.append(it)
    rng.shuffle(clean)

    # Split train/valid
    n_val = max(10, len(clean) // 10)
    val_items = clean[:n_val]
    tr_items = clean[n_val:]

    # Build BOTH A/B training arms
    def _write_arm(name: str, subset: List[Dict[str, str]], use_spec: bool) -> None:
        rows = []
        for it in subset:
            meta = {"domain": it["domain"], "kind": it["kind"], "source": it["source"]}
            if use_spec:
                asst = f"SPEC:\n{it['spec']}\nCODE:\n```{it['lang']}\n{it['code']}\n```"
                rows.append(_to_messages(SYSTEM_PROMPT_SPEC, it["prompt"], asst, meta))
            else:
                asst = f"```{it['lang']}\n{it['code']}\n```"
                rows.append(_to_messages(SYSTEM_PROMPT_DIRECT, it["prompt"], asst, meta))
        u4.write_jsonl(args.out_dir / f"{name}.jsonl", rows)

    args.out_dir.mkdir(parents=True, exist_ok=True)
    u4.write_jsonl(args.out_dir / "cpt_universe_v4_1.jsonl", cpt_rows)
    _write_arm("sft_arm_spec_train", tr_items, use_spec=True)
    _write_arm("sft_arm_spec_valid", val_items, use_spec=True)
    _write_arm("sft_arm_direct_train", tr_items, use_spec=False)
    _write_arm("sft_arm_direct_valid", val_items, use_spec=False)

    # Also save raw JSONL of extracted shipped presets for quick inspection/oracle checking
    u4.write_jsonl(args.out_dir / "shipped_presets_raw.jsonl", presets)

    by_domain: Dict[str, int] = {}
    by_source: Dict[str, int] = {}
    for it in clean:
        by_domain[it["domain"]] = by_domain.get(it["domain"], 0) + 1
        by_source[it["source"]] = by_source.get(it["source"], 0) + 1

    manifest = {
        "cpt_total_chunks": len(cpt_rows),
        "shipped_presets_extracted": len(presets),
        "real_inf_patches_extracted": len(inf_patches),
        "sft_raw": len(items),
        "sft_dropped_contaminated": dropped,
        "sft_train": len(tr_items),
        "sft_valid": len(val_items),
        "sft_by_domain": by_domain,
        "sft_by_source": by_source,
        "cpt_breakdown": cpt_stats,
    }
    (args.out_dir / "manifest_v4_1.json").write_text(json.dumps(manifest, indent=2), encoding="utf-8")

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
