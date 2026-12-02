#!/usr/bin/env python3
"""Block 4 v3 dataset generator: C2-native graph pairs + perceptual SFT & DPO.

Builds:
  1. C2-native graph dataset (~3,000 pairs):
     (start_patch + C4 live_state + C4 node_map + ask) -> C2 JSON call array
     verified end-to-end with headless `Infinite --edit` + `--frame`/`--audio-summary`.
     No fixed worked example in training prompts (`include_example=False`).
  2. Perceptual visual/3D/sound SFT + DPO (~2,500+ pairs):
     Diverse briefs disjoint from `bench_v3` (and `bench_v1`/`dev_v1`),
     verified with `oracles.batch_render_check` + `compute_perceptual_reward`.
     Passing outputs -> SFT; compiled-but-failed outputs paired with passing -> DPO.

Writes to `build/field-coder/data_v3/` and packages `build/field-coder/field_coder_data_v3.tar.gz`.

Infinite, by Naman Soni (n1m21n), https://infinitedevices.org
"""
from __future__ import annotations

import argparse
import glob
import hashlib
import json
import os
import random
import re
import sys
import tarfile
from pathlib import Path
from typing import Any, Dict, List, Optional, Sequence, Set, Tuple

THIS_DIR = Path(__file__).resolve().parent
REPO_ROOT = THIS_DIR.parents[1]
if str(THIS_DIR) not in sys.path:
    sys.path.insert(0, str(THIS_DIR))

import context as task_ctx  # noqa: E402
import dataset_gen  # noqa: E402
import oracles  # noqa: E402
import prompts  # noqa: E402

OUT_DIR = REPO_ROOT / "build" / "field-coder" / "data_v3"
TAR_PATH = REPO_ROOT / "build" / "field-coder" / "field_coder_data_v3.tar.gz"
BENCH_V3_PATH = REPO_ROOT / "docs" / "research" / "field-coder" / "data" / "bench_v3.json"
PATCH_UNIVERSE_DIR = Path("/Users/namansoni/Infinite/patch-universe-library")
TEMPLATES_DIR = REPO_ROOT / "build-dev" / "Infinite.app" / "Contents" / "Resources" / "templates"


# ---- Decontamination against bench_v1, dev_v1, bench_v3 ----------------------

def build_v3_forbidden_index() -> Tuple[Set[str], Set[Tuple[str, ...]], Set[Tuple[str, ...]]]:
    paths = [dataset_gen.BENCH_PATH, dataset_gen.DEV_PATH]
    forbid_hashes, forbid_p9, forbid_c16 = dataset_gen.build_forbidden_index(paths)
    if BENCH_V3_PATH.exists():
        raw = json.loads(BENCH_V3_PATH.read_text(encoding="utf-8"))
        tasks = raw.get("tasks", []) if isinstance(raw, dict) else raw
        for t in tasks:
            for k in ("prompt", "reference", "start_patch"):
                txt = str(t.get(k) or "")
                if not txt:
                    continue
                norm = dataset_gen.normalize_code(txt)
                if norm:
                    forbid_hashes.add(hashlib.sha256(norm.encode("utf-8")).hexdigest())
                forbid_p9.update(dataset_gen.word_ngrams(txt, 9))
                forbid_c16.update(dataset_gen.word_ngrams(norm, 16))
    return forbid_hashes, forbid_p9, forbid_c16


# ---- Real Patch Collection & Base Graph Templates ----------------------------

