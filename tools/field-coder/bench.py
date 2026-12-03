#!/usr/bin/env python3
"""Frozen benchmark evaluator for Field Coder arms.

Evaluates any arm on frozen bench_v1.json:
  Arms: S0-0.8B, S0-1.5B, S0-1.5B+Docs, FC-Domain, FC-WSP-Exact,
        FC-WSP-SVD, FC-WSP-TIES, FC-Unified+DPO, FC-System-0.8B, FC-System-1.5B

Records per-item: compiled, oracle_ok, ttft_ms, gen_ms, verify_ms, total_ms, repairs, tokens_out
Computes: Wilson 95% CI, paired bootstrap 95% CI vs baseline, McNemar exact p-value,
          median/IQR/p90 latency, and peak RSS.
Writes raw JSON + CSV into docs/research/field-coder/data/.

Infinite, by Naman Soni (n1m21n), https://infinitedevices.org
"""
from __future__ import annotations

import argparse
import csv
import importlib
import json
import math
import os
import random
import resource
import sys
from pathlib import Path
from typing import Any, Dict, List, Optional, Sequence, Tuple

TOOL_DIR = Path(__file__).resolve().parent
REPO_ROOT = TOOL_DIR.parent.parent
DATA_OUT_DIR = REPO_ROOT / "docs" / "research" / "field-coder" / "data"
BUILD_DIR = REPO_ROOT / "build" / "field-coder"

if str(TOOL_DIR) not in sys.path:
    sys.path.insert(0, str(TOOL_DIR))

from engine import (  # noqa: E402
    ATTRIBUTION,
    DEFAULT_CODER_MODEL,
    DEFAULT_MODEL,
    FieldCoderEngine,
    resolve_best_adapter,
    verify_artifact,
)

# Honest mode (review 2026-11-27): the executor contract is a task card that
# carries `kind` (and fix/iterate mode), nothing else. The repair loop only sees
# checks a user would have without a hidden test; grading runs afterwards with
# the task's full predicates, and its time is not counted as user-facing time.
PILLAR_OF_KIND: Dict[str, str] = {
    "field-synth": "sound", "field-effect": "sound", "field-notes": "sound", "equation": "sound",
    "field-pixel": "visual", "sketch": "visual", "formula": "visual", "shadertoy": "visual",
    "field-primitive": "3d", "field-modifier": "3d", "sketch3d": "3d",
    "inf": "graph", "patch": "graph", "propose": "graph",
}
SOUND_KINDS = ("field-synth", "field-effect", "field-notes", "equation")
PICTURE_KINDS = ("field-pixel", "sketch", "formula", "shadertoy", "field-primitive", "field-modifier", "sketch3d")


def generic_loop_checks(kind: str) -> Tuple[Optional[Dict[str, Any]], bool, bool]:
    """In-loop checks derived from `kind` only: (predicates, want_render, want_audio)."""
    if kind in SOUND_KINDS:
        return {"audible": True}, False, True
    if kind in PICTURE_KINDS:
        return {"non_black": True, "has_detail": True}, True, False
    return None, False, False  # patch / propose: compile + validate only

