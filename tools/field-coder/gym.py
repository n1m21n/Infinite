#!/usr/bin/env python3
"""Engine-as-a-Gym: Five self-improving feedback loops for Field Coder.

Loops implemented:
  1. Engine-Guided Parameter & Value Search (`tune_parameters`)
  2. Telemetry Self-Critique Loop (`format_telemetry_critique`, `telemetry_critique_loop`)
  3. Multimodal Frontier Critic Distillation Harness (`build_critic_prompt`, `record_distilled_trajectory`)
  4. Graded Perceptual Reward / RLVR (`oracles.compute_perceptual_reward`, verified via `reward-test`)
  5. Continual Self-Play + Orthogonal Grafting (`self_play_record` -> `continual.py`)

Infinite, by Naman Soni (n1m21n), https://infinitedevices.org
"""
from __future__ import annotations

import argparse
import json
import random
import re
import sys
from pathlib import Path
from typing import Any, Dict, List, Optional, Tuple

TOOL_DIR = Path(__file__).resolve().parent
REPO_ROOT = TOOL_DIR.parent.parent
BUILD_DIR = REPO_ROOT / "build" / "field-coder"
TRAJECTORIES_PATH = BUILD_DIR / "data" / "v2_trajectories.jsonl"

if str(TOOL_DIR) not in sys.path:
    sys.path.insert(0, str(TOOL_DIR))

import continual  # noqa: E402
import oracles  # noqa: E402


# ---- Loop 1: Coordinate Search over Field Params & .inf Numeric Params ----------------------------

_FIELD_PARAM_RE = re.compile(
    r"^(param\s+float\s+)([A-Za-z_]\w*)(\s*=\s*)(-?\d+(?:\.\d+)?)"
    r"(\s*\[\s*(-?\d+(?:\.\d+)?)\s*,\s*(-?\d+(?:\.\d+)?)\s*\])",
    re.MULTILINE,
)
_INF_FLOAT_RE = re.compile(r"^(\s*f\s+)([A-Za-z_]\w*)(\s+)(-?\d+(?:\.\d+)?)\s*$", re.MULTILINE)


def _extract_tunable_params(source: str, is_patch: bool) -> List[Dict[str, Any]]:
    params: List[Dict[str, Any]] = []
    if is_patch:
        for m in _INF_FLOAT_RE.finditer(source):
            key = m.group(2)
            if key in ("width", "height", "distance"):
                continue
            val = float(m.group(4))
            lo = 0.0 if val >= 0 else val * 2.0
            hi = max(abs(val) * 3.0, 2.0)
            params.append({"name": key, "val": val, "lo": lo, "hi": hi, "span": m.span(4)})
    else:
        for m in _FIELD_PARAM_RE.finditer(source):
            params.append({
                "name": m.group(2),
                "val": float(m.group(4)),
                "lo": float(m.group(6)),
                "hi": float(m.group(7)),
                "span": m.span(4),
            })
    return params


def _apply_param_values(source: str, params: List[Dict[str, Any]], values: List[float]) -> str:
    # Apply from right to left so spans remain valid.
    ordered = sorted(zip(params, values), key=lambda pair: pair[0]["span"][0], reverse=True)
    text = source
    for p, v in ordered:
        s, e = p["span"]
        text = text[:s] + f"{v:.4g}" + text[e:]
    return text


def _eval_candidate(
    code: str,
    kind: str,
    domain: str,
    predicates: Optional[Any],
    bin_path: str,
) -> Tuple[Dict[str, Any], Dict[str, Any]]:
    is_patch = kind in ("patch", "inf")
    if is_patch:
        rep = oracles.verify_patch(
            code,
            want_visual=(domain in ("visual", "3d")),
            want_audio=(domain == "sound"),
            predicates=predicates,
            bin_path=bin_path,
        )
    else:
        rep = oracles.verify_code(code, kind=kind, want_render=True, predicates=predicates, bin_path=bin_path)
    graded = oracles.compute_perceptual_reward(rep, domain=domain, code=code)
    return rep, graded


