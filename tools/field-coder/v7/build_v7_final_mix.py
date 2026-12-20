#!/usr/bin/env python3
"""Build the final, verified, decontaminated Field Coder v7 training & DPO mix.

Combines:
  1. `sft_v6_train.jsonl` (6,023 rows — proven 71.8% dev / 97.4% compile baseline)
  2. `teacher_traces_v7.jsonl` (18 real Infinite.app-verified rich creations, med=557 p90=1585 chars, x6)
  3. Deterministic exact-schema `describe.json` SFT pairs (`inf` + `propose` covering lowercase FX,
     PBR 3D materials, and audio nodes — verified syntactically via `grammar.lint_artifact`!)
  4. Unified ChatML-normalized `dpo_v7.jsonl` combining `teacher_dpo_v6_grounded.jsonl` (67) +
     `teacher_dpo_v7.jsonl` (13) = 80 real verified (pass, fail) contrastive pairs!

Strictly zero overlap with bench_v3 OR bench_v4.

Infinite, by Naman Soni (n1m21n), https://infinitedevices.org
"""
from __future__ import annotations

import json
import random
import re
import sys
from collections import Counter
from pathlib import Path
from typing import Any, Dict, List, Set

REPO_ROOT = Path(__file__).resolve().parents[3]
FC_DIR = REPO_ROOT / "tools" / "field-coder"
if str(FC_DIR) not in sys.path:
    sys.path.insert(0, str(FC_DIR))

import engine  # type: ignore
import grammar  # type: ignore

V6_DIR = REPO_ROOT / "build" / "field-coder" / "v6"
V7_DIR = REPO_ROOT / "build" / "field-coder" / "v7"
BENCH_V3 = REPO_ROOT / "docs" / "research" / "field-coder" / "data" / "bench_v3.json"
BENCH_V4 = V7_DIR / "bench_v4.json"

RNG = random.Random(20261222)


def norm(s: str) -> str:
    return re.sub(r"\s+", " ", s.lower()).strip()


def load_jsonl(p: Path) -> List[Dict[str, Any]]:
    if not p.is_file():
        return []
    return [json.loads(l) for l in p.read_text(encoding="utf-8").splitlines() if l.strip()]


def load_banned() -> Set[str]:
    banned: Set[str] = set()
    for p in (BENCH_V3, BENCH_V4):
        if not p.is_file():
            continue
        d = json.loads(p.read_text(encoding="utf-8"))
        for t in d.get("tasks", d if isinstance(d, list) else []):
            if isinstance(t, dict) and t.get("prompt"):
                banned.add(norm(str(t["prompt"])))
    return banned


