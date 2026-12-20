#!/usr/bin/env python3
"""Verify v7 teacher rollouts in REAL headless build/Infinite.app (with native tanh()!).

Critical quality guarantees vs v6:
  1. Strips `[v7_xxx_000]` tags, 1-shot syntax blocks, and raw reference excerpts from saved
     SFT user prompts so the student learns to build rich code from natural producer prompts!
  2. Rejects tiny stub outputs (< min_chars) so v7 breaks out of v6's 287-char ceiling.
  3. Actually runs compile + render (visual/3D) + audio (synth/effect/notes) checks via
     engine.verify_artifact, keeping ONLY real passing creations and real (pass, fail) DPO pairs.
  4. Uses the exact v7 prompt format (engine.build_messages(kind, clean_prompt)).

Infinite, by Naman Soni (n1m21n), https://infinitedevices.org
"""
from __future__ import annotations

import argparse
import json
import re
import sys
from collections import Counter
from pathlib import Path
from typing import Any, Dict, List

THIS_DIR = Path(__file__).resolve().parent
FC_DIR = THIS_DIR.parent
REPO_ROOT = FC_DIR.parents[1]
if str(FC_DIR) not in sys.path:
    sys.path.insert(0, str(FC_DIR))

import engine  # noqa: E402
import oracles  # noqa: E402

VISUAL_KINDS = {"field-pixel", "formula", "sketch", "field-primitive", "field-modifier", "sketch3d", "inf"}
AUDIO_KINDS = {"field-synth", "field-effect", "field-notes", "spectral-field"}


def clean_code(raw: str) -> str:
    body = raw.split("</think>", 1)[1].strip() if "</think>" in raw else raw.strip()
    m = re.search(r"```[a-zA-Z0-9_-]*\n(.*?)```", body, flags=re.DOTALL)
    return m.group(1).strip() if m else body


def clean_user_prompt(s: str) -> str:
    s = re.sub(r"^\[v7_[a-z]+_\d+\]\s*", "", s.strip())
    s = re.sub(r"^Variant #\d+:\s*", "", s.strip())
    return s.strip()


def min_chars_for_kind(kind: str) -> int:
    if kind in ("propose", "field-graph"):
        return 80
    if kind in ("spectral-field",):
        return 120
    return 180


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--raw", type=Path, required=True)
    ap.add_argument("--out-traces", type=Path, default=REPO_ROOT / "build" / "field-coder" / "v7" / "teacher_traces_v7.jsonl")
    ap.add_argument("--out-dpo", type=Path, default=REPO_ROOT / "build" / "field-coder" / "v7" / "teacher_dpo_v7.jsonl")
    ap.add_argument("--bin", default=oracles.DEFAULT_BIN)
    args = ap.parse_args()

    if not Path(args.bin).exists():
        raise FileNotFoundError(f"Infinite binary not found: {args.bin}")
    print(f"[verify_v7] binary={args.bin}", flush=True)

    rows = [json.loads(l) for l in args.raw.read_text(encoding="utf-8").splitlines() if l.strip()]
    kept = dpo = 0
    kept_chars: List[int] = []
    by_ok: Counter[str] = Counter()
    by_tot: Counter[str] = Counter()
    fails_hist: Counter[str] = Counter()

    args.out_traces.parent.mkdir(parents=True, exist_ok=True)
    with open(args.out_traces, "w", encoding="utf-8") as ft, open(args.out_dpo, "w", encoding="utf-8") as fd:
        for i, r in enumerate(rows, 1):
            kind = str(r["kind"])
            think = bool(r.get("think", True))
            clean_p = clean_user_prompt(str(r.get("prompt", "")))
            sft_msgs = engine.build_messages(kind, clean_p)
            by_tot[kind] += 1
            wins, fails = [], []
            min_c = min_chars_for_kind(kind)

            want_vis = kind in VISUAL_KINDS and kind != "inf"
            want_aud = kind in AUDIO_KINDS
            preds = None
            if want_vis:
                preds = {"non_black": True, "has_detail": True}
            elif want_aud:
                preds = {"audible": True}
            for raw_cand in r.get("candidates", []):
                code = clean_code(raw_cand)
                if len(code) < min_c:
                    fails.append((raw_cand, code, f"too_short:{len(code)}<{min_c}"))
                    fails_hist["too_short"] += 1
                    continue
                try:
                    sc = engine.verify_artifact(
                        code, kind,
                        want_render=want_vis,
                        want_audio=want_aud,
                        predicates=preds,
                        start_patch=r.get("start_patch"),
                        bin_path=args.bin,
                    )
                    ok = bool(sc.get("ok"))
                    err = str((sc.get("errors") or [{}])[0].get("message", ""))[:120]
                except Exception as e:
                    ok, err = False, str(e)[:120]
                if ok:
                    wins.append((raw_cand, code))
                else:
                    fails.append((raw_cand, code, err))
                    fails_hist[err[:50]] += 1

            if wins:
                # Prefer richest (longest clean passing) candidate — breaks the 287-char ceiling!
                wins.sort(key=lambda x: len(x[1]), reverse=True)
                best_raw, best_code = wins[0]
                asst_out = best_raw.strip() if (think and "<think>" in best_raw and "</think>" in best_raw) else best_code
                ft.write(json.dumps({
                    "id": r.get("id"),
                    "kind": kind,
                    "source": f"v7_teacher:{r.get('source', 'unknown')}",
                    "think": think,
                    "code_chars": len(best_code),
                    "messages": [sft_msgs[0], sft_msgs[1], {"role": "assistant", "content": asst_out}],
                }, ensure_ascii=False) + "\n")
                kept += 1
                kept_chars.append(len(best_code))
                by_ok[kind] += 1
                if fails:
                    fd.write(json.dumps({
                        "messages": [sft_msgs[0], sft_msgs[1]],
                        "chosen": asst_out,
                        "rejected": fails[0][0].strip() if fails[0][0].strip() else fails[0][1],
                        "kind": kind,
                        "fail_reason": fails[0][2],
                        "source": "v7_teacher_pass_vs_fail",
                    }, ensure_ascii=False) + "\n")
                    dpo += 1
            if i % 25 == 0 or i == len(rows):
                ft.flush()
                fd.flush()
                med = sorted(kept_chars)[len(kept_chars) // 2] if kept_chars else 0
                print(f"[{i}/{len(rows)}] kept={kept} med_chars={med} dpo={dpo}", flush=True)

    kept_chars.sort()
    med = kept_chars[len(kept_chars) // 2] if kept_chars else 0
    p90 = kept_chars[int(0.9 * len(kept_chars))] if kept_chars else 0
    print(f"\nDONE_V7_VERIFY: kept={kept}/{len(rows)} ({100*kept/max(1,len(rows)):.1f}%) med_chars={med} p90_chars={p90} dpo={dpo}")
    print("Per-kind:", {k: f"{by_ok[k]}/{by_tot[k]}" for k in sorted(by_tot)})
    print("Top fails:", fails_hist.most_common(10))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