def collect_seed_patches(rng: random.Random) -> List[Dict[str, Any]]:
    """Collect real .inf patches from patch-universe-library, templates, and clean baselines."""
    seeds: List[Dict[str, Any]] = []
    seen: Set[str] = set()

    def _add(name: str, text: str, domain_hint: str) -> None:
        h = hashlib.sha256(text.strip().encode("utf-8")).hexdigest()[:16]
        if h in seen:
            return
        parsed = oracles.parse_patch(text)
        if not parsed.get("nodes"):
            return
        seen.add(h)
        seeds.append({"name": name, "patch": text.strip() + "\n", "parsed": parsed, "domain_hint": domain_hint})

    # 1. Library templates
    if TEMPLATES_DIR.exists():
        for p in sorted(TEMPLATES_DIR.glob("*.inf")):
            if p.name in ("handheld.inf", "infinite-v1-showcase.inf"):
                continue  # skip huge 30KB showcase patches to keep prompts focused
            try:
                txt = p.read_text(encoding="utf-8")
            except Exception:
                continue
            hint = "audio" if any(k in txt for k in ("Audio Out", "AudioEffects", "Synths")) else (
                "3d" if "Render 3D" in txt else "visual"
            )
            _add(f"tpl:{p.stem}", txt, hint)

    # 2. Patch universe library (keep compact patches <= 24 nodes)
    if PATCH_UNIVERSE_DIR.exists():
        for p in sorted(PATCH_UNIVERSE_DIR.glob("*.inf")):
            try:
                txt = p.read_text(encoding="utf-8")
            except Exception:
                continue
            parsed = oracles.parse_patch(txt)
            if 2 <= len(parsed.get("nodes", [])) <= 24:
                hint = "audio" if any(k in txt for k in ("Audio Out", "AudioEffects", "Synths")) else (
                    "3d" if "Render 3D" in txt else "visual"
                )
                _add(f"uni:{p.stem}", txt, hint)

    # 3. Diverse clean base patches for visual, 3D, and audio chains
    shapes = ["Circle", "Hexagon", "Triangle", "Rounded Rect", "Cross", "Ring"]
    visual_fx = [
        ("Effects", "chromaticaberration", {"uIntensity": "f 0.4"}),
        ("Effects", "vignette", {"uStrength": "f 0.45"}),
        ("Effects", "pixelate", {"uBlockSize": "f 10"}),
        ("Effects", "kaleidoscope", {"uSegments": "f 6"}),
        ("Effects", "halftone", {"uScale": "f 45"}),
        ("Effects", "swirl", {"uAngle": "f 1.5"}),
        ("Compositing", "posterize", {"uLevels": "f 5"}),
        ("Compositing", "dither", {"uLevels": "f 4"}),
    ]
    for i in range(40):
        sh = shapes[i % len(shapes)]
        cat, fx, fpars = visual_fx[i % len(visual_fx)]
        col = f"{round(rng.uniform(0.2, 0.95), 2)} {round(rng.uniform(0.2, 0.95), 2)} {round(rng.uniform(0.2, 0.95), 2)}"
        p_blk = "".join(f"  {v.split()[0]} {k} {v.split()[1]}\n" for k, v in fpars.items())
        txt = (
            "infinite-patch 1\n"
            f"node 1 Source Shape\n  id src\n  i shapeType {sh}\n  f sizeX 0.42\n  c fillColor {col}\nend\n"
            f"node 2 {cat} {fx}\n  id fx\n{p_blk}end\n"
            "node 3 Utility Output\n  id out\nend\n"
            "cable fx 0 src\ncable out 0 fx\n"
        )
        _add(f"base_vis_{i}", txt, "visual")

    synths = [("Synths", "Oscillator"), ("Synths", "Wavetable"), ("Synths", "Analog")]
    afx = [
        ("AudioEffects", "Audio Filter", "  f freq 1200\n"),
        ("AudioEffects", "Delay", "  f mix 0.3\n"),
        ("AudioEffects", "Chorus", "  f mix 0.35\n"),
        ("AudioEffects", "Drive", "  f drive 0.4\n"),
        ("AudioEffects", "Compressor", ""),
    ]
    for i in range(30):
        scat, stype = synths[i % len(synths)]
        acat, atype, apar = afx[i % len(afx)]
        txt = (
            "infinite-patch 1\n"
            "node 1 Notes Chorder\n  id notes\n  f rateBeats 0.5\nend\n"
            f"node 2 {scat} {stype}\n  id osc\n  f volume 0.55\nend\n"
            f"node 3 {acat} {atype}\n  id afx\n{apar}end\n"
            "node 4 Utility Audio Out\n  id spk\nend\n"
            "note osc 0 notes\naud afx 0 osc\naud spk 0 afx\n"
        )
        _add(f"base_aud_{i}", txt, "audio")

    prims_3d = ["Cube", "Sphere", "Torus", "Cone", "Cylinder", "Octahedron"]
    for i in range(20):
        p3 = prims_3d[i % len(prims_3d)]
        col = f"{round(rng.uniform(0.25, 0.95), 2)} {round(rng.uniform(0.25, 0.95), 2)} {round(rng.uniform(0.25, 0.95), 2)}"
        txt = (
            "infinite-patch 1\n"
            f"node 1 3D {p3}\n  id mesh\n  c color {col}\nend\n"
            "node 2 3D Camera\n  id cam\n  f distance 3.2\nend\n"
            "node 3 3D Light\n  id sun\nend\n"
            "node 4 3D Render 3D\n  id view\n  f width 256\n  f height 256\nend\n"
            "node 5 Utility Output\n  id out\nend\n"
            "geo view 0 mesh\ngeo view camera cam\ngeo view light_1 sun\ncable out 0 view\n"
        )
        _add(f"base_3d_{i}", txt, "3d")

    return seeds


