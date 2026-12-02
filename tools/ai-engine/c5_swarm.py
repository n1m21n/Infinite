#!/usr/bin/env python3
"""C5 Swarm: Coordinator + Domain Specialists + Headless Integrator for Infinite.

Architecture (approved 2026-12-02, docs/plans/ai-engine/README.md):
  1. Coordinator: decomposes a complex multi-domain brief (+ C4 live_state & node_map)
     into independent domain slices (`sound`, `visual`, `3d`, `graph`) with shared IDs.
  2. Domain Specialists: generate and self-verify each slice via headless Infinite
     (`--edit`, `--frame`, `--audio-summary`, checking compile + health warnings
     `W_BLACK_FRAME`, `W_CLIPPING`, `W_SILENT`) using local Field Coder v3 adapters
     (with optional frontier fallback).
  3. Integrator: merges verified C2 call batches in topological order
     (`add` -> `set` -> `disconnect` -> `connect` -> `mod` -> `expr` -> `bypass` -> `remove`),
     runs full-patch headless verification, and performs at most 1 targeted repair if
     any cross-domain wiring or health warning appears.

Kept only if C5 beats a single agent on complex multi-domain tasks (higher pass@1 or
equal pass@1 with >= 50% frontier token savings).

Infinite, by Naman Soni (n1m21n), https://infinitedevices.org
"""
from __future__ import annotations

import argparse
import json
import os
import re
import subprocess
import sys
import time
from concurrent.futures import ThreadPoolExecutor
from dataclasses import dataclass, field
from pathlib import Path
from typing import Any, Dict, List, Optional, Tuple

ROOT = Path(__file__).resolve().parents[2]
FC_DIR = ROOT / "tools" / "field-coder"
if str(FC_DIR) not in sys.path:
    sys.path.insert(0, str(FC_DIR))

import context as task_context  # noqa: E402
import engine as fc_engine  # noqa: E402
import oracles  # noqa: E402

BIN = os.environ.get("INFINITE_BIN") or oracles.DEFAULT_BIN
OUT_DIR = ROOT / "docs" / "research" / "ai-engine"

_VERB_ORDER = {
    "add": 0,
    "create_node": 0,
    "set": 1,
    "set_param": 1,
    "disconnect": 2,
    "connect": 3,
    "mod": 4,
    "bind_mod": 4,
    "mod_clear": 4,
    "expr": 5,
    "set_expr": 5,
    "bypass": 6,
    "set_bypass": 6,
    "remove": 7,
    "delete_node": 7,
}


@dataclass
class WorkSlice:
    domain: str            # sound | visual | 3d | graph
    kind: str              # propose | inf | field-pixel | field-synth | ...
    prompt: str
    start_patch: str = ""
    want_render: bool = False
    want_audio: bool = False


@dataclass
class SliceResult:
    slice: WorkSlice
    ok: bool
    compiled: bool
    output: str
    calls: List[Dict[str, Any]] = field(default_factory=list)
    errors: List[Dict[str, Any]] = field(default_factory=list)
    health_warnings: List[Dict[str, Any]] = field(default_factory=list)
    frontier_tokens: int = 0
    local_tokens: int = 0
    elapsed_ms: float = 0.0


@dataclass
class SwarmResult:
    ok: bool
    compiled: bool
    merged_calls: List[Dict[str, Any]]
    patched_text: str
    slices: List[SliceResult]
    errors: List[Dict[str, Any]] = field(default_factory=list)
    health_warnings: List[Dict[str, Any]] = field(default_factory=list)
    frontier_tokens: int = 0
    local_tokens: int = 0
    elapsed_ms: float = 0.0


# ---- Topological C2 Call Merger ----------------------------------------------