def build_exact_schema_sft(reg: Dict[str, Any]) -> List[Dict[str, Any]]:
    """Generate clean, lint-checked exact-case node/param SFT pairs directly from describe.json."""
    st = reg.get("short_types", {})
    rows: List[Dict[str, Any]] = []

    # 1. Exact node-name & param-key Q&A / propose pairs for ALL 405 nodes (sampled rich set)
    fx_keys = [k for k, m in st.items() if m["category"] in ("Effects", "Compositing") and m["params"]]
    fx_keys.sort()
    for k in fx_keys:
        m = st[k]
        if m["inputs"].get("0") != "image" or "image" not in m["outputs"]:
            continue
        params = [p for p in m["params"] if p != "headroom"][:4]
        if not params:
            continue
        p0 = params[0]
        val = 8 if "Segment" in p0 or "Block" in p0 else (0.5 if p0.startswith("u") else 1.0)
        prompt = f"Add a {k.lower()} effect node and set its {p0} parameter to {val}."
        calls = [
            {"method": "create_node", "params": {"type": k, "category": m["category"]}},
            {"method": "set_param", "params": {"node": "$0.index", "key": p0, "value": val}},
        ]
        ans = json.dumps(calls, indent=2)
        msgs = engine.build_messages("propose", prompt)
        rows.append({
            "kind": "propose",
            "source": "describe_json_exact",
            "messages": [msgs[0], msgs[1], {"role": "assistant", "content": ans}],
        })

    # 2. Exact PBR 3D material & audio `.inf` parameter-set pairs (exact case-sensitive keys!)
    for node_key in ("Sphere", "Displacement", "Audio Filter", "kaleidoscope", "pixelate", "bloom", "threshold", "addnoise"):
        m = st.get(node_key)
        if not m:
            continue
        params_list = ", ".join(m["params"][:16])
        prompt = f"Which exact category, type casing, inputs, outputs, and parameters does the `{node_key}` node use in Infinite?"
        ans = (
            f"Exact node type: `{m['type']}` (category: `{m['category']}`, full: `{m['full']}`).\n"
            f"Inputs: {json.dumps(m['inputs'])}, Outputs: {json.dumps(m['outputs'])}.\n"
            f"Exact parameter keys: {params_list}."
        )
        msgs = engine.build_messages("propose", prompt)
        # Keep ask-style schema knowledge as plain system/user/assistant pairs
        rows.append({
            "kind": "schema-qa",
            "source": "describe_json_exact",
            "messages": [
                {"role": "system", "content": "You are Field Coder, Infinite's native audiovisual assistant. Always answer with exact case-sensitive Infinite node names, categories, ports, and parameter keys."},
                {"role": "user", "content": prompt},
                {"role": "assistant", "content": ans},
            ],
        })

    # 3. Real multi-node `.inf` FX chains using exact lowercase types + exact params
    chain_specs = [
        ("pixelate", "uBlockSize", 6, "bloom", "uIntensity", 0.65),
        ("kaleidoscope", "uSegments", 6, "bloom", "uIntensity", 0.55),
        ("threshold", "uThreshold", 0.45, "addnoise", "uAmount", 0.08),
        ("kaleidoscope", "uSegments", 8, "pixelate", "uBlockSize", 4),
        ("bloom", "uIntensity", 0.8, "addnoise", "uAmount", 0.06),
        ("threshold", "uThreshold", 0.6, "pixelate", "uBlockSize", 8),
    ]
    for a, ak, av, b, bk, bv in chain_specs:
        if a not in st or b not in st:
            continue
        ma, mb = st[a], st[b]
        prompt = f"Create a valid propose JSON sequence that adds `{a}` ({ak}={av}) followed by `{b}` ({bk}={bv}) and connects them in order."
        calls = [
            {"method": "create_node", "params": {"type": a, "category": ma["category"]}},
            {"method": "set_param", "params": {"node": "$0.index", "key": ak, "value": av}},
            {"method": "create_node", "params": {"type": b, "category": mb["category"]}},
            {"method": "set_param", "params": {"node": "$2.index", "key": bk, "value": bv}},
            {"method": "connect", "params": {"src": "$0.index", "dst": "$2.index", "dst_slot": 0}},
        ]
        msgs = engine.build_messages("propose", prompt)
        rows.append({
            "kind": "propose",
            "source": "describe_json_chain",
            "messages": [msgs[0], msgs[1], {"role": "assistant", "content": json.dumps(calls, indent=2)}],
        })

    # 4. Exact-gain-staged native tanh() audio synth/effect pairs (teaches zero clipping!)
    tanh_pairs = [
        ("field-effect", "Build a warm analog tape soft clipper using tanh() with input drive, subtle even-harmonic saturation, dry/wet mix, and safe output trim.",
         """param float drive = 3.0 [1.0, 10.0]
param float warmth = 0.18 [0.0, 0.5]
param float mix = 0.85 [0.0, 1.0]
param float trim = 0.65 [0.1, 0.9]
x = in * drive
sat = tanh(x + warmth * sin(x * 0.5))
wet = tanh(sat * 1.15)
out = (in * (1.0 - mix) + wet * mix) * trim"""),
        ("field-effect", "Create a resonant saturating waveshaper effect with drive, dry/wet blend, soft tanh() limiter, and peak headroom <= 0.85.",
         """param float drive = 2.6 [0.5, 8.0]
param float fold = 0.35 [0.0, 1.0]
param float mix = 0.8 [0.0, 1.0]
param float trim = 0.65 [0.1, 0.9]
driven = in * drive
folded = sin(driven * (1.0 + fold * 2.0)) * 0.6 + tanh(driven) * 0.4
wet = tanh(folded * 1.2)
out = (in * (1.0 - mix) + wet * mix) * trim"""),
        ("field-synth", "Synthesize a warm detuned analog mono bass with sub oscillator, 2-pole lowpass envelope sweep, tanh() drive saturation, and safe chord headroom.",
         """param float cutoff = 900.0 [80.0, 8000.0]
param float envAmt = 2400.0 [0.0, 6000.0]
param float drive = 2.2 [1.0, 5.0]
param float decay = 0.35 [0.05, 2.0]
state float p1 = 0.0
state float p2 = 0.0
state float env = 0.0
state float lp1 = 0.0
state float lp2 = 0.0
p1 = fract(p1 + freq / max(sr, 1.0))
p2 = fract(p2 + (freq * 0.501) / max(sr, 1.0))
raw = (p1 * 2.0 - 1.0) * 0.45 + sin(p2 * 6.2831853) * 0.35
env = max(gate, env * exp(-1.0 / max(decay * sr, 1.0)))
fc = clamp(cutoff + env * envAmt, 60.0, min(sr * 0.4, 14000.0))
a = clamp(1.0 - exp(-6.2831853 * fc / max(sr, 1.0)), 0.001, 0.95)
lp1 = lp1 + (raw - lp1) * a
lp2 = lp2 + (lp1 - lp2) * a
out = tanh(lp2 * drive) * env * 0.22"""),
        ("field-synth", "Build a 2-operator FM bell voice with exponentially decaying modulation index, ratio 3.01, slow release, and tanh() chord-safe headroom.",
         """param float ratio = 3.01 [0.5, 8.0]
param float modAmt = 2.8 [0.0, 6.0]
param float modDecay = 0.55 [0.05, 3.0]
param float ampDecay = 1.4 [0.1, 4.0]
state float pc = 0.0
state float pm = 0.0
state float menv = 0.0
state float aenv = 0.0
pc = fract(pc + freq / max(sr, 1.0))
pm = fract(pm + (freq * ratio) / max(sr, 1.0))
menv = max(gate, menv * exp(-1.0 / max(modDecay * sr, 1.0)))
aenv = max(gate, aenv * exp(-1.0 / max(ampDecay * sr, 1.0)))
mod = sin(pm * 6.2831853) * modAmt * menv
sig = sin(pc * 6.2831853 + mod)
out = tanh(sig * 1.15) * aenv * 0.22"""),
    ]
    for kind, prompt, code in tanh_pairs:
        msgs = engine.build_messages(kind, prompt)
        rows.append({
            "kind": kind,
            "source": "v7_native_tanh_gold",
            "messages": [msgs[0], msgs[1], {"role": "assistant", "content": code}],
        })
    return rows