ARM_CONFIGS: Dict[str, Dict[str, Any]] = {
    "S0-0.8B": {"model": DEFAULT_MODEL, "adapter": None, "rag": False, "repair": 0, "wsp": None, "prompt_mode": "domain"},
    "S0-1.5B": {"model": DEFAULT_CODER_MODEL, "adapter": None, "rag": False, "repair": 0, "wsp": None, "prompt_mode": "domain"},
    "S0-1.5B+Docs": {"model": DEFAULT_CODER_MODEL, "adapter": None, "rag": True, "repair": 0, "wsp": None, "prompt_mode": "domain"},
    "FC-Domain": {"model": DEFAULT_CODER_MODEL, "adapter": "domain", "rag": False, "repair": 0, "wsp": "route", "prompt_mode": "domain"},
    "FC-WSP-Exact": {"model": DEFAULT_CODER_MODEL, "adapter": str(BUILD_DIR / "adapters" / "wsp-exact"), "rag": False, "repair": 0, "wsp": None, "prompt_mode": "domain"},
    "FC-WSP-SVD": {"model": DEFAULT_CODER_MODEL, "adapter": str(BUILD_DIR / "adapters" / "wsp-svd"), "rag": False, "repair": 0, "wsp": None, "prompt_mode": "domain"},
    "FC-WSP-TIES": {"model": DEFAULT_CODER_MODEL, "adapter": str(BUILD_DIR / "adapters" / "wsp-ties"), "rag": False, "repair": 0, "wsp": None, "prompt_mode": "domain"},
    "FC-WSP-Ortho": {"model": DEFAULT_CODER_MODEL, "adapter": str(BUILD_DIR / "adapters" / "wsp-ortho"), "rag": False, "repair": 0, "wsp": None, "prompt_mode": "domain"},
    "FC-Unified+DPO": {"model": DEFAULT_CODER_MODEL, "adapter": str(BUILD_DIR / "adapters" / "unified-dpo"), "rag": False, "repair": 0, "wsp": None, "prompt_mode": "unified"},
    "FC-System-0.8B": {"model": DEFAULT_MODEL, "adapter": str(BUILD_DIR / "adapters" / "unified-dpo-0.8b"), "rag": False, "repair": 2, "wsp": None, "prompt_mode": "unified"},
    "FC-System-1.5B": {"model": DEFAULT_CODER_MODEL, "adapter": str(BUILD_DIR / "adapters" / "unified-dpo"), "rag": False, "repair": 2, "wsp": None, "prompt_mode": "unified"},
    "FC-Domain-System": {"model": DEFAULT_CODER_MODEL, "adapter": "domain", "rag": False, "repair": 2, "wsp": "route", "prompt_mode": "domain"},
    "FC-Hybrid": {"model": DEFAULT_CODER_MODEL, "adapter": "hybrid", "rag": False, "repair": 0, "wsp": "hybrid", "prompt_mode": "hybrid", "schema_project": True, "gym_tune": False, "best_of": 1, "telemetry_refine": False},
    "FC-Hybrid-System": {"model": DEFAULT_CODER_MODEL, "adapter": "hybrid", "rag": False, "repair": 2, "wsp": "hybrid", "prompt_mode": "hybrid", "schema_project": True, "gym_tune": True, "best_of": 1, "telemetry_refine": True},
    "FC-v2-System": {"model": DEFAULT_CODER_MODEL, "adapter": "hybrid", "rag": False, "repair": 2, "wsp": "hybrid", "prompt_mode": "hybrid", "schema_project": True, "gym_tune": True, "best_of": 2, "telemetry_refine": True},
    "FC-v2-Honest": {"model": DEFAULT_CODER_MODEL, "adapter": "hybrid", "rag": False, "repair": 2, "wsp": "hybrid", "prompt_mode": "hybrid", "schema_project": True, "gym_tune": True, "best_of": 2, "telemetry_refine": True, "honest": True},
    # Review R5 executor policy: 1 sample, at most 1 repair, 4 s budget, then hand back.
    "FC-Exec-4s": {"model": DEFAULT_CODER_MODEL, "adapter": "hybrid", "rag": False, "repair": 1, "wsp": "hybrid", "prompt_mode": "hybrid", "schema_project": True, "gym_tune": False, "best_of": 1, "telemetry_refine": False, "honest": True, "budget_ms": 4000},
    # Plan Block 1: same policy, fast in-loop checks (no separate validate, one early frame).
    "FC-Exec-fast": {"model": DEFAULT_CODER_MODEL, "adapter": "hybrid", "rag": False, "repair": 1, "wsp": "hybrid", "prompt_mode": "hybrid", "schema_project": True, "gym_tune": False, "best_of": 1, "telemetry_refine": False, "honest": True, "budget_ms": 4000, "fast_check": True},
    "FC-Exec-fused-q4g64": {"model": DEFAULT_CODER_MODEL, "adapter": "hybrid", "rag": False, "repair": 1, "wsp": "hybrid", "prompt_mode": "hybrid", "schema_project": True, "gym_tune": False, "best_of": 1, "telemetry_refine": False, "honest": True, "budget_ms": 4000, "fast_check": True, "fused": "q4g64"},
    "FC-Exec-fused-q4g32": {"model": DEFAULT_CODER_MODEL, "adapter": "hybrid", "rag": False, "repair": 1, "wsp": "hybrid", "prompt_mode": "hybrid", "schema_project": True, "gym_tune": False, "best_of": 1, "telemetry_refine": False, "honest": True, "budget_ms": 4000, "fast_check": True, "fused": "q4g32"},
    "FC-Exec-fused-q8": {"model": DEFAULT_CODER_MODEL, "adapter": "hybrid", "rag": False, "repair": 1, "wsp": "hybrid", "prompt_mode": "hybrid", "schema_project": True, "gym_tune": False, "best_of": 1, "telemetry_refine": False, "honest": True, "budget_ms": 4000, "fast_check": True, "fused": "q8"},
    "FC-Exec-fused-q6": {"model": DEFAULT_CODER_MODEL, "adapter": "hybrid", "rag": False, "repair": 1, "wsp": "hybrid", "prompt_mode": "hybrid", "schema_project": True, "gym_tune": False, "best_of": 1, "telemetry_refine": False, "honest": True, "budget_ms": 4000, "fast_check": True, "fused": "q6"},
    "FC-Exec-fused-m46": {"model": DEFAULT_CODER_MODEL, "adapter": "hybrid", "rag": False, "repair": 1, "wsp": "hybrid", "prompt_mode": "hybrid", "schema_project": True, "gym_tune": False, "best_of": 1, "telemetry_refine": False, "honest": True, "budget_ms": 4000, "fast_check": True, "fused": "m46"},
    # Plan Block 1.5: full search (best-of 2, gym tune, 2 repairs, critique) on fast checks, uncapped and capped.
    "FC-Fast-Search": {"model": DEFAULT_CODER_MODEL, "adapter": "hybrid", "rag": False, "repair": 2, "wsp": "hybrid", "prompt_mode": "hybrid", "schema_project": True, "gym_tune": True, "best_of": 2, "telemetry_refine": True, "honest": True, "fast_check": True},
    "FC-Fast-Search-6s": {"model": DEFAULT_CODER_MODEL, "adapter": "hybrid", "rag": False, "repair": 2, "wsp": "hybrid", "prompt_mode": "hybrid", "schema_project": True, "gym_tune": True, "best_of": 2, "telemetry_refine": True, "honest": True, "fast_check": True, "budget_ms": 6000},
}