# ---- C2-Native Graph Candidate Generator -------------------------------------

_COLORS: List[Tuple[str, List[float]]] = [
    ("crimson red", [0.92, 0.15, 0.18]),
    ("emerald green", [0.15, 0.85, 0.35]),
    ("cobalt blue", [0.18, 0.42, 0.95]),
    ("warm amber", [0.95, 0.68, 0.14]),
    ("electric cyan", [0.14, 0.88, 0.92]),
    ("magenta", [0.92, 0.22, 0.78]),
    ("violet", [0.58, 0.24, 0.94]),
    ("coral", [0.96, 0.44, 0.32]),
]

_INSERT_VIS_FX: List[Tuple[str, str, Dict[str, Any]]] = [
    ("vignette", "Vignette", {"uStrength": 0.55}),
    ("pixelate", "Pixelate", {"uBlockSize": 12}),
    ("halftone", "Halftone", {"uScale": 42}),
    ("kaleidoscope", "Kaleidoscope", {"uSegments": 6}),
    ("chromaticaberration", "Chromatic Aberration", {"uIntensity": 0.45}),
    ("swirl", "Swirl", {"uAngle": 1.8}),
    ("posterize", "Posterize", {"uLevels": 5}),
    ("dither", "Dither", {"uLevels": 4}),
    ("bloom", "Bloom", {"uThreshold": 0.45, "uIntensity": 1.3}),
    ("edgeglow", "Edge Glow", {"uIntensity": 1.2}),
]

_INSERT_AUD_FX: List[Tuple[str, str, Dict[str, Any]]] = [
    ("Reverb", "Reverb", {"mix": 0.35}),
    ("Delay", "Delay", {"mix": 0.32}),
    ("Chorus", "Chorus", {"mix": 0.4}),
    ("Audio Filter", "Audio Filter", {"freq": 950}),
    ("Drive", "Drive", {"drive": 0.45}),
    ("Limiter", "Limiter", {}),
]


def _node_ref(n: Dict[str, Any]) -> Any:
    return n["id"] if n.get("id") else n["index"]