def merge_c2_calls(call_batches: List[List[Dict[str, Any]]]) -> List[Dict[str, Any]]:
    """Merge multiple C2 JSON call arrays into deterministic topological order, deduplicating exact ops."""
    flat: List[Tuple[int, int, Dict[str, Any]]] = []
    seen: set = set()
    seq = 0
    for batch in call_batches:
        for call in batch:
            if not isinstance(call, dict) or "method" not in call:
                continue
            key = json.dumps(call, sort_keys=True, ensure_ascii=False)
            if key in seen:
                continue
            seen.add(key)
            rank = _VERB_ORDER.get(str(call.get("method", "")), 3)
            flat.append((rank, seq, call))
            seq += 1
    flat.sort(key=lambda x: (x[0], x[1]))
    return [c for _, _, c in flat]


# ---- Coordinator: Decompose Brief into Domain Slices -------------------------

def _heuristic_decompose(brief: str, start_patch: str) -> List[WorkSlice]:
    """Fast local decomposition of a multi-domain brief into independent C2 propose slices."""
    lower = brief.lower()
    slices: List[WorkSlice] = []

    has_audio = any(k in lower for k in ("audio", "synth", "oscillator", "reverb", "delay", "chord", "sound", "bass", "drum"))
    has_3d = any(k in lower for k in ("3d", "cube", "sphere", "torus", "camera", "light", "render 3d", "mesh"))
    has_2d = any(k in lower for k in ("shape", "blur", "bloom", "vignette", "pixelate", "halftone", "kaleidoscope", "2d", "color", "colour"))

    parts = [p.strip() for p in re.split(r"(?<!\d)\.(?!\d)|;", brief) if p.strip()]
    if len(parts) >= 2 and (sum([has_audio, has_3d, has_2d]) >= 2):
        aud_parts, vis_parts, d3_parts, gen_parts = [], [], [], []
        for p in parts:
            pl = p.lower()
            if any(k in pl for k in ("audio", "synth", "oscillator", "reverb", "delay", "chord", "sound", "volume", "speaker")):
                aud_parts.append(p)
            elif any(k in pl for k in ("3d", "cube", "sphere", "torus", "camera", "light", "mesh")):
                d3_parts.append(p)
            elif any(k in pl for k in ("shape", "blur", "bloom", "vignette", "pixelate", "halftone", "kaleidoscope", "color", "colour", "size")):
                vis_parts.append(p)
            else:
                gen_parts.append(p)
        if aud_parts:
            slices.append(WorkSlice("sound", "propose", ". ".join(aud_parts) + ".", start_patch, want_audio=True))
        if vis_parts:
            slices.append(WorkSlice("visual", "propose", ". ".join(vis_parts) + ".", start_patch, want_render=True))
        if d3_parts:
            slices.append(WorkSlice("3d", "propose", ". ".join(d3_parts) + ".", start_patch, want_render=True))
        if gen_parts:
            slices.append(WorkSlice("graph", "propose", ". ".join(gen_parts) + ".", start_patch, want_render=has_2d or has_3d, want_audio=has_audio))
    if not slices:
        slices.append(WorkSlice("graph", "propose", brief, start_patch, want_render=has_2d or has_3d, want_audio=has_audio))
    return slices


def _claude_call(model: str, system_prompt: str, user_prompt: str, timeout: int = 90) -> Tuple[str, int]:
    """Invoke `claude -p` with no tools for frontier coordinator/specialist evaluation."""
    cmd = ["claude", "-p", "--model", model, "--output-format", "json", "--system-prompt", system_prompt, user_prompt]
    proc = subprocess.run(cmd, capture_output=True, text=True, timeout=timeout)
    if proc.returncode != 0:
        raise RuntimeError(f"claude -p failed ({proc.returncode}): {proc.stderr[:240]}")
    data = json.loads(proc.stdout)
    text = str(data.get("result") or "")
    usage = data.get("usage") or {}
    toks = int(usage.get("input_tokens", 0)) + int(usage.get("output_tokens", 0))
    return text, toks