def tune_parameters(
    source: str,
    kind: str,
    domain: str,
    predicates: Optional[Any] = None,
    max_evals: int = 8,
    seed: int = 42,
    bin_path: str = oracles.DEFAULT_BIN,
) -> Dict[str, Any]:
    """Loop 1: Coordinate + random-restart search over param floats against live Infinite telemetry."""
    is_patch = kind in ("patch", "inf")
    base_rep, base_graded = _eval_candidate(source, kind, domain, predicates, bin_path)
    params = _extract_tunable_params(source, is_patch=is_patch)

    result: Dict[str, Any] = {
        "kind": kind,
        "domain": domain,
        "initial_reward": base_graded["reward"],
        "initial_flags": base_graded["flags"],
        "initial_compiled": base_graded["compiled"],
        "initial_oracle_ok": base_graded["oracle_ok"],
        "best_code": source,
        "best_reward": base_graded["reward"],
        "best_flags": base_graded["flags"],
        "best_oracle_ok": base_graded["oracle_ok"],
        "improved": False,
        "evals": 1,
        "tuned_params": {},
    }
    if not base_graded["compiled"]:
        return result

    cur_vals = [p["val"] for p in params]
    best_vals = list(cur_vals)
    best_code = source
    best_graded = base_graded
    rng = random.Random(seed)
    evals = 1

    # Coordinate probes across [lo, hi] including low-end attenuation + mid/high points
    for p_idx, p in enumerate(params):
        lo, hi, v0 = p["lo"], p["hi"], best_vals[p_idx]
        span = max(hi - lo, 1e-3)
        cands = [
            max(lo, min(hi, lo + 0.08 * span)),
            max(lo, min(hi, lo + 0.16 * span)),
            max(lo, min(hi, v0 * 0.25)),
            max(lo, min(hi, lo + 0.35 * span)),
            max(lo, min(hi, lo + 0.65 * span)),
            max(lo, min(hi, rng.uniform(lo + 0.1 * span, hi - 0.1 * span))),
        ]
        for cand_v in cands:
            if evals >= max_evals:
                break
            trial_vals = list(best_vals)
            trial_vals[p_idx] = cand_v
            trial_code = _apply_param_values(source, params, trial_vals)
            _, t_graded = _eval_candidate(trial_code, kind, domain, predicates, bin_path)
            evals += 1
            if t_graded["reward"] > best_graded["reward"] + 1e-4 or (
                t_graded["oracle_ok"] and not best_graded["oracle_ok"]
            ):
                best_vals = trial_vals
                best_code = trial_code
                best_graded = t_graded
            if best_graded["oracle_ok"] and best_graded["reward"] >= 0.90:
                break
        if evals >= max_evals or (best_graded["oracle_ok"] and best_graded["reward"] >= 0.90):
            break

    # DSP headroom soft-limiting fallback for clipping audio kernels when param search didn't resolve clipping
    if (
        not is_patch
        and kind in ("field-synth", "field-effect")
        and not best_graded["oracle_ok"]
        and any("clipping" in f for f in best_graded.get("flags", []))
    ):
        out_matches = list(re.finditer(r"^(\s*out\s*=\s*)(.+)$", best_code, re.MULTILINE))
        if out_matches:
            m = out_matches[-1]
            prefix, expr = m.group(1), m.group(2).strip()
            for atten in (0.35, 0.18, 0.08):
                trial_code = (
                    best_code[: m.start()]
                    + f"{prefix}clamp(({expr}) * {atten}, -0.85, 0.85)"
                    + best_code[m.end() :]
                )
                _, t_graded = _eval_candidate(trial_code, kind, domain, predicates, bin_path)
                evals += 1
                if t_graded["compiled"] and (
                    t_graded["reward"] > best_graded["reward"] + 1e-4
                    or (t_graded["oracle_ok"] and not best_graded["oracle_ok"])
                ):
                    best_code = trial_code
                    best_graded = t_graded
                    if best_graded["oracle_ok"]:
                        break

    result.update({
        "best_code": best_code,
        "best_reward": best_graded["reward"],
        "best_flags": best_graded["flags"],
        "best_oracle_ok": best_graded["oracle_ok"],
        "improved": best_code != source and (best_graded["reward"] > base_graded["reward"] or (best_graded["oracle_ok"] and not base_graded["oracle_ok"])),
        "evals": evals,
        "tuned_params": {p["name"]: round(v, 4) for p, v in zip(params, best_vals)},
    })
    return result


# ---- Loop 2: Telemetry Self-Critique Loop ---------------------------------------------------------