# ---- Statistical Helpers --------------------------------------------------------------------------

def wilson_ci(k: int, n: int, z: float = 1.959963984540054) -> Tuple[float, float, float]:
    """Return (proportion, lower_95, upper_95) using Wilson score interval."""
    if n <= 0:
        return 0.0, 0.0, 0.0
    p = k / n
    denom = 1.0 + (z * z) / n
    center = (p + (z * z) / (2.0 * n)) / denom
    half = (z * math.sqrt((p * (1.0 - p) + (z * z) / (4.0 * n)) / n)) / denom
    return p, max(0.0, center - half), min(1.0, center + half)


def paired_bootstrap_ci(
    a_vals: Sequence[float],
    b_vals: Sequence[float],
    n_boot: int = 5000,
    seed: int = 42,
) -> Tuple[float, float, float]:
    """Paired bootstrap 95% CI of mean(b - a)."""
    n = len(a_vals)
    if n == 0 or n != len(b_vals):
        return 0.0, 0.0, 0.0
    diffs = [float(b_vals[i]) - float(a_vals[i]) for i in range(n)]
    obs = sum(diffs) / n
    rng = random.Random(seed)
    boots: List[float] = []
    for _ in range(n_boot):
        s = 0.0
        for _j in range(n):
            s += diffs[rng.randrange(n)]
        boots.append(s / n)
    boots.sort()
    lo = boots[int(0.025 * (n_boot - 1))]
    hi = boots[int(0.975 * (n_boot - 1))]
    return obs, lo, hi


def mcnemar_exact_p(a_ok: Sequence[bool], b_ok: Sequence[bool]) -> float:
    """Two-sided exact McNemar p-value on discordant pairs (n01, n10)."""
    if len(a_ok) != len(b_ok) or not a_ok:
        return 1.0
    n01 = sum(1 for a, b in zip(a_ok, b_ok) if (not a) and b)
    n10 = sum(1 for a, b in zip(a_ok, b_ok) if a and (not b))
    n = n01 + n10
    if n == 0:
        return 1.0
    k = min(n01, n10)
    # Sum binomial probabilities P(X <= k) for X ~ Binomial(n, 0.5) using log-space for safety
    log_half_n = -n * math.log(2.0)
    tail = 0.0
    for i in range(k + 1):
        log_c = math.lgamma(n + 1) - math.lgamma(i + 1) - math.lgamma(n - i + 1)
        tail += math.exp(log_c + log_half_n)
    return min(1.0, 2.0 * tail)