def gen_c2_propose_candidates(
    seeds: List[Dict[str, Any]],
    schema: Dict[str, Dict[str, Any]],
    rng: random.Random,
    target_count: int = 2800,
) -> List[Dict[str, Any]]:
    """Synthesize diverse C2 JSON call-array edits over real patches."""
    cands: List[Dict[str, Any]] = []
    seen_keys: Set[str] = set()

    def _emit(seed: Dict[str, Any], ask: str, calls: List[Dict[str, Any]], op_tag: str) -> None:
        calls_json = json.dumps(calls, ensure_ascii=False)
        key = hashlib.sha256((seed["name"] + "|" + ask + "|" + calls_json).encode("utf-8")).hexdigest()[:20]
        if key in seen_keys:
            return
        seen_keys.add(key)
        ctx_str = task_ctx.for_task("propose", ask, seed["patch"], include_example=False)
        full_prompt = f"{ask}\n\n{ctx_str}" if ctx_str else ask
        cands.append({
            "domain": "graph",
            "kind": "propose",
            "prompt": full_prompt,
            "raw_ask": ask,
            "start_patch": seed["patch"],
            "calls": calls_json,
            "want_visual": seed["domain_hint"] in ("visual", "3d"),
            "want_audio": seed["domain_hint"] == "audio",
            "source": f"c2:{op_tag}",
        })

    for seed in seeds:
        parsed = seed["parsed"]
        nodes = parsed.get("nodes", [])
        wires = parsed.get("wires", [])
        if len(nodes) < 2:
            continue
        by_idx = {n["index"]: n for n in nodes}
        by_id = {n["id"]: n for n in nodes if n.get("id")}

        def _resolve_wire_node(tok: str) -> Optional[Dict[str, Any]]:
            if tok in by_id:
                return by_id[tok]
            if tok.isdigit():
                return by_idx.get(int(tok))
            return None

        # A. `set` parameter edits (float, color, int)
        for n in nodes:
            tname = n.get("type", "")
            spec = schema.get(tname) or schema.get(oracles._SCHEMA_LOWER.get(tname.lower(), ""), {})
            params = spec.get("params") or {}
            ref = _node_ref(n)
            label = f"{tname} ({ref})" if isinstance(ref, str) else f"node {ref} ({tname})"

            if "fillColor" in params or "color" in params:
                ckey = "fillColor" if "fillColor" in params else "color"
                cname, rgb = rng.choice(_COLORS)
                ask = rng.choice([
                    f"Change the {label} color to {cname}.",
                    f"Set `{ckey}` on {label} to {cname} ({rgb}).",
                ])
                _emit(seed, ask, [{"method": "set", "params": {"node": ref, "key": ckey, "value": rgb}}], "set_color")

            for pkey, pkind in list(params.items())[:4]:
                if pkey.startswith("__") or pkey.startswith("field_") or pkey in ("fillColor", "color"):
                    continue
                if pkind == "f":
                    val = round(rng.uniform(0.2, 0.85), 2)
                    if "radius" in pkey.lower():
                        val = round(rng.uniform(2.0, 12.0), 1)
                    elif "freq" in pkey.lower():
                        val = float(rng.choice([440, 680, 920, 1200, 1800]))
                    elif "distance" in pkey.lower():
                        val = round(rng.uniform(2.4, 5.5), 1)
                    elif "size" in pkey.lower():
                        val = round(rng.uniform(0.25, 0.72), 2)
                    ask = f"Set `{pkey}` on {label} to {val}."
                    _emit(seed, ask, [{"method": "set", "params": {"node": ref, "key": pkey, "value": val}}], "set_float")
                    break

        # B. `add` + `connect` (insert an effect in a cable/aud wire)
        cable_wires = [w for w in wires if w.get("kind") == "cable" and w.get("slot", "0").isdigit()]
        aud_wires = [w for w in wires if w.get("kind") == "aud" and w.get("slot", "0").isdigit()]

        if cable_wires:
            w = rng.choice(cable_wires)
            dst_n = _resolve_wire_node(w["dst"])
            src_n = _resolve_wire_node(w["src"])
            if dst_n and src_n:
                fx_type, fx_label, fx_params = rng.choice(_INSERT_VIS_FX)
                new_id = f"ins_{fx_type[:6]}"
                if new_id not in by_id:
                    calls: List[Dict[str, Any]] = [
                        {"method": "add", "params": {"type": fx_type, "id": new_id}},
                        {"method": "connect", "params": {"src": _node_ref(src_n), "dst": new_id, "slot": 0}},
                        {"method": "connect", "params": {"src": new_id, "dst": _node_ref(dst_n), "slot": int(w["slot"])}},
                    ]
                    for pk, pv in fx_params.items():
                        calls.append({"method": "set", "params": {"node": new_id, "key": pk, "value": pv}})
                    ask = f"Insert a `{fx_label}` node between `{_node_ref(src_n)}` and `{_node_ref(dst_n)}`."
                    _emit(seed, ask, calls, "insert_vis")

        if aud_wires:
            w = rng.choice(aud_wires)
            dst_n = _resolve_wire_node(w["dst"])
            src_n = _resolve_wire_node(w["src"])
            if dst_n and src_n:
                fx_type, fx_label, fx_params = rng.choice(_INSERT_AUD_FX)
                new_id = f"afx_{fx_type.lower().replace(' ', '')[:6]}"
                if new_id not in by_id:
                    calls = [
                        {"method": "add", "params": {"type": fx_type, "id": new_id}},
                        {"method": "connect", "params": {"src": _node_ref(src_n), "dst": new_id, "slot": 0}},
                        {"method": "connect", "params": {"src": new_id, "dst": _node_ref(dst_n), "slot": int(w["slot"])}},
                    ]
                    for pk, pv in fx_params.items():
                        calls.append({"method": "set", "params": {"node": new_id, "key": pk, "value": pv}})
                    ask = f"Insert an `{fx_label}` audio effect between `{_node_ref(src_n)}` and `{_node_ref(dst_n)}`."
                    _emit(seed, ask, calls, "insert_aud")

        # C. `disconnect` + `connect` + `remove` (replace a middle node)
        if len(nodes) >= 3:
            for mid in nodes:
                if mid.get("type") in ("Output", "Audio Out", "Render 3D", "Camera", "Light"):
                    continue
                in_w = [w for w in wires if _resolve_wire_node(w["dst"]) == mid and w.get("slot", "0").isdigit()]
                out_w = [w for w in wires if _resolve_wire_node(w["src"]) == mid and w.get("slot", "0").isdigit()]
                if len(in_w) == 1 and len(out_w) == 1:
                    up_n = _resolve_wire_node(in_w[0]["src"])
                    dn_n = _resolve_wire_node(out_w[0]["dst"])
                    if up_n and dn_n and in_w[0]["kind"] in ("cable", "aud"):
                        pool = _INSERT_AUD_FX if in_w[0]["kind"] == "aud" else _INSERT_VIS_FX
                        fx_type, fx_label, fx_params = rng.choice(pool)
                        if fx_type.lower() != mid.get("type", "").lower():
                            new_id = f"rep_{fx_type.lower().replace(' ', '')[:6]}"
                            if new_id not in by_id:
                                calls = [
                                    {"method": "add", "params": {"type": fx_type, "id": new_id}},
                                    {"method": "disconnect", "params": {"dst": _node_ref(dn_n), "slot": int(out_w[0]["slot"])}},
                                    {"method": "connect", "params": {"src": _node_ref(up_n), "dst": new_id, "slot": 0}},
                                    {"method": "connect", "params": {"src": new_id, "dst": _node_ref(dn_n), "slot": int(out_w[0]["slot"])}},
                                    {"method": "remove", "params": {"node": _node_ref(mid)}},
                                ]
                                ask = f"Replace `{_node_ref(mid)}` ({mid.get('type')}) with `{fx_label}`."
                                _emit(seed, ask, calls, "replace")
                                break

        # D. `add` LFO + `mod`
        for n in nodes:
            tname = n.get("type", "")
            spec = schema.get(tname) or {}
            params = spec.get("params") or {}
            float_keys = [k for k, v in params.items() if v == "f" and not k.startswith("__")]
            if float_keys and "lfo_mod" not in by_id:
                target_k = rng.choice(float_keys)
                ref = _node_ref(n)
                hz = round(rng.uniform(0.4, 3.0), 1)
                depth = round(rng.uniform(0.08, 0.35), 2)
                calls = [
                    {"method": "add", "params": {"type": "LFO", "id": "lfo_mod"}},
                    {"method": "set", "params": {"node": "lfo_mod", "key": "rateHz", "value": hz}},
                    {"method": "mod", "params": {"src": "lfo_mod", "dst": ref, "key": target_k, "depth": depth}},
                ]
                ask = f"Add an LFO at {hz} Hz modulating `{target_k}` on `{ref}` with depth {depth}."
                _emit(seed, ask, calls, "mod_lfo")
                break

        # E. `expr` on a float param
        for n in nodes:
            tname = n.get("type", "")
            spec = schema.get(tname) or {}
            params = spec.get("params") or {}
            float_keys = [k for k, v in params.items() if v == "f" and not k.startswith("__") and "width" not in k.lower() and "height" not in k.lower()]
            if float_keys:
                target_k = rng.choice(float_keys)
                ref = _node_ref(n)
                expr_str = rng.choice(["0.5 + 0.25 * sin(t * 2.0)", "0.4 + 0.2 * cos(t)", "0.3 + 0.3 * abs(sin(t))"])
                calls = [{"method": "expr", "params": {"node": ref, "key": target_k, "expr": expr_str}}]
                ask = f"Drive `{target_k}` on `{ref}` with expression `{expr_str}`."
                _emit(seed, ask, calls, "expr")
                break

        # F. `bypass` on an effect node
        for n in nodes:
            tname = n.get("type", "")
            spec = schema.get(tname) or {}
            if spec.get("category") in ("Effects", "AudioEffects", "Compositing"):
                ref = _node_ref(n)
                calls = [{"method": "bypass", "params": {"node": ref, "on": True}}]
                ask = f"Bypass the `{tname}` node (`{ref}`)."
                _emit(seed, ask, calls, "bypass")
                break

        if len(cands) >= target_count * 1.3:
            break

    rng.shuffle(cands)
    return cands[: int(target_count * 1.25)]