def format_telemetry_critique(
    domain: str,
    prev_output: str,
    report: Dict[str, Any],
    graded: Dict[str, Any],
) -> str:
    """Turn raw Infinite audio/frame stats + perceptual flags into an actionable critique prompt."""
    hints: List[str] = []
    asum = report.get("audio_summary")
    fstats = report.get("frame_stats") or []
    flags = graded.get("flags", [])

    if asum:
        rms = asum.get("rms_dbfs")
        peak = asum.get("sample_peak_dbfs")
        sil = asum.get("silence_ratio")
        hints.append(f"Audio stats: rms_dbfs={rms}, peak_dbfs={peak}, silence_ratio={sil}.")
        if any("clipping" in f for f in flags):
            hints.append("DIAGNOSIS: Signal clips (> -0.5 dBFS). Lower output gain or wrap with `tanh(...)` soft saturation.")
        if any("silent" in f for f in flags):
            hints.append("DIAGNOSIS: Audio is silent or below -55 dBFS. Ensure `gate` / oscillator phase runs and `out = ...` is non-zero.")
        if any("wall_of_sound" in f for f in flags):
            hints.append("DIAGNOSIS: Flat/DC signal lacking dynamics. Add envelope/LFO modulation or harmonic variation.")

    if fstats:
        luma = fstats[0].get("mean_luma")
        rng = max(float(f.get("max_luma", 0.0) or 0.0) - float(f.get("min_luma", 0.0) or 0.0) for f in fstats)
        pdiff = report.get("pixel_diff", 0.0)
        hints.append(f"Visual/3D stats: mean_luma={luma}, luma_range={rng:.3f}, motion_diff={pdiff:.4f}.")
        if any("black_or_blown" in f for f in flags):
            hints.append("DIAGNOSIS: Frame luminance out of [0.055, 0.894]. Add visible lighting/emissive base color in middle tones.")
        if any("flat_frame" in f for f in flags):
            hints.append("DIAGNOSIS: Flat contrast (range <= 0.04). Add spatial shading, rim light, or gradient structure.")
        if any("noise_flicker" in f for f in flags) or any("white_noise" in f for f in flags):
            hints.append("DIAGNOSIS: Unstructured noise. Use coherent `uv`/`p`/`P` math instead of pure `rand()`.")

    if not hints:
        hints.append(f"Perceptual reward={graded.get('reward')}; flags={flags}.")

    critique_text = "\n".join(hints)
    return (
        f"Your previous `{domain}` output compiled, but headless telemetry flagged perceptual weaknesses:\n"
        f"{critique_text}\n\n"
        f"Previous code:\n```\n{prev_output}\n```\n\n"
        f"Refine the `{domain}` code to fix every issue above and output ONLY the improved code."
    )


def telemetry_critique_loop(
    engine_obj: Any,
    domain: str,
    prompt: str,
    kind: str,
    predicates: Optional[Any] = None,
    max_iters: int = 2,
) -> Dict[str, Any]:
    """Loop 2: Generate draft v1 -> Infinite telemetry -> critique -> v2 trajectory."""
    res = engine_obj.generate_verified(
        domain=kind,
        user_prompt=prompt,
        want_render=(domain in ("visual", "3d")),
        want_audio=(domain == "sound"),
        predicates=predicates,
        max_repairs=1,
    )
    trajectory: List[Dict[str, Any]] = []
    cur_code = res.output
    cur_rep = {"compiled": res.compiled, "oracle_ok": res.oracle_ok, **res.render_stats}
    cur_graded = oracles.compute_perceptual_reward(cur_rep, domain=domain, code=cur_code)
    trajectory.append({"step": 1, "code": cur_code, "reward": cur_graded["reward"], "flags": cur_graded["flags"]})

    for step in range(2, max_iters + 2):
        if cur_graded["reward"] >= 0.85 and cur_graded["oracle_ok"]:
            break
        critique_prompt = format_telemetry_critique(domain, cur_code, cur_rep, cur_graded)
        nxt = engine_obj.generate_verified(
            domain=kind,
            user_prompt=critique_prompt,
            want_render=(domain in ("visual", "3d")),
            want_audio=(domain == "sound"),
            predicates=predicates,
            max_repairs=1,
        )
        nxt_rep = {"compiled": nxt.compiled, "oracle_ok": nxt.oracle_ok, **nxt.render_stats}
        nxt_graded = oracles.compute_perceptual_reward(nxt_rep, domain=domain, code=nxt.output)
        trajectory.append({"step": step, "code": nxt.output, "reward": nxt_graded["reward"], "flags": nxt_graded["flags"]})
        if nxt_graded["reward"] > cur_graded["reward"]:
            cur_code, cur_rep, cur_graded = nxt.output, nxt_rep, nxt_graded

    return {
        "prompt": prompt,
        "domain": domain,
        "kind": kind,
        "final_code": cur_code,
        "final_reward": cur_graded["reward"],
        "trajectory": trajectory,
    }