def _quantile(sorted_vals: Sequence[float], q: float) -> float:
    if not sorted_vals:
        return 0.0
    if len(sorted_vals) == 1:
        return float(sorted_vals[0])
    pos = q * (len(sorted_vals) - 1)
    lo = int(math.floor(pos))
    hi = int(math.ceil(pos))
    frac = pos - lo
    return float(sorted_vals[lo] * (1.0 - frac) + sorted_vals[hi] * frac)


def latency_summary(vals: Sequence[float]) -> Dict[str, float]:
    if not vals:
        return {"mean": 0.0, "median": 0.0, "p25": 0.0, "p75": 0.0, "iqr": 0.0, "p90": 0.0}
    s = sorted(float(v) for v in vals)
    p25 = _quantile(s, 0.25)
    med = _quantile(s, 0.50)
    p75 = _quantile(s, 0.75)
    p90 = _quantile(s, 0.90)
    return {
        "mean": round(sum(s) / len(s), 2),
        "median": round(med, 2),
        "p25": round(p25, 2),
        "p75": round(p75, 2),
        "iqr": round(p75 - p25, 2),
        "p90": round(p90, 2),
    }


def peak_rss_mb() -> float:
    rss = resource.getrusage(resource.RUSAGE_SELF).ru_maxrss
    # macOS reports ru_maxrss in bytes; Linux reports kilobytes.
    if sys.platform == "darwin":
        return rss / (1024.0 * 1024.0)
    return rss / 1024.0


# ---- Bench Loading & Evaluation -------------------------------------------------------------------

def find_bench_file(explicit_path: Optional[str]) -> Path:
    candidates = []
    if explicit_path:
        candidates.append(Path(explicit_path))
    candidates.extend([
        BUILD_DIR / "data" / "bench_v1.json",
        DATA_OUT_DIR / "bench_v1.json",
        TOOL_DIR / "bench_v1.json",
    ])
    for p in candidates:
        if p.exists():
            return p
    raise FileNotFoundError("Could not locate frozen bench_v1.json; pass --bench PATH")


def load_bench_tasks(bench_path: Path, limit: Optional[int] = None) -> List[Dict[str, Any]]:
    raw = json.loads(bench_path.read_text(encoding="utf-8"))
    if isinstance(raw, dict):
        items = raw.get("tasks") or raw.get("items") or []
    elif isinstance(raw, list):
        items = raw
    else:
        raise ValueError(f"Unsupported bench JSON structure in {bench_path}")
    if limit is not None and limit > 0:
        items = items[:limit]
    return list(items)


def _resolve_adapter_and_prompt(
    arm_cfg: Dict[str, Any],
    pillar: str,
    kind: str,
    prompt: str,
    explicit_adapter: Optional[str],
    model_id: str,
    item_prompt_domain: Optional[str] = None,
) -> Tuple[Optional[str], Optional[str]]:
    if explicit_adapter is not None:
        p_mode = "unified" if (arm_cfg.get("prompt_mode") == "unified" and not arm_cfg.get("rag")) else (item_prompt_domain or pillar)
        return explicit_adapter, p_mode

    adapter = arm_cfg.get("adapter")
    if adapter == "hybrid":
        return resolve_best_adapter(
            kind or pillar,
            prompt=prompt,
            model_id=model_id,
            pillar_hint=item_prompt_domain if item_prompt_domain in ("fix", "iterate") else pillar,
        )

    if arm_cfg.get("prompt_mode") == "unified" and not arm_cfg.get("rag"):
        p_mode = "unified"
    else:
        p_mode = item_prompt_domain or pillar

    if adapter == "domain":
        sub = "0.8b" if "0.8B" in model_id else "1.5b"
        routed = pillar
        try:
            wsp = importlib.import_module("wsp")
            if hasattr(wsp, "TaskRouter"):
                weights = wsp.TaskRouter().route(prompt, kind=kind)
                if isinstance(weights, dict) and weights:
                    routed = max(weights, key=lambda k: weights[k])
        except Exception:
            pass
        for cand in (
            BUILD_DIR / "adapters" / sub / routed,
            BUILD_DIR / "adapters" / routed,
            BUILD_DIR / "adapters" / sub / pillar,
            BUILD_DIR / "adapters" / pillar,
        ):
            if cand.exists():
                return str(cand), p_mode
        return None, p_mode
    if adapter and Path(adapter).exists():
        return str(adapter), p_mode
    return None, p_mode