def verify_c2_propose_batch(
    cands: List[Dict[str, Any]],
    max_keep: int = 2600,
) -> Tuple[List[Dict[str, Any]], List[Dict[str, Any]]]:
    """Verify C2 propose candidates via headless `Infinite --edit` + `--frame`/`--audio-summary`."""
    from concurrent.futures import ThreadPoolExecutor

    pool_cands = cands[: max_keep + 600]

    def _apply_one(c: Dict[str, Any]) -> Optional[Tuple[Dict[str, Any], Dict[str, Any]]]:
        try:
            patched = oracles.apply_propose_calls_app(c["start_patch"], c["calls"])
        except Exception:
            return None
        mode = "audio" if c.get("want_audio") else ("visual" if c.get("want_visual") else "validate")
        preds = {"audible": True} if mode == "audio" else ({"non_black": True, "has_detail": True} if mode == "visual" else {})
        return (c, {"patch_text": patched, "mode": mode, "predicates": preds})

    applied: List[Tuple[Dict[str, Any], Dict[str, Any]]] = []
    with ThreadPoolExecutor(max_workers=6) as ex:
        for res in ex.map(_apply_one, pool_cands):
            if res is not None:
                applied.append(res)
                if len(applied) >= max_keep + 400:
                    break

    if not applied:
        return [], []

    res_list = oracles.batch_render_check([it for _, it in applied], chunk_size=32)
    verified: List[Dict[str, Any]] = []
    dpo_pairs: List[Dict[str, Any]] = []
    for (c, _), r in zip(applied, res_list):
        if not r.get("ok"):
            continue
        verified.append(c)
        # Build a realistic rejected C2 failure for DPO
        calls_list = json.loads(c["calls"])
        bad_calls = [dict(calls_list[0])]
        if bad_calls[0].get("method") == "add":
            bad_calls = [{"method": "add", "params": {"type": "gaussianblur", "id": "blur"}}]  # stale example copy
        elif bad_calls[0].get("method") == "set":
            p = dict(bad_calls[0]["params"])
            p["value"] = 0.0
            bad_calls[0]["params"] = p
        else:
            bad_calls = [{"method": "bypass", "params": {"node": 1, "on": True}}]
        dpo_pairs.append({
            "prompt_domain": "graph",
            "prompt": c["prompt"],
            "chosen": c["calls"],
            "rejected": json.dumps(bad_calls, ensure_ascii=False),
            "source": "dpo:c2_propose",
        })
        if len(verified) >= max_keep:
            break

    return verified, dpo_pairs