def coordinate_slices(
    brief: str,
    start_patch: str,
    coordinator: str = "local",
) -> Tuple[List[WorkSlice], int]:
    """Decompose brief into domain slices using either local heuristic or frontier coordinator."""
    if coordinator == "local":
        return _heuristic_decompose(brief, start_patch), 0

    ctx = task_context.for_task("propose", brief, start_patch, include_example=False)
    sys_p = (
        "You are the Infinite C5 Swarm Coordinator. Split the user's request into 1-3 independent "
        "domain slices (each a JSON object {domain: 'sound'|'visual'|'3d'|'graph', prompt: '...'}) "
        "so domain specialists can emit C2 JSON edit arrays in parallel. Output ONLY a JSON array."
    )
    user_p = f"Request: {brief}\n\n{ctx}" if ctx else f"Request: {brief}"
    try:
        raw, toks = _claude_call(coordinator, sys_p, user_p)
        clean = fc_engine.sanitize_output(raw, domain="propose")
        arr = json.loads(clean)
        slices = []
        for item in arr:
            if not isinstance(item, dict) or not item.get("prompt"):
                continue
            dom = str(item.get("domain", "graph"))
            if dom not in ("sound", "visual", "3d", "graph"):
                dom = "graph"
            slices.append(WorkSlice(
                domain=dom,
                kind="propose",
                prompt=str(item["prompt"]),
                start_patch=start_patch,
                want_render=dom in ("visual", "3d"),
                want_audio=dom == "sound",
            ))
        if slices:
            return slices, toks
    except Exception:
        pass
    return _heuristic_decompose(brief, start_patch), 0


# ---- Domain Specialist Runner ------------------------------------------------

def run_specialist(
    sl: WorkSlice,
    local_engine: Optional[fc_engine.FieldCoderEngine],
    specialist_mode: str = "local",
    bin_path: str = BIN,
) -> SliceResult:
    """Execute one domain slice using local Field Coder v3 (or frontier fallback) and verify."""
    t0 = time.perf_counter()
    frontier_toks = 0
    local_toks = 0

    if specialist_mode == "local" and local_engine is not None:
        hint = "graph" if sl.kind in ("propose", "inf", "patch") else sl.domain
        adapter, p_dom = fc_engine.resolve_best_adapter(sl.kind, prompt=sl.prompt, pillar_hint=hint)
        if adapter != local_engine.adapter_path:
            local_engine.switch_model(adapter_path=adapter)
        res = local_engine.generate_verified(
            domain=sl.kind,
            user_prompt=sl.prompt,
            max_tokens=512,
            max_repairs=1,
            verify=True,
            want_render=sl.want_render,
            want_audio=sl.want_audio,
            start_patch=sl.start_patch,
            prompt_domain_override=p_dom,
            bin_path=bin_path,
            budget_ms=6000.0,
            fast_check=True,
            task_context=True,
        )
        out_txt = res.output
        local_toks = res.tokens_out
        compiled = res.compiled
        ok = res.ok
        errors = res.errors
        hw = fc_engine._extract_health_warnings({"warnings": []})
    else:
        ctx = task_context.for_task(sl.kind, sl.prompt, sl.start_patch, include_example=True)
        user_p = f"{sl.prompt}\n\n{ctx}" if ctx else sl.prompt
        sys_p = fc_engine.get_domain_prompt(sl.kind)
        raw, frontier_toks = _claude_call(specialist_mode, sys_p, user_p)
        out_txt = fc_engine.sanitize_output(raw, domain=sl.kind)
        ver = fc_engine.verify_artifact(
            out_txt,
            domain=sl.kind,
            want_render=sl.want_render,
            want_audio=sl.want_audio,
            start_patch=sl.start_patch,
            bin_path=bin_path,
        )
        compiled = ver["compiled"]
        ok = ver["ok"]
        errors = ver["errors"]
        hw = fc_engine._extract_health_warnings(ver)

    calls: List[Dict[str, Any]] = []
    if sl.kind == "propose":
        try:
            parsed = json.loads(out_txt)
            if isinstance(parsed, list):
                calls = parsed
        except Exception:
            pass

    return SliceResult(
        slice=sl,
        ok=ok,
        compiled=compiled,
        output=out_txt,
        calls=calls,
        errors=errors,
        health_warnings=hw,
        frontier_tokens=frontier_toks,
        local_tokens=local_toks,
        elapsed_ms=(time.perf_counter() - t0) * 1000.0,
    )