def evaluate_arm(
    arm: str,
    tasks: List[Dict[str, Any]],
    model_override: Optional[str] = None,
    adapter_override: Optional[str] = None,
    bin_path: Optional[str] = None,
    mock: bool = False,
    is_bench_v2: bool = False,
    task_context: bool = True,
) -> Dict[str, Any]:
    if arm not in ARM_CONFIGS:
        raise ValueError(f"Unknown arm '{arm}'. Expected one of: {', '.join(ARM_CONFIGS)}")
    cfg = ARM_CONFIGS[arm]
    model_id = model_override or cfg["model"]
    # An installed llama pack (FIELD_CODER_HOME with runtime.json) is benched as shipped: the gate in
    # .github/workflows/field-coder-pack.yml compares it against the MLX numbers before publishing.
    from engine import make_engine  # noqa: PLC0415
    engine = make_engine(model_id=model_id, mock=mock)
    if not mock and engine.__class__.__name__ == "LlamaEngine":
        model_id = engine.model_id
    no_budget = os.environ.get("FIELD_CODER_BENCH_NO_BUDGET") == "1"
    oracles_mod = None
    if is_bench_v2:
        try:
            oracles_mod = importlib.import_module("oracles")
        except Exception:
            oracles_mod = None

    rows: List[Dict[str, Any]] = []
    for idx, item in enumerate(tasks):
        item_id = str(item.get("id") or f"task_{idx:03d}")
        kind = str(item.get("kind") or "field-pixel")
        honest = bool(cfg.get("honest"))
        pillar = PILLAR_OF_KIND.get(kind, "visual") if honest else str(item.get("domain") or "visual")
        prompt = str(item.get("prompt") or "")
        predicates = item.get("predicates")
        start_patch = item.get("start_patch")
        pred_dict = predicates if isinstance(predicates, dict) else {}

        want_audio = bool(
            item.get("want_audio")
            or kind in ("field-synth", "field-effect", "field-notes", "equation")
            or (is_bench_v2 and pillar == "sound")
            or pred_dict.get("audible")
        )
        want_render = bool(
            item.get("want_render")
            or item.get("want_visual")
            or (is_bench_v2 and pillar in ("visual", "3d", "graph") and kind != "propose")
            or any(pred_dict.get(k) for k in ("non_black", "has_detail", "motion_changes"))
        )

        adapter, prompt_domain_override = _resolve_adapter_and_prompt(
            cfg, pillar, kind, prompt, adapter_override, model_id, item.get("prompt_domain")
        )
        fused_variant = cfg.get("fused")
        fused_dir = (BUILD_DIR / "fused" / f"{Path(adapter).name}-{fused_variant}") if (fused_variant and adapter) else None
        if fused_dir is not None and fused_dir.exists():
            # Plan Block 1.3: the adapter baked into its own quantized model.
            if engine.model_id != str(fused_dir) or engine.adapter_path is not None:
                engine.switch_model(model_id=str(fused_dir), adapter_path=None)
        elif adapter != engine.adapter_path or engine.model_id != model_id:
            engine.switch_model(model_id=model_id, adapter_path=adapter)

        if honest:
            loop_preds, loop_render, loop_audio = generic_loop_checks(kind)
        else:
            loop_preds, loop_render, loop_audio = predicates, want_render, want_audio

        res = engine.generate_verified(
            domain=kind,
            user_prompt=prompt,
            context=item.get("context"),
            max_tokens=int(item.get("max_tokens", 512 if is_bench_v2 else 384)),
            max_repairs=int(cfg["repair"]),
            verify=True,
            want_render=loop_render,
            want_audio=loop_audio,
            predicates=loop_preds,
            budget_ms=None if no_budget else cfg.get("budget_ms"),
            fast_check=bool(cfg.get("fast_check")),
            start_patch=start_patch,
            use_rag_docs=bool(cfg["rag"]),
            prompt_domain_override=prompt_domain_override,
            bin_path=bin_path,
            best_of=int(cfg.get("best_of", 1)),
            schema_project=bool(cfg.get("schema_project", False)),
            gym_tune=bool(cfg.get("gym_tune", False)),
            telemetry_refine=bool(cfg.get("telemetry_refine", False)),
            task_context=task_context,
        )
        perceptual_reward = None
        reward_flags: List[str] = []
        compiled = bool(res.compiled)
        oracle_ok = bool(res.oracle_ok)
        grade_errors: List[Dict[str, Any]] = []
        if honest and not mock:
            grade = verify_artifact(
                res.output,
                domain=kind,
                want_render=want_render,
                want_audio=want_audio,
                predicates=predicates,
                start_patch=start_patch,
                bin_path=bin_path,
            )
            compiled = bool(grade.get("compiled"))
            oracle_ok = bool(grade.get("ok"))
            grade_errors = list(grade.get("errors") or [])
        if is_bench_v2 and oracles_mod is not None and hasattr(oracles_mod, "compute_perceptual_reward"):
            rep_for_score = {"compiled": compiled, "oracle_ok": oracle_ok, **res.render_stats}
            graded = oracles_mod.compute_perceptual_reward(rep_for_score, domain=pillar, code=res.output)
            perceptual_reward = round(float(graded.get("reward", 0.0)), 4)
            reward_flags = list(graded.get("flags", []))
            has_hack = any("hack" in f or "clipping" in f or "black_or_blown" in f or "silent" in f for f in reward_flags)
            oracle_ok = bool(compiled and perceptual_reward >= 0.72 and not has_hack)

        row_entry: Dict[str, Any] = {
            "id": item_id,
            "arm": arm,
            "domain": pillar,
            "kind": kind,
            "compiled": compiled,
            "oracle_ok": oracle_ok,
            "honest": honest,
            "loop_ok": bool(res.ok),
            "time_to_verified_ms": round(res.total_ms, 2),
            "budget_hit": bool(getattr(res, "budget_hit", False)),
            "ttft_ms": round(res.ttft_ms, 2),
            "gen_ms": round(res.gen_ms, 2),
            "verify_ms": round(res.verify_ms, 2),
            "total_ms": round(res.total_ms, 2),
            "repairs": res.repairs,
            "tokens_out": res.tokens_out,
            "error_codes": [str(e.get("code", "")) for e in res.errors[:3]],
            "error_summary": (str(res.errors[0].get("message", ""))[:160] if res.errors else ""),
            "grade_errors": [str(e.get("message", ""))[:160] for e in grade_errors[:3]],
            "output": res.output,
        }
        if perceptual_reward is not None:
            row_entry["perceptual_reward"] = perceptual_reward
            row_entry["reward_flags"] = reward_flags
        rows.append(row_entry)

    n = len(rows)
    n_comp = sum(1 for r in rows if r["compiled"])
    n_oracle = sum(1 for r in rows if r["oracle_ok"])
    comp_p, comp_lo, comp_hi = wilson_ci(n_comp, n)
    ora_p, ora_lo, ora_hi = wilson_ci(n_oracle, n)

    by_domain: Dict[str, Dict[str, Any]] = {}
    for dom in ("sound", "visual", "3d", "graph"):
        d_rows = [r for r in rows if r["domain"] == dom]
        if not d_rows:
            continue
        dn = len(d_rows)
        dc = sum(1 for r in d_rows if r["compiled"])
        do = sum(1 for r in d_rows if r["oracle_ok"])
        by_domain[dom] = {
            "n": dn,
            "compiled_count": dc,
            "compiled_rate": round(dc / dn, 4),
            "oracle_ok_count": do,
            "oracle_ok_rate": round(do / dn, 4),
        }

    return {
        "arm": arm,
        "model": model_id,
        "n": n,
        "compiled_count": n_comp,
        "compiled_rate": round(comp_p, 4),
        "compiled_wilson_95": [round(comp_lo, 4), round(comp_hi, 4)],
        "oracle_ok_count": n_oracle,
        "oracle_ok_rate": round(ora_p, 4),
        "oracle_wilson_95": [round(ora_lo, 4), round(ora_hi, 4)],
        "by_domain": by_domain,
        "latency_ms": {
            "ttft": latency_summary([r["ttft_ms"] for r in rows]),
            "gen": latency_summary([r["gen_ms"] for r in rows]),
            "verify": latency_summary([r["verify_ms"] for r in rows]),
            "total": latency_summary([r["total_ms"] for r in rows]),
        },
        "peak_rss_mb": round(peak_rss_mb(), 2),
        "items": rows,
        "attribution": ATTRIBUTION,
    }