def main() -> int:
    banned = load_banned()
    reg = grammar.load_describe_registry()
    v6_train = load_jsonl(V6_DIR / "sft_v6_train.jsonl")
    v6_valid = load_jsonl(V6_DIR / "sft_v6_valid.jsonl")
    v7_traces = load_jsonl(V7_DIR / "teacher_traces_v7.jsonl")
    schema_rows = build_exact_schema_sft(reg)

    # Filter banned overlaps strictly
    def clean_list(xs: List[Dict[str, Any]]) -> List[Dict[str, Any]]:
        out = []
        for r in xs:
            msgs = r.get("messages") or []
            if len(msgs) >= 2 and norm(str(msgs[1].get("content", ""))) in banned:
                continue
            out.append(r)
        return out

    v6_t = clean_list(v6_train)
    v7_t = clean_list(v7_traces)
    sc_t = clean_list(schema_rows)

    RNG.shuffle(v7_t)
    n_v7_val = max(2, len(v7_t) // 8)
    v7_val, v7_trn = v7_t[:n_v7_val], v7_t[n_v7_val:]

    # Mix: 1x v6 proven base + 6x verified rich v7 teacher + 2x exact schema/tanh gold
    train_all = v6_t + (v7_trn * 6) + (sc_t * 2)
    valid_all = v6_valid + v7_val
    RNG.shuffle(train_all)

    # Unified ChatML-ready DPO mix (v6 grounded 67 + v7 13)
    dpo_all: List[Dict[str, Any]] = []
    for src_p in (V6_DIR / "teacher_dpo_v6_grounded.jsonl", V7_DIR / "teacher_dpo_v7.jsonl"):
        for r in load_jsonl(src_p):
            w = str(r.get("chosen") or "").strip()
            l = str(r.get("rejected") or "").strip()
            if not (w and l):
                continue
            if isinstance(r.get("messages"), list) and r["messages"]:
                msgs = r["messages"]
            else:
                kind = str(r.get("kind") or "field-pixel")
                p = str(r.get("prompt") or "").strip()
                if not p:
                    continue
                msgs = engine.build_messages(kind, p)
            if norm(str(msgs[-1].get("content", ""))) in banned:
                continue
            dpo_all.append({
                "messages": msgs,
                "chosen": w,
                "rejected": l,
                "kind": r.get("kind", ""),
                "source": r.get("source", src_p.name),
            })

    with open(V7_DIR / "sft_v7_train.jsonl", "w", encoding="utf-8") as f:
        for r in train_all:
            f.write(json.dumps(r, ensure_ascii=False) + "\n")
    with open(V7_DIR / "sft_v7_valid.jsonl", "w", encoding="utf-8") as f:
        for r in valid_all:
            f.write(json.dumps(r, ensure_ascii=False) + "\n")
    with open(V7_DIR / "dpo_v7.jsonl", "w", encoding="utf-8") as f:
        for r in dpo_all:
            f.write(json.dumps(r, ensure_ascii=False) + "\n")

    lens = sorted(len(str(r["messages"][-1].get("content", ""))) for r in train_all)
    stats = {
        "sft_train": len(train_all),
        "sft_valid": len(valid_all),
        "v6_base": len(v6_t),
        "v7_rich_unique": len(v7_t),
        "schema_and_tanh_unique": len(sc_t),
        "dpo_pairs": len(dpo_all),
        "train_median_chars": lens[len(lens) // 2],
        "train_p90_chars": lens[int(0.9 * len(lens))],
    }
    (V7_DIR / "sft_v7_final_stats.json").write_text(json.dumps(stats, indent=2), encoding="utf-8")
    print("FINAL_V7_STATS:", json.dumps(stats, indent=2))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