# ---- Perceptual SFT + DPO Expansion ------------------------------------------

def build_perceptual_dpo_pairs(
    code_cands: List[Dict[str, Any]],
    rng: random.Random,
) -> Tuple[List[Dict[str, Any]], List[Dict[str, Any]]]:
    """Run batch_render_check + compute_perceptual_reward to split passing SFT vs compiled-but-failed DPO."""
    if not code_cands:
        return [], []

    items = []
    for c in code_cands:
        kind = c["kind"]
        dom = oracles.KIND_META[kind]["domain"]
        patch = oracles.wrap_code_as_patch(c["code"], kind)
        if dom == "sound":
            items.append({"patch_text": patch, "mode": "audio", "predicates": {"audible": True}})
        else:
            items.append({"patch_text": patch, "mode": "visual", "predicates": {"non_black": True, "has_detail": True}})

    res_list = oracles.batch_render_check(items, chunk_size=32)
    passing: List[Dict[str, Any]] = []
    compiled_failed_by_kind: Dict[str, List[str]] = {}

    for c, r in zip(code_cands, res_list):
        kind = c["kind"]
        dom = oracles.KIND_META[kind]["domain"]
        graded = oracles.compute_perceptual_reward(r, domain=dom, code=c["code"])
        flags = graded.get("flags", [])
        bad_flag = any(f for f in flags if any(b in f for b in ("black", "blown", "silent", "clipping", "flat", "hack")))
        if r.get("ok") and graded.get("reward", 0.0) >= 0.72 and not bad_flag:
            passing.append(c)
        elif r.get("compiled"):
            compiled_failed_by_kind.setdefault(kind, []).append(c["code"])

    # Also synthesize explicit perceptual failure negatives (black/static/clipping/silent) when a kind has few
    fallback_neg = {
        "field-pixel": "col = vec3(0.0, 0.0, 0.0)",
        "sketch": "function draw(t) { background(0); }",
        "formula": "vec4(0.0, 0.0, 0.0, 1.0)",
        "field-primitive": "P = vec3(0.0, 0.0, 0.0)\nN = vec3(0.0, 1.0, 0.0)",
        "field-modifier": "Cd = vec3(0.0, 0.0, 0.0)",
        "sketch3d": "function draw(t) { fill(0, 0, 0); box(0.01, 0.01, 0.01); }",
        "field-synth": "out = 0.0",
        "field-effect": "out = in * 25.0",
        "field-notes": "if (t < 0.0) { note(60, 0.5, 0.1); }",
        "equation": "0.0",
    }

    dpo_rows: List[Dict[str, Any]] = []
    for c in passing:
        kind = c["kind"]
        negs = compiled_failed_by_kind.get(kind) or []
        rej = rng.choice(negs) if negs else fallback_neg.get(kind, "")
        if not rej or rej.strip() == c["code"].strip():
            continue
        dpo_rows.append({
            "prompt_domain": "unified",
            "prompt": c["prompt"],
            "chosen": c["code"].rstrip() + "\n",
            "rejected": rej.rstrip() + "\n",
            "source": f"dpo:perceptual:{kind}",
        })

    return passing, dpo_rows