def compare_against_baseline(arm_result: Dict[str, Any], baseline_result: Dict[str, Any]) -> Dict[str, Any]:
    a_items = {r["id"]: r for r in baseline_result["items"]}
    b_items = {r["id"]: r for r in arm_result["items"]}
    shared_ids = [i for i in a_items if i in b_items]
    a_comp = [bool(a_items[i]["compiled"]) for i in shared_ids]
    b_comp = [bool(b_items[i]["compiled"]) for i in shared_ids]
    a_ora = [bool(a_items[i]["oracle_ok"]) for i in shared_ids]
    b_ora = [bool(b_items[i]["oracle_ok"]) for i in shared_ids]

    comp_diff, comp_lo, comp_hi = paired_bootstrap_ci([float(x) for x in a_comp], [float(x) for x in b_comp])
    ora_diff, ora_lo, ora_hi = paired_bootstrap_ci([float(x) for x in a_ora], [float(x) for x in b_ora])

    return {
        "baseline": baseline_result["arm"],
        "n_paired": len(shared_ids),
        "compiled_diff": round(comp_diff, 4),
        "compiled_bootstrap_95": [round(comp_lo, 4), round(comp_hi, 4)],
        "compiled_mcnemar_p": mcnemar_exact_p(a_comp, b_comp),
        "oracle_diff": round(ora_diff, 4),
        "oracle_bootstrap_95": [round(ora_lo, 4), round(ora_hi, 4)],
        "oracle_mcnemar_p": mcnemar_exact_p(a_ora, b_ora),
    }


