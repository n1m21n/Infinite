#!/usr/bin/env python3
"""Field Coder v5 — Production Corpus Builder (Target: ~10M+ CPT tokens, 5K+ verified SFT, 3.3K+ DPO).

Unifies ALL clean, verified, permissive sources into ONE production package (`field_coder_data_v5.tar.gz`):
  1. **CPT Corpus (`cpt_v5.jsonl`):**
     - All `v4.2` chunks (`2,353` chunks: manuals, connection rules, geometry domains, 3D Realism Spec,
       prior-art DSP, Max `gen~`, `.uhm`, `.ascl`, all 1,035 Scaler 3 voicings, Vital/Diva, ShaperBox,
       MIDI/grooves/TR-909, 203 real shipped Field presets, 495 real `.inf` patches).
     - **Airwindows (MIT)** clean single-file C++ audio DSP (`processDoubleReplacing` / `processReplacing`
       core algorithm bodies — saturation, tape, EQ, reverb, compression, widening!).
     - **DaisySP (MIT)** clean embedded C++ DSP headers & sources (oscillators, SVF/Moog ladder filters,
       physical models, reverbs, delays, drums, dynamics!).
     - **Faust Standard Libraries** (functional DSP math equations — `*.lib`).
     - **All `src/core/field/*.{h,cpp}`** compiler source files so Field Coder learns Field's *exact*
       lexer, parser, IR, bytecode, and runtime rules straight from the ground-truth compiler!
     - **Inigo Quilez–style SDF / 3D Geo-Nodes math reference card** (clean original mathematical formulas).

  2. **Unified SFT Corpus (`sft_v5_{train,valid}.jsonl`, deduplicated & decontaminated):**
     - All `v3/unified` (`3,425` verified SFT rows incl. `1,565+` real C2 `propose` graph edits!)
     - All `v3_1/{3d,visual}` (`1,527` hue/layout/motion-verified rows!)
     - All `v4.2` direct rows (`1,002` rows: 203 shipped presets, 495 real `.inf` patches, 240 exact Scaler 3
       MIDI chord sequencers, 30/30 live-compiled Geo-Nodes 3D / TD 2D / DSP recipes, 22 Spectral EQ!)
     - Strictly deduplicated by normalized `(prompt, completion)` SHA-256 and decontaminated against
       `bench_v1`, `dev_v1`, and all 120 `bench_v3` tasks!

  3. **Preference / DPO Corpus (`dpo_v5_train.jsonl`):**
     - All `3,315` real contrastive `(prompt, chosen, rejected)` pairs from `v3/preference_train.jsonl`!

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
V4_DIR = FC_DIR / "v4"
REPO_ROOT = FC_DIR.parents[1]

for p in (str(THIS_DIR), str(V4_DIR), str(FC_DIR)):
    if p not in sys.path:
        sys.path.insert(0, p)

import universe_data as u4  # noqa: E402

OPEN_SRC = REPO_ROOT / "build" / "field-coder" / "open_sources"
V3_ROOT = REPO_ROOT / "build" / "field-coder" / "v3_from_drive"
V42_DIR = REPO_ROOT / "build" / "field-coder" / "data_v4_2"
OUT_DIR = REPO_ROOT / "build" / "field-coder" / "data_v5"
TAR_PATH = REPO_ROOT / "build" / "field-coder" / "field_coder_data_v5.tar.gz"


def _chunk_text(text: str, source: str, category: str, max_chars: int = 3600) -> List[Dict[str, Any]]:
    text = text.strip()
    if len(text) < 80:
        return []
    out: List[Dict[str, Any]] = []
    for i in range(0, len(text), max_chars):
        part = text[i : i + max_chars].strip()
        if len(part) >= 80:
            out.append({
                "category": category,
                "source": source,
                "heading": f"{Path(source).stem}#{i // max_chars}",
                "text": part,
            })
    return out


def _extract_airwindows_dsp(stats: Dict[str, int], max_plugins: int = 380) -> List[Dict[str, Any]]:
    """Extract clean core DSP math from Airwindows (MIT) MacVST `*Proc.cpp` files."""
    aw_root = OPEN_SRC / "airwindows" / "plugins" / "MacVST"
    if not aw_root.exists():
        aw_root = OPEN_SRC / "airwindows" / "plugins" / "LinuxVST" / "src"
    if not aw_root.exists():
        stats["cpt:airwindows_mit"] = 0
        return []

    files = sorted(aw_root.rglob("*Proc.cpp"))[:max_plugins]
    rows: List[Dict[str, Any]] = []
    for fp in files:
        try:
            txt = fp.read_text(encoding="utf-8", errors="ignore")
        except Exception:
            continue
        # Grab processReplacing / processDoubleReplacing body (pure DSP math, zero boilerplate)
        m = re.search(r"void\s+\w+::processDoubleReplacing\s*\([^)]*\)\s*\{", txt)
        if not m:
            m = re.search(r"void\s+\w+::processReplacing\s*\([^)]*\)\s*\{", txt)
        if not m:
            continue
        body = txt[m.start() : m.start() + 3400].strip()
        name = fp.stem.replace("Proc", "")
        rows.append({
            "category": "mit_dsp_airwindows",
            "source": f"airwindows/{name}",
            "heading": f"Airwindows DSP: {name} (MIT)",
            "text": f"Reference Audio DSP Algorithm (MIT, Airwindows — {name}):\n```cpp\n{body}\n```",
        })
    stats["cpt:airwindows_mit"] = len(rows)
    return rows


def _extract_daisysp(stats: Dict[str, int]) -> List[Dict[str, Any]]:
    """Extract all C++ DSP modules from DaisySP (MIT)."""
    ds_root = OPEN_SRC / "DaisySP" / "Source"
    if not ds_root.exists():
        stats["cpt:daisysp_mit"] = 0
        return []
    rows: List[Dict[str, Any]] = []
    for fp in sorted(ds_root.rglob("*")):
        if fp.suffix.lower() not in (".cpp", ".h"):
            continue
        try:
            txt = fp.read_text(encoding="utf-8", errors="ignore")
        except Exception:
            continue
        rel = fp.relative_to(ds_root)
        # Strip license header comment to keep tokens focused on DSP math
        txt = re.sub(r"^/\*.*?\*/\s*", "", txt, count=1, flags=re.DOTALL)
        chunks = _chunk_text(
            f"Reference Embedded Audio DSP (MIT, DaisySP — {rel}):\n```cpp\n{txt}\n```",
            f"daisysp/{rel}",
            "mit_dsp_daisysp",
            max_chars=3600,
        )
        rows.extend(chunks)
    stats["cpt:daisysp_mit"] = len(rows)
    return rows


def _extract_faust(stats: Dict[str, int]) -> List[Dict[str, Any]]:
    """Extract functional audio DSP equations from Faust standard libraries (`*.lib`)."""
    f_root = OPEN_SRC / "faustlibraries"
    if not f_root.exists():
        stats["cpt:faust_libs"] = 0
        return []
    rows: List[Dict[str, Any]] = []
    for fp in sorted(f_root.glob("*.lib")):
        try:
            txt = fp.read_text(encoding="utf-8", errors="ignore")
        except Exception:
            continue
        chunks = _chunk_text(
            f"Reference Functional DSP Library (Faust — {fp.name}):\n```faust\n{txt}\n```",
            f"faust/{fp.name}",
            "dsp_faust_lib",
            max_chars=3600,
        )
        rows.extend(chunks)
    stats["cpt:faust_libs"] = len(rows)
    return rows


def _extract_field_compiler_source(stats: Dict[str, int]) -> List[Dict[str, Any]]:
    """Include Infinite's exact Field compiler source (`src/core/field/`) as ground-truth CPT."""
    c_root = REPO_ROOT / "src" / "core" / "field"
    if not c_root.exists():
        stats["cpt:field_compiler_src"] = 0
        return []
    rows: List[Dict[str, Any]] = []
    for fp in sorted(c_root.glob("*")):
        if fp.suffix.lower() not in (".h", ".cpp"):
            continue
        try:
            txt = fp.read_text(encoding="utf-8", errors="ignore")
        except Exception:
            continue
        chunks = _chunk_text(
            f"Infinite Field Language Compiler Source ({fp.name}):\n```cpp\n{txt}\n```",
            f"src/core/field/{fp.name}",
            "field_compiler_ground_truth",
            max_chars=3600,
        )
        rows.extend(chunks)
    stats["cpt:field_compiler_src"] = len(rows)
    return rows