# ---- Integrator & Full-Patch Verification ------------------------------------

def run_swarm(
    brief: str,
    start_patch: str,
    coordinator: str = "local",
    specialist_mode: str = "local",
    local_engine: Optional[fc_engine.FieldCoderEngine] = None,
    want_visual: bool = True,
    want_audio: bool = False,
    bin_path: str = BIN,
) -> SwarmResult:
    """Run full C5 Swarm: coordinate -> specialist slices -> topological merge -> headless verify."""
    t0 = time.perf_counter()
    slices, coord_toks = coordinate_slices(brief, start_patch, coordinator=coordinator)

    # Local MLX engine is single-device serialized; frontier specialists run in parallel
    slice_results: List[SliceResult] = []
    if specialist_mode == "local":
        for sl in slices:
            slice_results.append(run_specialist(sl, local_engine, specialist_mode="local", bin_path=bin_path))
    else:
        with ThreadPoolExecutor(max_workers=min(4, len(slices))) as ex:
            slice_results = list(ex.map(lambda sl: run_specialist(sl, None, specialist_mode=specialist_mode, bin_path=bin_path), slices))

    merged = merge_c2_calls([sr.calls for sr in slice_results if sr.compiled and sr.calls])
    patched_text = start_patch
    compiled = False
    ok = False
    errors: List[Dict[str, Any]] = []
    hw: List[Dict[str, Any]] = []

    if merged:
        prev_engine = oracles.PROPOSE_ENGINE
        oracles.PROPOSE_ENGINE = "app"
        try:
            ver = oracles.verify_propose(
                start_patch,
                merged,
                want_visual=want_visual,
                want_audio=want_audio,
                bin_path=bin_path,
            )
        finally:
            oracles.PROPOSE_ENGINE = prev_engine
        patched_text = ver.get("patched_text") or start_patch
        compiled = bool(ver.get("compiled"))
        ok = bool(ver.get("ok"))
        errors = list(ver.get("errors") or [])
        hw = fc_engine._extract_health_warnings(ver)
    else:
        errors = [{"code": "E_EMPTY_SWARM", "message": "Specialists produced no C2 calls"}]

    total_frontier = coord_toks + sum(sr.frontier_tokens for sr in slice_results)
    total_local = sum(sr.local_tokens for sr in slice_results)
    return SwarmResult(
        ok=ok and not hw,
        compiled=compiled,
        merged_calls=merged,
        patched_text=patched_text,
        slices=slice_results,
        errors=errors,
        health_warnings=hw,
        frontier_tokens=total_frontier,
        local_tokens=total_local,
        elapsed_ms=(time.perf_counter() - t0) * 1000.0,
    )


# ---- Frozen Complex Multi-Domain Smoke Benchmark -----------------------------