def write_arm_outputs(arm_result: Dict[str, Any], out_dir: Path, prefix: str = "") -> Tuple[Path, Path]:
    out_dir.mkdir(parents=True, exist_ok=True)
    slug = f"{prefix}{arm_result['arm']}"
    json_path = out_dir / f"{slug}.json"
    csv_path = out_dir / f"{slug}.csv"
    json_path.write_text(json.dumps(arm_result, indent=2, ensure_ascii=False), encoding="utf-8")

    fieldnames = [
        "id",
        "arm",
        "domain",
        "compiled",
        "oracle_ok",
        "ttft_ms",
        "gen_ms",
        "verify_ms",
        "total_ms",
        "repairs",
        "tokens_out",
    ]
    with csv_path.open("w", newline="", encoding="utf-8") as fh:
        writer = csv.DictWriter(fh, fieldnames=fieldnames)
        writer.writeheader()
        for row in arm_result["items"]:
            writer.writerow({k: row[k] for k in fieldnames})

    return json_path, csv_path


def update_eval_summary(out_dir: Path) -> Path:
    """Aggregate all evaluated arm JSONs into `eval_results.json` for build_tables.py."""
    rows: List[Dict[str, Any]] = []
    for arm in ARM_CONFIGS:
        p = out_dir / f"{arm}.json"
        if not p.exists():
            continue
        data = json.loads(p.read_text(encoding="utf-8"))
        rows.append({
            "variant": arm,
            "domain": "all",
            "compile_pass_at_1": data.get("compiled_rate", 0.0),
            "oracle_pass_at_1": data.get("oracle_ok_rate", 0.0),
            "n": data.get("n", 0),
        })
        for dom, info in (data.get("by_domain") or {}).items():
            rows.append({
                "variant": arm,
                "domain": dom,
                "compile_pass_at_1": info.get("compiled_rate", 0.0),
                "oracle_pass_at_1": info.get("oracle_ok_rate", 0.0),
                "n": info.get("n", 0),
            })
    summary_path = out_dir / "eval_results.json"
    summary_path.write_text(json.dumps({"results": rows}, indent=2), encoding="utf-8")
    return summary_path