def _iq_sdf_reference_card() -> List[Dict[str, Any]]:
    """Original concise mathematical reference of classic 2D/3D SDFs & Geo-Nodes ops."""
    txt = """Classic 2D/3D Signed Distance Functions & Procedural Geometry Math (Field Reference):

2D Primitives (p = vec2(x, y)):
- Circle(r): length(p) - r
- Box(b): q = abs(p) - b; length(max(q, 0.0)) + min(max(q.x, q.y), 0.0)
- Segment(a, b): pa = p - a; ba = b - a; h = clamp(dot(pa, ba) / max(dot(ba, ba), 1e-6), 0.0, 1.0); length(pa - ba * h)
- Ring(r, th): abs(length(p) - r) - th
- Rounded Box(b, r): box(p, b) - r

3D Primitives (p = vec3(x, y, z)):
- Sphere(r): length(p) - r
- Box(b): q = abs(p) - b; length(max(q, 0.0)) + min(max(q.x, max(q.y, q.z)), 0.0)
- Torus(R, r): q = vec2(length(p.xz) - R, p.y); length(q) - r
- Cylinder(r, h): d = abs(vec2(length(p.xz), p.y)) - vec2(r, h); min(max(d.x, d.y), 0.0) + length(max(d, 0.0))
- Cone/Octahedron/Capsule: analytic combinations along axis with clamp(h, 0, 1).

CSG Boolean Operators:
- Union: min(d1, d2)
- Subtraction (d1 minus d2): max(-d1, d2)
- Intersection: max(d1, d2)
- Smooth Minimum (polynomial, k > 0): h = clamp(0.5 + 0.5 * (d2 - d1) / max(k, 1e-4), 0.0, 1.0); mix(d2, d1, h) - k * h * (1.0 - h)
- Onion / Shell: abs(d) - thickness
- Rounding: d - radius
- Domain Repetition: q = mod(p + 0.5 * c, c) - 0.5 * c
- Twist (Y-axis): ang = k * p.y; rotate(p.xz, ang)
- Bend (X-axis): ang = k * p.x; rotate(p.xy, ang)
- Taper: scale XZ by mix(1.0, topScale, clamp((p.y + 1.0) * 0.5, 0.0, 1.0))

Color Spaces & Tone Mapping (Field Pixel):
- Rec.709 Luminance: dot(rgb, vec3(0.2126, 0.7152, 0.0722))
- Reinhard Tone Map: c / (c + vec3(1.0))
- ACES Filmic Approx: clamp((c * (2.51 * c + 0.03)) / (c * (2.43 * c + 0.59) + 0.14), 0.0, 1.0)
- Linear <-> sRGB Gamma: pow(max(c, 0.0), vec3(1.0 / 2.2)) and pow(max(c, 0.0), vec3(2.2))
- Porter-Duff Multiply: a * b
- Screen: 1.0 - (1.0 - a) * (1.0 - b)
- Overlay: if(a < 0.5, 2.0 * a * b, 1.0 - 2.0 * (1.0 - a) * (1.0 - b))
- Difference: abs(a - b)
- Exclusion: a + b - 2.0 * a * b
"""
    return [{"category": "sdf_math_reference", "source": "sdf_geo_comp_ref", "heading": "SDF/CSG/Color Math", "text": txt.strip()}]


