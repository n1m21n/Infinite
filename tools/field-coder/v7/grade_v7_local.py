#!/usr/bin/env python3
"""Build exact tagged prompts for bench_v3 (dev+test) + bench_v4, and grade outputs locally in build-dev/Infinite.app.

Usage:
  python3 grade_v7_local.py build-prompts --out build/field-coder/v7/eval_prompts_v7.jsonl
  python3 grade_v7_local.py grade --preds path/to/v7_eval_preds.json --out build/field-coder/v7/bench_report_v7.json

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

REPO_ROOT = Path(__file__).resolve().parents[3]
FC_DIR = REPO_ROOT / "tools" / "field-coder"
if str(FC_DIR) not in sys.path:
    sys.path.insert(0, str(FC_DIR))

import engine  # noqa: E402

BENCH_V3 = REPO_ROOT / "docs" / "research" / "field-coder" / "data" / "bench_v3.json"
BENCH_V4 = REPO_ROOT / "build" / "field-coder" / "v7" / "bench_v4.json"
DEV_BIN = str(REPO_ROOT / "build-dev" / "Infinite.app" / "Contents" / "MacOS" / "Infinite")

VISUAL_KINDS = {"field-pixel", "formula", "sketch", "field-primitive", "field-modifier", "sketch3d"}
AUDIO_KINDS = {"field-synth", "field-effect", "field-notes", "spectral-field"}


def clean_code(raw: str) -> str:
    body = raw.split("</think>", 1)[1].strip() if "</think>" in raw else raw.strip()
    m = re.search(r"```[a-zA-Z0-9_-]*\n(.*?)```", body, flags=re.DOTALL)
    return m.group(1).strip() if m else body


def cmd_build_prompts(args: argparse.Namespace) -> int:
    out_rows: List[Dict[str, Any]] = []
    b3 = json.loads(BENCH_V3.read_text(encoding="utf-8"))
    for t in b3.get("tasks", []):
        kind = str(t.get("kind") or "")
        ctx = {"start_patch": t["start_patch"]} if t.get("start_patch") else None
        msgs = engine.build_messages(kind, str(t["prompt"]), context=ctx)
        out_rows.append({
            "suite": "bench_v3",
            "split": t.get("split", "dev"),
            "id": t["id"],
            "kind": kind,
            "domain": t.get("domain", ""),
            "messages": msgs,
        })
    b4 = json.loads(BENCH_V4.read_text(encoding="utf-8"))
    for t in b4.get("tasks", []):
        kind = str(t["kind"])
        msgs = engine.build_messages(kind, str(t["prompt"]))
        out_rows.append({
            "suite": "bench_v4",
            "split": "v4",
            "id": t["id"],
            "kind": kind,
            "domain": t.get("domain", ""),
            "messages": msgs,
        })
    out_p = Path(args.out)
    out_p.parent.mkdir(parents=True, exist_ok=True)
    with open(out_p, "w", encoding="utf-8") as f:
        for r in out_rows:
            f.write(json.dumps(r, ensure_ascii=False) + "\n")
    print(f"WROTE {len(out_rows)} eval prompts -> {out_p}")
    return 0


def cmd_grade(args: argparse.Namespace) -> int:
    b3 = {t["id"]: t for t in json.loads(BENCH_V3.read_text(encoding="utf-8")).get("tasks", [])}
    b4 = {t["id"]: t for t in json.loads(BENCH_V4.read_text(encoding="utf-8")).get("tasks", [])}
    preds_doc = json.loads(Path(args.preds).read_text(encoding="utf-8"))
    report: Dict[str, Any] = {"bin": args.bin, "arms": {}}

    for arm_name, arm_preds in preds_doc.get("arms", {}).items():
        arm_res: Dict[str, Any] = {}
        for split_name in ("dev", "test", "v4"):
            split_preds = arm_preds.get(split_name) or {}
            if not split_preds:
                continue
            src_map = b4 if split_name == "v4" else b3
            ok_n = comp_n = 0
            by_dom_ok: Counter[str] = Counter()
            by_dom_tot: Counter[str] = Counter()
            items = []
            for tid, raw_out in split_preds.items():
                t = src_map.get(tid)
                if not t:
                    continue
                kind = str(t["kind"])
                dom = str(t.get("domain", ""))
                code = clean_code(str(raw_out))
                if split_name == "v4":
                    want_vis = kind in VISUAL_KINDS
                    want_aud = kind in AUDIO_KINDS
                    pred_d = {"non_black": True, "has_detail": True} if want_vis else ({"audible": True} if want_aud else None)
                else:
                    pred_d = t.get("predicates")
                    want_vis = kind in VISUAL_KINDS or bool(t.get("want_render"))
                    want_aud = kind in AUDIO_KINDS or bool(t.get("want_audio"))
                try:
                    sc = engine.verify_artifact(
                        code, kind,
                        want_render=want_vis,
                        want_audio=want_aud,
                        predicates=pred_d,
                        start_patch=t.get("start_patch"),
                        bin_path=args.bin,
                    )
                except Exception as e:
                    sc = {"ok": False, "compiled": False, "oracle_ok": False, "errors": [{"message": str(e)[:120]}]}
                ok = bool(sc.get("ok"))
                comp = bool(sc.get("compiled"))
                ok_n += int(ok)
                comp_n += int(comp)
                by_dom_ok[dom] += int(ok)
                by_dom_tot[dom] += 1
                items.append({"id": tid, "kind": kind, "domain": dom, "ok": ok, "compiled": comp, "errors": sc.get("errors", [])[:2]})
            n = len(items)
            arm_res[split_name] = {
                "passed": ok_n, "compiled": comp_n, "total": n,
                "pass_pct": round(100.0 * ok_n / max(n, 1), 1),
                "compile_pct": round(100.0 * comp_n / max(n, 1), 1),
                "by_domain": {d: f"{by_dom_ok[d]}/{by_dom_tot[d]}" for d in sorted(by_dom_tot)},
                "items": items,
            }
            print(f"[{arm_name} / {split_name}] pass={ok_n}/{n} ({100*ok_n/max(n,1):.1f}%) comp={comp_n}/{n} ({100*comp_n/max(n,1):.1f}%) {arm_res[split_name]['by_domain']}", flush=True)
        report["arms"][arm_name] = arm_res

    Path(args.out).write_text(json.dumps(report, indent=2), encoding="utf-8")
    print(f"SAVED REPORT -> {args.out}")
    return 0


def main() -> int:
    ap = argparse.ArgumentParser()
    sub = ap.add_subparsers(dest="cmd", required=True)
    bp = sub.add_parser("build-prompts")
    bp.add_argument("--out", default=str(REPO_ROOT / "build" / "field-coder" / "v7" / "eval_prompts_v7.jsonl"))
    bp.set_defaults(func=cmd_build_prompts)
    gr = sub.add_parser("grade")
    gr.add_argument("--preds", required=True)
    gr.add_argument("--out", default=str(REPO_ROOT / "build" / "field-coder" / "v7" / "bench_report_v7.json"))
    gr.add_argument("--bin", default=DEV_BIN)
    gr.set_defaults(func=cmd_grade)
    a = ap.parse_args()
    return int(a.func(a))


if __name__ == "__main__":
    raise SystemExit(main())