def _to_dpo_messages_row(row: Dict[str, Any]) -> Dict[str, Any]:
    msgs = prompts.build_chat_messages(row["prompt_domain"], row["prompt"])
    return {
        "prompt": msgs,
        "chosen": [{"role": "assistant", "content": row["chosen"]}],
        "rejected": [{"role": "assistant", "content": row["rejected"]}],
        "source": row.get("source", "dpo"),
    }


def main(argv: Optional[List[str]] = None) -> int:
    ap = argparse.ArgumentParser(description="Generate Block 4 v3 dataset (C2 graph + perceptual SFT/DPO)")
    ap.add_argument("--seed", type=int, default=20261201)
    ap.add_argument("--skip-threejs", action="store_true")
    ap.add_argument("--propose-target", type=int, default=2400)
    args = ap.parse_args(argv)

    rng = random.Random(args.seed)
    schema = oracles._load_schema()
    forbid_hashes, forbid_p9, forbid_c16 = build_v3_forbidden_index()

    print(f"[1/4] Collecting real .inf seed patches...", flush=True)
    seeds = collect_seed_patches(rng)
    print(f"      Collected {len(seeds)} seed patches", flush=True)

    print(f"[2/4] Generating & verifying C2-native propose pairs via Infinite --edit...", flush=True)
    raw_propose = gen_c2_propose_candidates(seeds, schema, rng, target_count=args.propose_target)
    decontam_propose = [
        c for c in raw_propose
        if not dataset_gen.is_contaminated(c["calls"], c["raw_ask"], forbid_hashes, forbid_p9, forbid_c16)
    ]
    verified_propose, propose_dpo = verify_c2_propose_batch(decontam_propose, max_keep=args.propose_target)
    print(f"      Verified C2 propose: {len(verified_propose)} SFT, {len(propose_dpo)} DPO", flush=True)

    print(f"[3/4] Generating & verifying perceptual code + inf pairs...", flush=True)
    repo_code, repo_patches = dataset_gen.extract_repo_seeds()
    for s in repo_code:
        s["domain"] = oracles.KIND_META[s["kind"]]["domain"]
        s["prompt"] = dataset_gen._prompt_for_repo_seed(s)
    for p in repo_patches:
        p["domain"] = "graph"
        p["kind"] = "inf"

    threejs = [] if args.skip_threejs else dataset_gen.fetch_threejs_seeds(limit=120)
    for s in threejs:
        s["domain"] = "3d"

    raw_code = (
        repo_code
        + threejs
        + dataset_gen.gen_sound_candidates(rng)
        + dataset_gen.gen_visual_candidates(rng)
        + dataset_gen.gen_3d_candidates(rng)
    )
    seen_h: Set[str] = set()
    filt_code: List[Dict[str, Any]] = []
    for c in raw_code:
        norm = dataset_gen.normalize_code(c["code"])
        h = hashlib.sha256(norm.encode("utf-8")).hexdigest()
        if h in seen_h or dataset_gen.is_contaminated(c["code"], c["prompt"], forbid_hashes, forbid_p9, forbid_c16):
            continue
        seen_h.add(h)
        filt_code.append(c)

    verified_code, code_dpo = build_perceptual_dpo_pairs(filt_code, rng)

    raw_graph = repo_patches + dataset_gen.gen_graph_candidates(rng)
    filt_graph: List[Dict[str, Any]] = []
    for c in raw_graph:
        payload = c.get("patch") or c.get("calls") or c.get("fixed") or c.get("updated") or ""
        norm = dataset_gen.normalize_code(payload)
        h = hashlib.sha256((c["kind"] + ":" + norm).encode("utf-8")).hexdigest()
        if h in seen_h or dataset_gen.is_contaminated(payload, c["prompt"], forbid_hashes, forbid_p9, forbid_c16):
            continue
        seen_h.add(h)
        if c["kind"] == "inf":
            ctx_str = task_ctx.for_task("inf", c["prompt"], include_example=False)
            if ctx_str:
                c = dict(c)
                c["prompt"] = f"{c['prompt']}\n\n{ctx_str}"
        filt_graph.append(c)

    verified_graph, fix_prefs = dataset_gen._backtest_graph_batch(filt_graph)
    print(f"      Verified code={len(verified_code)}, graph(inf/fix/iter)={len(verified_graph)}, code_dpo={len(code_dpo)}", flush=True)

    print(f"[4/4] Writing SFT & DPO splits to {OUT_DIR} and packaging {TAR_PATH}...", flush=True)
    by_domain: Dict[str, List[Dict[str, Any]]] = {"sound": [], "visual": [], "3d": [], "graph": []}
    unified_all: List[Dict[str, Any]] = []

    for c in verified_code + verified_graph + verified_propose:
        rec = dataset_gen._to_sft_record(c, use_unified_prompt=False)
        by_domain[c["domain"]].append(rec)
        # Keep propose prompt_domain="propose" even in unified so C2 system prompt stays intact
        u_flag = c["kind"] != "propose"
        unified_all.append(dataset_gen._to_sft_record(c, use_unified_prompt=u_flag))

    OUT_DIR.mkdir(parents=True, exist_ok=True)
    split_counts: Dict[str, Dict[str, int]] = {}
    for dom, recs in list(by_domain.items()) + [("unified", unified_all)]:
        rng.shuffle(recs)
        n = len(recs)
        n_valid = max(10, int(n * 0.05))
        n_test = max(10, int(n * 0.05))
        n_train = max(0, n - n_valid - n_test)
        splits = {
            "train": recs[:n_train],
            "valid": recs[n_train : n_train + n_valid],
            "test": recs[n_train + n_valid :],
        }
        dom_dir = OUT_DIR / dom
        dom_dir.mkdir(parents=True, exist_ok=True)
        for sname, srows in splits.items():
            (dom_dir / f"{sname}.jsonl").write_text(
                "".join(json.dumps(r, ensure_ascii=False) + "\n" for r in srows),
                encoding="utf-8",
            )
        split_counts[dom] = {k: len(v) for k, v in splits.items()}

    # Combine DPO pairs (perceptual code + C2 propose + fix)
    all_dpo: List[Dict[str, Any]] = [_to_dpo_messages_row(r) for r in (code_dpo + propose_dpo)]
    for fp in fix_prefs:
        c = fp["cand"]
        ctx_key = "broken_patch" if c["inner_kind"] == "inf" else "broken_code"
        msgs = prompts.build_chat_messages(c.get("prompt_domain", "fix"), c["prompt"], context={ctx_key: c["broken"], "error": c.get("error_msg", "")})
        all_dpo.append({
            "prompt": msgs,
            "chosen": [{"role": "assistant", "content": fp["chosen"].rstrip() + "\n"}],
            "rejected": [{"role": "assistant", "content": fp["rejected"].rstrip() + "\n"}],
            "source": "dpo:fix",
        })
    rng.shuffle(all_dpo)
    (OUT_DIR / "preference_train.jsonl").write_text(
        "".join(json.dumps(r, ensure_ascii=False) + "\n" for r in all_dpo),
        encoding="utf-8",
    )

    card = {
        "version": "v3",
        "total_verified_sft": len(unified_all),
        "propose_sft": len(verified_propose),
        "code_sft": len(verified_code),
        "other_graph_sft": len(verified_graph),
        "preference_pairs": len(all_dpo),
        "splits": split_counts,
    }
    (OUT_DIR / "data_card_v3.json").write_text(json.dumps(card, indent=2) + "\n", encoding="utf-8")

    with tarfile.open(TAR_PATH, "w:gz") as tar:
        for item in sorted(OUT_DIR.iterdir()):
            tar.add(item, arcname=item.name)

    print(json.dumps(card, indent=2), flush=True)
    print(f"Packaged: {TAR_PATH} ({TAR_PATH.stat().st_size / (1024*1024):.2f} MB)", flush=True)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