def _load_jsonl(path: Path) -> List[Dict[str, Any]]:
    if not path.exists():
        return []
    out = []
    with open(path, "r", encoding="utf-8") as f:
        for line in f:
            line = line.strip()
            if line:
                out.append(json.loads(line))
    return out


def _sft_dedup_key(row: Dict[str, Any]) -> str:
    msgs = row.get("messages") or []
    user = next((m.get("content", "") for m in msgs if m.get("role") == "user"), "")
    asst = next((m.get("content", "") for m in reversed(msgs) if m.get("role") == "assistant"), "")
    norm = re.sub(r"\s+", " ", (user + "|||" + asst).lower()).strip()
    return hashlib.sha256(norm.encode("utf-8")).hexdigest()


def main(argv: Optional[List[str]] = None) -> int:
    ap = argparse.ArgumentParser(description="Build Field Coder v5 production corpus")
    ap.add_argument("--seed", type=int, default=42)
    ap.add_argument("--out-dir", type=Path, default=OUT_DIR)
    ap.add_argument("--tar", action="store_true")
    args = ap.parse_args(argv)

    rng = random.Random(args.seed)
    forbid_hash, forbid_p9, forbid_c16 = u4.load_forbidden_index()

    # 1. CPT Corpus (target: ~10M+ tokens!)
    cpt_stats: Dict[str, int] = {}
    cpt_rows: List[Dict[str, Any]] = []
    if (V42_DIR / "cpt_universe_v4_2.jsonl").exists():
        v42_cpt = _load_jsonl(V42_DIR / "cpt_universe_v4_2.jsonl")
        cpt_rows.extend(v42_cpt)
        cpt_stats["cpt:v4_2_base"] = len(v42_cpt)

    cpt_rows.extend(_extract_airwindows_dsp(cpt_stats))
    cpt_rows.extend(_extract_daisysp(cpt_stats))
    cpt_rows.extend(_extract_faust(cpt_stats))
    cpt_rows.extend(_extract_field_compiler_source(cpt_stats))
    sdf_cards = _iq_sdf_reference_card()
    cpt_rows.extend(sdf_cards)
    cpt_stats["cpt:sdf_math_reference"] = len(sdf_cards)

    total_cpt_chars = sum(len(r.get("text", "")) for r in cpt_rows)
    est_cpt_tokens = int(total_cpt_chars / 3.6)  # ~3.6 chars/token typical for mixed code + docs

    # 2. Unified SFT Corpus (v3 verified + v3.1 visual/3d + v4.2 real presets/patches/Scaler3/recipes)
    sft_sources: List[Tuple[str, Path]] = [
        ("v3_unified_train", V3_ROOT / "v3" / "unified" / "train.jsonl"),
        ("v3_unified_valid", V3_ROOT / "v3" / "unified" / "valid.jsonl"),
        ("v3_1_3d_train", V3_ROOT / "v3_1" / "3d" / "train.jsonl"),
        ("v3_1_3d_valid", V3_ROOT / "v3_1" / "3d" / "valid.jsonl"),
        ("v3_1_visual_train", V3_ROOT / "v3_1" / "visual" / "train.jsonl"),
        ("v3_1_visual_valid", V3_ROOT / "v3_1" / "visual" / "valid.jsonl"),
        ("v4_2_direct_train", V42_DIR / "sft_arm_direct_train.jsonl"),
        ("v4_2_direct_valid", V42_DIR / "sft_arm_direct_valid.jsonl"),
    ]
    seen_sft: Set[str] = set()
    sft_all: List[Dict[str, Any]] = []
    sft_src_counts: Dict[str, int] = {}
    dropped_dup = 0
    dropped_contam = 0

    for label, path in sft_sources:
        rows = _load_jsonl(path)
        kept = 0
        for r in rows:
            key = _sft_dedup_key(r)
            if key in seen_sft:
                dropped_dup += 1
                continue
            msgs = r.get("messages") or []
            user = next((m.get("content", "") for m in msgs if m.get("role") == "user"), "")
            asst = next((m.get("content", "") for m in reversed(msgs) if m.get("role") == "assistant"), "")
            if u4.is_contaminated(user, asst, forbid_hash, forbid_p9, forbid_c16):
                dropped_contam += 1
                continue
            seen_sft.add(key)
            r_clean = {
                "domain": r.get("domain", "unknown"),
                "kind": r.get("kind", "unknown"),
                "source": r.get("source", label),
                "origin": label,
                "messages": msgs,
            }
            sft_all.append(r_clean)
            kept += 1
        sft_src_counts[label] = kept

    rng.shuffle(sft_all)
    n_val = max(100, len(sft_all) // 20)  # 5% held-out validation split
    sft_valid = sft_all[:n_val]
    sft_train = sft_all[n_val:]

    # 3. DPO Preference Corpus (real contrastive pairs from v3)
    dpo_rows = _load_jsonl(V3_ROOT / "v3" / "preference_train.jsonl")

    # Save
    out_dir: Path = args.out_dir
    out_dir.mkdir(parents=True, exist_ok=True)
    u4.write_jsonl(out_dir / "cpt_v5.jsonl", cpt_rows)
    u4.write_jsonl(out_dir / "sft_v5_train.jsonl", sft_train)
    u4.write_jsonl(out_dir / "sft_v5_valid.jsonl", sft_valid)
    u4.write_jsonl(out_dir / "dpo_v5_train.jsonl", dpo_rows)

    by_domain: Dict[str, int] = {}
    for r in sft_all:
        d = str(r.get("domain", "unknown"))
        by_domain[d] = by_domain.get(d, 0) + 1

    manifest = {
        "cpt_chunks": len(cpt_rows),
        "cpt_total_chars": total_cpt_chars,
        "cpt_estimated_tokens": est_cpt_tokens,
        "cpt_breakdown": cpt_stats,
        "sft_total_unique_clean": len(sft_all),
        "sft_train": len(sft_train),
        "sft_valid": len(sft_valid),
        "sft_dropped_duplicates": dropped_dup,
        "sft_dropped_contaminated": dropped_contam,
        "sft_by_origin": sft_src_counts,
        "sft_by_domain": by_domain,
        "dpo_pairs": len(dpo_rows),
    }
    (out_dir / "manifest_v5.json").write_text(json.dumps(manifest, indent=2), encoding="utf-8")

    if args.tar:
        TAR_PATH.parent.mkdir(parents=True, exist_ok=True)
        with tarfile.open(TAR_PATH, "w:gz") as tf:
            for p in sorted(out_dir.glob("*")):
                tf.add(p, arcname=p.name)
        print(f"Packaged: {TAR_PATH} ({TAR_PATH.stat().st_size / (1024 * 1024):.2f} MB)")

    print(json.dumps(manifest, indent=2))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