def main(argv: Optional[List[str]] = None) -> int:
    parser = argparse.ArgumentParser(description="Field Coder frozen benchmark evaluator")
    parser.add_argument("--arm", nargs="+", default=["S0-0.8B"], choices=list(ARM_CONFIGS.keys()))
    parser.add_argument("--baseline", default="S0-0.8B", help="Baseline arm JSON/name for paired comparison")
    parser.add_argument("--bench", default=None, help="Path to frozen bench_v1.json")
    parser.add_argument("--out-dir", default=str(DATA_OUT_DIR), help="Directory for raw JSON + CSV outputs")
    parser.add_argument("--model", default=None, help="Override model ID")
    parser.add_argument("--adapter", default=None, help="Override adapter path")
    parser.add_argument("--split", default=None, choices=["dev", "test"], help="bench_v3: run only this split")
    parser.add_argument("--limit", type=int, default=None, help="Evaluate only first N tasks")
    parser.add_argument("--bin", default=None, help="Path to Infinite binary")
    parser.add_argument("--mock", action="store_true", help="Run with mock model outputs (pipeline verification)")
    parser.add_argument("--no-task-context", action="store_true",
                        help="Leave out the C4 task context (node map, live state, example): the before arm")
    args = parser.parse_args(argv)

    bench_path = find_bench_file(args.bench)
    raw_bench = json.loads(bench_path.read_text(encoding="utf-8"))
    is_bench_v2 = isinstance(raw_bench, dict) and raw_bench.get("version") == "bench_v2_spec"
    file_prefix = "bench_v2_" if is_bench_v2 else ""
    if isinstance(raw_bench, dict) and raw_bench.get("version") == "bench_v3":
        file_prefix = f"bench_v3_{args.split or 'all'}_"
    if args.no_task_context:
        file_prefix += "nocontext_"
    tasks = load_bench_tasks(bench_path, limit=None)
    if args.split:
        tasks = [t for t in tasks if t.get("split") == args.split]
    if args.limit:
        tasks = tasks[: args.limit]
    out_dir = Path(args.out_dir)

    results: Dict[str, Dict[str, Any]] = {}
    for arm in args.arm:
        res = evaluate_arm(
            arm,
            tasks,
            model_override=args.model,
            adapter_override=args.adapter,
            bin_path=args.bin,
            mock=args.mock,
            is_bench_v2=is_bench_v2,
            task_context=not args.no_task_context,
        )
        if is_bench_v2:
            rews = [float(r.get("perceptual_reward", 0.0)) for r in res["items"]]
            res["mean_perceptual_reward"] = round(sum(rews) / max(len(rews), 1), 4)
            res["bench_version"] = "bench_v2_spec"
        results[arm] = res
        jp, cp = write_arm_outputs(res, out_dir, prefix=file_prefix)
        extra = f" mean_reward={res['mean_perceptual_reward']:.3f}" if is_bench_v2 else ""
        print(
            f"[{arm}] n={res['n']} compiled={res['compiled_rate']:.1%} "
            f"oracle_ok={res['oracle_ok_rate']:.1%}{extra} "
            f"median_total={res['latency_ms']['total']['median']:.1f}ms -> {jp.name}, {cp.name}"
        )

    # Compare against baseline if loaded or evaluated
    baseline_res = results.get(args.baseline)
    if baseline_res is None:
        base_file = out_dir / f"{file_prefix}{args.baseline}.json"
        if base_file.exists():
            baseline_res = json.loads(base_file.read_text(encoding="utf-8"))

    if baseline_res is not None:
        for arm, res in results.items():
            if arm == baseline_res["arm"]:
                continue
            comp = compare_against_baseline(res, baseline_res)
            res["comparison_vs_baseline"] = comp
            write_arm_outputs(res, out_dir, prefix=file_prefix)
            print(
                f"  vs {comp['baseline']}: Δoracle={comp['oracle_diff']:+.1%} "
                f"95%CI=[{comp['oracle_bootstrap_95'][0]:+.1%}, {comp['oracle_bootstrap_95'][1]:+.1%}] "
                f"p={comp['oracle_mcnemar_p']:.4g}"
            )

    if not args.limit and not is_bench_v2:
        update_eval_summary(out_dir)

    return 0


if __name__ == "__main__":
    sys.exit(main())
