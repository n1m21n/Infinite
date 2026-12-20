#!/usr/bin/env python3
"""Field Coder v5.1 — Full Target-Production Corpus Builder.

Reaches ALL production dataset targets with 100% clean, high-signal creative/DSP/3D/music data:
  - **CPT (`cpt_v5_1.jsonl`):** **10M–15M+ tokens** (zero web junk!):
      * All v5.0 CPT chunks (manuals, parity docs, Field compiler C++, Airwindows MIT,
        DaisySP MIT, Faust libs, Max gen~, .uhm, .ascl, 1,035 Scaler 3 voicings, Vital/Diva,
        ShaperBox, 203 shipped Field presets, 495 real .inf patches, SDF/CSG/Color ref)
      * **Mutable Instruments (`eurorack`, MIT):** Plaits, Braids, Rings, Clouds, Elements,
        Warps, Ripples, Marbles, Peaks, Tides, Stages DSP engines
      * **STK (`stk`, MIT-like):** Physical modeling waveguides, reverbs, filters, instruments
      * **Signalsmith DSP (`signalsmith-dsp`, MIT):** Modern STFT, FFT, reverb, delay, curves
      * **Cycfi Q (`q`, MIT):** Filters, pitch detection, envelopes, dynamics
      * **glsl-blend (`glsl-blend`, MIT):** Photoshop blend modes in GLSL
      * **Infinite's OWN `src/nodes/*.cpp`:** Ground-truth implementation of Infinite's 403 nodes
        (3D, geometry, compositing, audio FX, synths, shaders)!
  - **SFT (`sft_v5_1_{train,valid}.jsonl`):** **5,500+ unique, clean, decontaminated rows**
      (unlocking ALL remaining website `.inf` patches + ALL 1,035 exact Scaler 3 MIDI progressions!)
  - **DPO (`dpo_v5_1_train.jsonl`):** **3,315 real contrastive preference pairs**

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
V4_DIR = FC_DIR / "v4"
REPO_ROOT = FC_DIR.parents[1]

for p in (str(THIS_DIR), str(V4_DIR), str(FC_DIR)):
    if p not in sys.path:
        sys.path.insert(0, p)

import build_v5 as b5  # noqa: E402
import universe_data as u4  # noqa: E402
import universe_v4_1 as u41  # noqa: E402
import universe_v4_2 as u42  # noqa: E402

OPEN_SRC = REPO_ROOT / "build" / "field-coder" / "open_sources"
V5_DIR = REPO_ROOT / "build" / "field-coder" / "data_v5"
OUT_DIR = REPO_ROOT / "build" / "field-coder" / "data_v5_1"
TAR_PATH = REPO_ROOT / "build" / "field-coder" / "field_coder_data_v5_1.tar.gz"


def _ingest_repo_dsp(
    root: Path,
    subdirs: Optional[List[str]],
    exts: Tuple[str, ...],
    category: str,
    label: str,
    max_chunks: int = 800,
) -> List[Dict[str, Any]]:
    if not root.exists():
        return []
    rows: List[Dict[str, Any]] = []
    search_roots = [root / s for s in subdirs if (root / s).exists()] if subdirs else [root]
    for sr in search_roots:
        for fp in sorted(sr.rglob("*")):
            if len(rows) >= max_chunks:
                return rows
            if not fp.is_file() or fp.suffix.lower() not in exts:
                continue
            # Skip huge generated lookup tables (e.g. `resources.cc`)
            if "resource" in fp.name.lower() or "lut" in fp.name.lower() or fp.stat().st_size > 200_000:
                continue
            try:
                txt = fp.read_text(encoding="utf-8", errors="ignore")
            except Exception:
                continue
            txt = re.sub(r"^/\*.*?\*/\s*", "", txt, count=1, flags=re.DOTALL)
            rel = fp.relative_to(root)
            chunks = b5._chunk_text(f"Reference ({label} — {rel}):\n```cpp\n{txt}\n```", f"{label}/{rel}", category, max_chars=3600)
            for c in chunks:
                if len(rows) >= max_chunks:
                    return rows
                rows.append(c)
    return rows


def main(argv: Optional[List[str]] = None) -> int:
    ap = argparse.ArgumentParser(description="Build Field Coder v5.1 target-production corpus")
    ap.add_argument("--seed", type=int, default=42)
    ap.add_argument("--out-dir", type=Path, default=OUT_DIR)
    ap.add_argument("--tar", action="store_true")
    args = ap.parse_args(argv)

    rng = random.Random(args.seed)
    forbid_hash, forbid_p9, forbid_c16 = u4.load_forbidden_index()

    # ---- 1. CPT Corpus (target: 10M+ tokens!) ----
    cpt_stats: Dict[str, int] = {}
    cpt_rows: List[Dict[str, Any]] = b5._load_jsonl(V5_DIR / "cpt_v5.jsonl")
    cpt_stats["cpt:v5_0_base"] = len(cpt_rows)

    # Mutable Instruments (MIT) legendary synth DSP!
    mi_rows = _ingest_repo_dsp(
        OPEN_SRC / "eurorack",
        ["plaits/dsp", "braids", "rings/dsp", "clouds/dsp", "elements/dsp", "warps/dsp", "ripples", "marbles", "tides2", "stages", "peaks", "stmlib/dsp"],
        (".h", ".cc", ".cpp"),
        "mit_mutable_instruments",
        "mutable_instruments",
        max_chunks=700,
    )
    cpt_rows.extend(mi_rows)
    cpt_stats["cpt:mutable_instruments_mit"] = len(mi_rows)

    # STK physical modeling
    stk_rows = _ingest_repo_dsp(OPEN_SRC / "stk", ["src", "include"], (".h", ".cpp"), "stk_physical_modeling", "stk", max_chunks=450)
    cpt_rows.extend(stk_rows)
    cpt_stats["cpt:stk_physical_modeling"] = len(stk_rows)

    # Signalsmith DSP (MIT) modern STFT/FFT/reverb/delay
    ss_rows = _ingest_repo_dsp(OPEN_SRC / "signalsmith-dsp", None, (".h", ".cpp"), "mit_signalsmith_dsp", "signalsmith-dsp", max_chunks=250)
    cpt_rows.extend(ss_rows)
    cpt_stats["cpt:signalsmith_dsp_mit"] = len(ss_rows)

    # Cycfi Q (MIT)
    q_rows = _ingest_repo_dsp(OPEN_SRC / "q", ["q_lib/include", "q_lib/src"], (".hpp", ".h", ".cpp"), "mit_cycfi_q", "cycfi-q", max_chunks=350)
    cpt_rows.extend(q_rows)
    cpt_stats["cpt:cycfi_q_mit"] = len(q_rows)

    # glsl-blend (MIT) Photoshop blend modes
    gb_rows = _ingest_repo_dsp(OPEN_SRC / "glsl-blend", None, (".glsl",), "mit_glsl_blend", "glsl-blend", max_chunks=120)
    cpt_rows.extend(gb_rows)
    cpt_stats["cpt:glsl_blend_mit"] = len(gb_rows)

    # Infinite's OWN 403 nodes implementation (`src/nodes/`) — 100% ground-truth parity!
    node_rows = _ingest_repo_dsp(REPO_ROOT / "src" / "nodes", None, (".h", ".cpp"), "infinite_node_cpp", "infinite-src-nodes", max_chunks=1800)
    cpt_rows.extend(node_rows)
    cpt_stats["cpt:infinite_src_nodes"] = len(node_rows)

    # Also add remaining Airwindows plugins past the initial 380!
    aw_root = OPEN_SRC / "airwindows" / "plugins" / "MacVST"
    aw_extra = 0
    if aw_root.exists():
        for fp in sorted(aw_root.rglob("*Proc.cpp"))[380:]:
            try:
                txt = fp.read_text(encoding="utf-8", errors="ignore")
            except Exception:
                continue
            m = re.search(r"void\s+\w+::process(?:Double)?Replacing\s*\([^)]*\)\s*\{", txt)
            if not m:
                continue
            name = fp.stem.replace("Proc", "")
            cpt_rows.append({
                "category": "mit_dsp_airwindows_extra",
                "source": f"airwindows/{name}",
                "heading": f"Airwindows DSP: {name} (MIT)",
                "text": f"Reference Audio DSP Algorithm (MIT, Airwindows — {name}):\n```cpp\n{txt[m.start():m.start()+3400].strip()}\n```",
            })
            aw_extra += 1
    cpt_stats["cpt:airwindows_mit_extra"] = aw_extra

    total_cpt_chars = sum(len(r.get("text", "")) for r in cpt_rows)
    est_cpt_tokens = int(total_cpt_chars / 3.6)

    # ---- 2. Unified SFT Corpus (push past 5,500+ unique verified rows!) ----
    sft_rows = b5._load_jsonl(V5_DIR / "sft_v5_train.jsonl") + b5._load_jsonl(V5_DIR / "sft_v5_valid.jsonl")
    seen_sft: Set[str] = {b5._sft_dedup_key(r) for r in sft_rows}
    added_scaler = 0
    added_web = 0
    dropped_contam = 0

    # Unlock ALL 1,035 Scaler 3 exact MIDI chord progressions!
    for it in u41._gen_real_scaler3_notes(rng, limit=1200):
        row = {
            "domain": it["domain"],
            "kind": it["kind"],
            "source": it["source"],
            "origin": "v5_1_scaler3_full",
            "messages": [
                {"role": "system", "content": u41.SYSTEM_PROMPT_DIRECT},
                {"role": "user", "content": it["prompt"]},
                {"role": "assistant", "content": f"```{it['lang']}\n{it['code']}\n```"},
            ],
        }
        key = b5._sft_dedup_key(row)
        if key in seen_sft:
            continue
        if u4.is_contaminated(it["prompt"], it["code"], forbid_hash, forbid_p9, forbid_c16):
            dropped_contam += 1
            continue
        seen_sft.add(key)
        sft_rows.append(row)
        added_scaler += 1

    # Unlock ALL remaining deduplicated website-library `.inf` patches!
    all_inf, _ = u42.harvest_all_real_inf_patches(max_chars=6000, cap_website=1000)
    for ip in all_inf:
        prompt = f"Create a valid `.inf` patch ({ip['name']}) using this node chain: {ip['nodes']}."
        row = {
            "domain": "graph",
            "kind": "inf",
            "source": ip["source"],
            "origin": "v5_1_inf_full",
            "messages": [
                {"role": "system", "content": u41.SYSTEM_PROMPT_DIRECT},
                {"role": "user", "content": prompt},
                {"role": "assistant", "content": f"```inf\n{ip['code']}\n```"},
            ],
        }
        key = b5._sft_dedup_key(row)
        if key in seen_sft:
            continue
        if u4.is_contaminated(prompt, ip["code"], forbid_hash, forbid_p9, forbid_c16):
            dropped_contam += 1
            continue
        seen_sft.add(key)
        sft_rows.append(row)
        added_web += 1

    rng.shuffle(sft_rows)
    n_val = max(150, len(sft_rows) // 20)
    sft_valid = sft_rows[:n_val]
    sft_train = sft_rows[n_val:]

    # ---- 3. DPO ----
    dpo_rows = b5._load_jsonl(V5_DIR / "dpo_v5_train.jsonl")

    # ---- Save & Package ----
    out_dir: Path = args.out_dir
    out_dir.mkdir(parents=True, exist_ok=True)
    u4.write_jsonl(out_dir / "cpt_v5_1.jsonl", cpt_rows)
    u4.write_jsonl(out_dir / "sft_v5_1_train.jsonl", sft_train)
    u4.write_jsonl(out_dir / "sft_v5_1_valid.jsonl", sft_valid)
    u4.write_jsonl(out_dir / "dpo_v5_1_train.jsonl", dpo_rows)

    by_domain: Dict[str, int] = {}
    for r in sft_rows:
        d = str(r.get("domain", "unknown"))
        by_domain[d] = by_domain.get(d, 0) + 1

    manifest = {
        "cpt_chunks": len(cpt_rows),
        "cpt_total_chars": total_cpt_chars,
        "cpt_estimated_tokens": est_cpt_tokens,
        "cpt_breakdown": cpt_stats,
        "sft_total_unique_clean": len(sft_rows),
        "sft_train": len(sft_train),
        "sft_valid": len(sft_valid),
        "sft_added_scaler3_full": added_scaler,
        "sft_added_inf_full": added_web,
        "sft_dropped_contaminated": dropped_contam,
        "sft_by_domain": by_domain,
        "dpo_pairs": len(dpo_rows),
    }
    (out_dir / "manifest_v5_1.json").write_text(json.dumps(manifest, indent=2), encoding="utf-8")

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