# ---- Loop 3 & Loop 5: Multimodal Frontier Critic Distillation & Self-Play -------------------------

def build_critic_prompt(
    prompt: str,
    code: str,
    kind: str,
    report: Dict[str, Any],
    graded: Dict[str, Any],
) -> Dict[str, Any]:
    """Loop 3: Build structured critique packet for offline multimodal frontier distillation."""
    return {
        "task_prompt": prompt,
        "kind": kind,
        "code": code,
        "reward": graded.get("reward"),
        "flags": graded.get("flags", []),
        "frame_stats": report.get("frame_stats", []),
        "audio_summary": report.get("audio_summary"),
        "critic_instruction": (
            "Inspect the rendered frame/audio telemetry and critique artistic composition, contrast, "
            "timbral movement, and Infinite DSL idiomatic craft, then emit improved code."
        ),
    }


def record_distilled_trajectory(
    prompt: str,
    domain: str,
    kind: str,
    draft_code: str,
    critique: str,
    improved_code: str,
    out_path: Path = TRAJECTORIES_PATH,
    bin_path: str = oracles.DEFAULT_BIN,
) -> Dict[str, Any]:
    """Loop 3 + Loop 5: Verify critic-improved code with Infinite and record both SFT trajectory & continual buffer."""
    is_patch = kind in ("patch", "inf")
    if is_patch:
        rep_before = oracles.verify_patch(draft_code, want_visual=(domain in ("visual", "3d")), want_audio=(domain == "sound"), bin_path=bin_path)
        rep_after = oracles.verify_patch(improved_code, want_visual=(domain in ("visual", "3d")), want_audio=(domain == "sound"), bin_path=bin_path)
    else:
        rep_before = oracles.verify_code(draft_code, kind=kind, want_render=True, bin_path=bin_path)
        rep_after = oracles.verify_code(improved_code, kind=kind, want_render=True, bin_path=bin_path)

    g_before = oracles.compute_perceptual_reward(rep_before, domain=domain, code=draft_code)
    g_after = oracles.compute_perceptual_reward(rep_after, domain=domain, code=improved_code)

    saved = False
    if g_after["compiled"] and g_after["reward"] >= g_before["reward"]:
        out_path.parent.mkdir(parents=True, exist_ok=True)
        row = {
            "prompt": prompt,
            "domain": domain,
            "kind": kind,
            "draft_reward": g_before["reward"],
            "improved_reward": g_after["reward"],
            "critique": critique,
            "draft_code": draft_code,
            "improved_code": improved_code,
        }
        with out_path.open("a", encoding="utf-8") as fh:
            fh.write(json.dumps(row, ensure_ascii=False) + "\n")
        continual.record_verified_sample(prompt, domain, kind, improved_code, rep_after)
        saved = True

    return {
        "saved": saved,
        "draft_reward": g_before["reward"],
        "improved_reward": g_after["reward"],
    }


def self_play_record(
    prompt: str,
    domain: str,
    kind: str,
    tuned_result: Dict[str, Any],
) -> Dict[str, Any]:
    """Loop 5: Push any strictly improved Loop 1 parameter-tuning win into continual_buffer.jsonl."""
    if not tuned_result.get("improved"):
        return {"recorded": False, "reason": "not_improved"}
    return continual.record_verified_sample(
        prompt=prompt,
        domain=domain,
        kind=kind,
        output=tuned_result["best_code"],
        oracle_result={"compiled": True, "oracle_ok": bool(tuned_result.get("best_oracle_ok", True))},
    )


# ---- Anti-Reward-Hacking & Perceptual Unit Verification (Pure CPU) --------------------------------

