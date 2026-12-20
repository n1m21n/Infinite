#!/usr/bin/env python3
"""Verify `teacher_raw_v6.jsonl` locally for $0.00 in REAL native headless Infinite.app!

Produces:
  - `teacher_traces_v6.jsonl` (100% REAL Infinite.app-verified complex creations with `<think>`)
  - `teacher_dpo_v6.jsonl` (REAL verified pass-vs-fail hard contrastive pairs)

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


def clean_code(raw: str) -> str:
    body = raw.split("</think>", 1)[1].strip() if "</think>" in raw else raw.strip()
    m = re.search(r"```[a-zA-Z0-9_-]*\n(.*?)```", body, flags=re.DOTALL)
    return m.group(1).strip() if m else body


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--raw", type=Path, required=True)
    ap.add_argument("--out-traces", type=Path, default=REPO_ROOT / "build" / "field-coder" / "v6" / "teacher_traces_v6.jsonl")
    ap.add_argument("--out-dpo", type=Path, default=REPO_ROOT / "build" / "field-coder" / "v6" / "teacher_dpo_v6.jsonl")
    ap.add_argument("--bin", default=oracles.DEFAULT_BIN)
    args = ap.parse_args()

    if not Path(args.bin).exists():
        raise FileNotFoundError(f"Infinite binary not found: {args.bin}")
    print(f"Verifying with real Infinite.app: {args.bin}", flush=True)

    rows = [json.loads(l) for l in args.raw.read_text(encoding="utf-8").splitlines() if l.strip()]
    kept = 0
    dpo = 0
    by_kind_ok: Counter[str] = Counter()
    by_kind_tot: Counter[str] = Counter()
    fail_reasons: Counter[str] = Counter()

    args.out_traces.parent.mkdir(parents=True, exist_ok=True)
    with open(args.out_traces, "w", encoding="utf-8") as ft, open(args.out_dpo, "w", encoding="utf-8") as fd:
        for i, r in enumerate(rows, 1):
            kind = r["kind"]
            domain = r["domain"]
            mode = r.get("mode", "think")
            checks = r.get("checks") or {}
            by_kind_tot[kind] += 1
            wins, fails = [], []
            for raw_cand in r.get("candidates", []):
                code = clean_code(raw_cand)
                if not code:
                    fails.append((raw_cand, code, "empty"))
                    continue
                try:
                    sc = engine.verify_artifact(
                        code, kind,
                        want_render=bool(checks.get("non_black")),
                        want_audio=bool(checks.get("audible")),
                        predicates=None,  # compile + render + audio health checks (no_clip/audible/non_black)
                        start_patch=r.get("start_patch"),
                        bin_path=args.bin,
                    )
                    ok = bool(sc.get("ok"))
                    err = (sc.get("errors") or [{}])[0].get("message", "")[:100]
                except Exception as e:
                    ok, err = False, str(e)[:100]
                if ok:
                    wins.append((raw_cand, code))
                else:
                    fails.append((raw_cand, code, err))
                    fail_reasons[err[:45]] += 1
            if wins:
                best_raw, best_code = wins[0]
                asst_out = best_raw if (mode == "think" and "</think>" in best_raw) else best_code
                ft.write(json.dumps({
                    "domain": domain, "kind": kind, "mode": mode,
                    "source": r.get("source", "teacher_verified"),
                    "raw_prompt": r.get("raw_prompt", ""),
                    "verified_by": "infinite_macos_app",
                    "messages": [r["messages"][0], r["messages"][1], {"role": "assistant", "content": asst_out}],
                }, ensure_ascii=False) + "\n")
                kept += 1
                by_kind_ok[kind] += 1
                if fails:
                    fd.write(json.dumps({
                        "prompt": r["messages"][1]["content"],
                        "chosen": best_code,
                        "rejected": fails[0][1],
                        "kind": kind, "domain": domain,
                        "fail_reason": fails[0][2],
                        "source": "teacher_pass_vs_fail",
                    }, ensure_ascii=False) + "\n")
                    dpo += 1
            if i % 25 == 0 or i == len(rows):
                ft.flush(); fd.flush()
                print(f"[{i}/{len(rows)}] verified_kept={kept} dpo_pairs={dpo}", flush=True)

    print(f"\nDONE: kept={kept}/{len(rows)} ({100*kept/max(1,len(rows)):.1f}%), dpo_pairs={dpo}")
    print("Per-kind pass:", {k: f"{by_kind_ok[k]}/{by_kind_tot[k]}" for k in sorted(by_kind_tot)})
    print("Top fail reasons:", fail_reasons.most_common(8))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