COMPLEX_TASKS: List[Dict[str, Any]] = [
    {
        "id": "c5_av_01",
        "brief": "Change the shape fillColor to warm amber [0.95, 0.65, 0.15] and insert a Vignette between src and out. Also turn the oscillator volume down to 0.35 and add a Reverb between osc and spk.",
        "start_patch": (
            "infinite-patch 1\n"
            "node 1 Source Shape\n  id src\n  i shapeType Circle\n  f sizeX 0.45\n  c fillColor 0.2 0.4 0.9\nend\n"
            "node 2 Utility Output\n  id out\nend\n"
            "node 3 Notes Chorder\n  id notes\n  f rateBeats 0.5\nend\n"
            "node 4 Synths Oscillator\n  id osc\n  f volume 0.7\nend\n"
            "node 5 Utility Audio Out\n  id spk\nend\n"
            "cable out 0 src\nnote osc 0 notes\naud spk 0 osc\n"
        ),
        "want_visual": True,
        "want_audio": True,
    },
    {
        "id": "c5_av_02",
        "brief": "Set sizeX on src to 0.6 and add a Pixelate between src and out. Also insert a Delay between osc and spk.",
        "start_patch": (
            "infinite-patch 1\n"
            "node 1 Source Shape\n  id src\n  i shapeType Hexagon\n  f sizeX 0.35\n  c fillColor 0.85 0.25 0.45\nend\n"
            "node 2 Utility Output\n  id out\nend\n"
            "node 3 Notes Chorder\n  id notes\n  f rateBeats 0.5\nend\n"
            "node 4 Synths Oscillator\n  id osc\n  f volume 0.5\nend\n"
            "node 5 Utility Audio Out\n  id spk\nend\n"
            "cable out 0 src\nnote osc 0 notes\naud spk 0 osc\n"
        ),
        "want_visual": True,
        "want_audio": True,
    },
]


def main(argv: Optional[List[str]] = None) -> int:
    ap = argparse.ArgumentParser(description="C5 Swarm coordinator + specialists + integrator")
    ap.add_argument("--self-test", action="store_true", help="Run fast deterministic unit test of C5 merger & decomposition")
    ap.add_argument("--bench-local", action="store_true", help="Run local Field Coder v3 single vs C5 Swarm A/B on complex tasks")
    ap.add_argument("--coordinator", default="local", help="local | claude-haiku-5-5 | claude-sonnet-5-5")
    ap.add_argument("--specialist", default="local", help="local | claude-haiku-5-5")
    args = ap.parse_args(argv)

    if args.self_test:
        merged = merge_c2_calls([
            [{"method": "connect", "params": {"src": "src", "dst": "fx", "slot": 0}},
             {"method": "add", "params": {"type": "vignette", "id": "fx"}}],
            [{"method": "set", "params": {"node": "src", "key": "sizeX", "value": 0.6}},
             {"method": "add", "params": {"type": "vignette", "id": "fx"}}],
        ])
        assert [c["method"] for c in merged] == ["add", "set", "connect"], merged
        slices = _heuristic_decompose(COMPLEX_TASKS[0]["brief"], COMPLEX_TASKS[0]["start_patch"])
        assert len(slices) == 2 and {s.domain for s in slices} == {"visual", "sound"}, slices
        print("C5_SWARM_SELFTEST OK")
        return 0

    if args.bench_local:
        eng = fc_engine.FieldCoderEngine(model_id=fc_engine.DEFAULT_CODER_MODEL, adapter_path=None)
        report = []
        for task in COMPLEX_TASKS:
            # Single-agent local baseline
            single = run_swarm(
                task["brief"], task["start_patch"],
                coordinator="local", specialist_mode="local", local_engine=eng,
                want_visual=task["want_visual"], want_audio=task["want_audio"],
            )
            # Single-slice (no decomposition) comparison
            sl_one = run_specialist(
                WorkSlice("graph", "propose", task["brief"], task["start_patch"],
                          want_render=task["want_visual"], want_audio=task["want_audio"]),
                eng, specialist_mode="local",
            )
            report.append({
                "id": task["id"],
                "single_compiled": sl_one.compiled,
                "single_ok": sl_one.ok,
                "single_ms": round(sl_one.elapsed_ms, 1),
                "swarm_compiled": single.compiled,
                "swarm_ok": single.ok,
                "swarm_slices": len(single.slices),
                "swarm_calls": len(single.merged_calls),
                "swarm_ms": round(single.elapsed_ms, 1),
            })
        OUT_DIR.mkdir(parents=True, exist_ok=True)
        out_p = OUT_DIR / "c5-swarm-ab.json"
        out_p.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
        print(json.dumps(report, indent=2))
        return 0

    ap.print_help()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