def run_reward_tests() -> Dict[str, Any]:
    """Verify Loop 4 graded perceptual reward & anti-reward-hacking guards deterministically."""
    # 1. Good balanced visual render
    good_vis = oracles.compute_perceptual_reward(
        {
            "compiled": True,
            "oracle_ok": True,
            "frame_stats": [
                {"mean_luma": 0.42, "min_luma": 0.05, "max_luma": 0.88, "mean_rgb": [0.55, 0.35, 0.25]},
                {"mean_luma": 0.45, "min_luma": 0.06, "max_luma": 0.90, "mean_rgb": [0.57, 0.36, 0.26]},
            ],
            "pixel_diff": 0.04,
        },
        domain="visual",
        code="p = vec2((uv.x-0.5)*aspect, uv.y-0.5);\ncol = vec3(0.5 + 0.4*sin(length(p)*8.0 - t), 0.3, 0.2);",
    )
    assert good_vis["reward"] >= 0.85, f"Expected high reward for balanced visual, got {good_vis}"

    # 2. Black frame hack
    black_vis = oracles.compute_perceptual_reward(
        {
            "compiled": True,
            "oracle_ok": False,
            "frame_stats": [{"mean_luma": 0.001, "min_luma": 0.0, "max_luma": 0.002, "mean_rgb": [0.0, 0.0, 0.0]}],
            "pixel_diff": 0.0,
        },
        domain="visual",
        code="col = vec3(0.0);",
    )
    assert black_vis["reward"] < 0.25 and any("black_or_blown" in f for f in black_vis["flags"]), black_vis

    # 3. Pure white-noise visual reward hack (high range + high pixel_diff from raw rand)
    noise_hack = oracles.compute_perceptual_reward(
        {
            "compiled": True,
            "oracle_ok": True,
            "frame_stats": [
                {"mean_luma": 0.5, "min_luma": 0.0, "max_luma": 1.0, "mean_rgb": [0.5, 0.5, 0.5]},
                {"mean_luma": 0.5, "min_luma": 0.0, "max_luma": 1.0, "mean_rgb": [0.5, 0.5, 0.5]},
            ],
            "pixel_diff": 0.72,
        },
        domain="visual",
        code="col = vec3(rand(t));",
    )
    assert noise_hack["reward"] < good_vis["reward"] - 0.25 and "white_noise_reward_hack" in noise_hack["flags"], noise_hack

    # 4. Clean dynamic audio vs clipped square wall-of-sound
    good_aud = oracles.compute_perceptual_reward(
        {
            "compiled": True,
            "oracle_ok": True,
            "audio_summary": {"rms_dbfs": -14.0, "sample_peak_dbfs": -2.5, "silence_ratio": 0.0, "non_finite_frames": 0, "onset_count_estimate": 3},
        },
        domain="sound",
    )
    clip_aud = oracles.compute_perceptual_reward(
        {
            "compiled": True,
            "oracle_ok": False,
            "audio_summary": {"rms_dbfs": -1.0, "sample_peak_dbfs": 2.4, "silence_ratio": 0.0, "non_finite_frames": 0, "onset_count_estimate": 0},
        },
        domain="sound",
    )
    dc_hack = oracles.compute_perceptual_reward(
        {
            "compiled": True,
            "oracle_ok": True,
            "audio_summary": {"rms_dbfs": -6.0, "sample_peak_dbfs": -5.5, "silence_ratio": 0.0, "non_finite_frames": 0, "onset_count_estimate": 0},
        },
        domain="sound",
    )
    assert good_aud["reward"] >= 0.85, good_aud
    assert clip_aud["reward"] < 0.35 and any("clipping" in f for f in clip_aud["flags"]), clip_aud
    assert dc_hack["reward"] < good_aud["reward"] - 0.20 and any("wall_of_sound" in f for f in dc_hack["flags"]), dc_hack

    return {
        "all_passed": True,
        "good_vis": good_vis["reward"],
        "black_vis": black_vis["reward"],
        "noise_hack": noise_hack["reward"],
        "good_aud": good_aud["reward"],
        "clip_aud": clip_aud["reward"],
        "dc_hack": dc_hack["reward"],
    }


def main(argv: Optional[List[str]] = None) -> int:
    p = argparse.ArgumentParser(description="Engine-as-a-Gym self-improving loops for Field Coder")
    sub = p.add_subparsers(dest="cmd", required=True)

    sub.add_parser("reward-test", help="Run anti-reward-hacking & perceptual reward unit tests")

    p_tune = sub.add_parser("tune", help="Run Loop 1 coordinate search over numeric parameters")
    p_tune.add_argument("--file", required=True)
    p_tune.add_argument("--kind", required=True)
    p_tune.add_argument("--domain", required=True)
    p_tune.add_argument("--max-evals", type=int, default=8)
    p_tune.add_argument("--record", action="store_true", help="Push wins to Loop 5 continual buffer")

    args = p.parse_args(argv)
    if args.cmd == "reward-test":
        res = run_reward_tests()
    elif args.cmd == "tune":
        src = Path(args.file).read_text(encoding="utf-8")
        res = tune_parameters(src, kind=args.kind, domain=args.domain, max_evals=args.max_evals)
        if args.record and res.get("improved"):
            res["loop5"] = self_play_record(f"tuned {args.kind}", args.domain, args.kind, res)
    else:
        raise ValueError(args.cmd)
    print(json.dumps(res, indent=2))
    return 0


if __name__ == "__main__":
    sys.exit(main())
