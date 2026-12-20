#!/usr/bin/env python3
"""Grade Colab-generated `v5_bench_v3_generations.json` locally in REAL headless Infinite.app!

Produces an apples-to-apples honest scoreboard (dev 39 + test 81, pass@1, compile%, per-domain breakdown)
matching `docs/plans/field-coder/README.md` (`Haiku 5.5`, `1.5B v3`, `3B v3.1`).

Infinite, by Naman Soni (n1m21n), https://infinitedevices.org
"""
from __future__ import annotations

import argparse
import json
import re
import sys
from pathlib import Path
from typing import Any, Dict, List

THIS_DIR = Path(__file__).resolve().parent
FC_DIR = THIS_DIR.parent
REPO_ROOT = FC_DIR.parents[1]
if str(FC_DIR) not in sys.path:
    sys.path.insert(0, str(FC_DIR))

import engine  # noqa: E402
import oracles  # noqa: E402

BENCH_V3 = REPO_ROOT / "docs" / "research" / "field-coder" / "data" / "bench_v3.json"
DEFAULT_BIN = oracles.DEFAULT_BIN


def _clean_completion(raw: str) -> str:
    txt = raw.strip()
    if "</think>" in txt:
        txt = txt.split("</think>", 1)[1].strip()
    m = re.search(r"```[a-zA-Z0-9_-]*\n(.*?)```", txt, flags=re.DOTALL)
    if m:
        return m.group(1).strip()
    return txt


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--gens", type=Path, required=True)
    ap.add_argument("--out", type=Path, default=None)
    ap.add_argument("--bin", default=DEFAULT_BIN)
    args = ap.parse_args()

    if not Path(args.bin).exists():
        raise FileNotFoundError(f"Infinite binary not found at: {args.bin}")
    print(f"Using Infinite binary: {args.bin}", flush=True)

    gens = json.loads(args.gens.read_text(encoding="utf-8"))
    tasks = json.loads(BENCH_V3.read_text(encoding="utf-8"))["tasks"]
    by_id = {t["id"]: t for t in tasks}

    summary: Dict[str, Any] = {"base_model": gens.get("base_model"), "arms": {}}

    for arm_name, outputs in gens.get("arms", {}).items():
        arm_res: Dict[str, Any] = {"dev": {}, "test": {}}
        for split in ("dev", "test"):
            split_tasks = [t for t in tasks if t["split"] == split and t["id"] in outputs]
            if not split_tasks:
                continue
            passed = 0
            compiled = 0
            dom_tot: Dict[str, int] = {}
            dom_ok: Dict[str, int] = {}
            items: List[Dict[str, Any]] = []
            for t in split_tasks:
                dom = t["domain"]
                dom_tot[dom] = dom_tot.get(dom, 0) + 1
                dom_ok.setdefault(dom, 0)
                cleaned = _clean_completion(outputs[t["id"]])
                try:
                    sc = engine.verify_artifact(
                        cleaned,
                        t["kind"],
                        want_render=bool(t.get("want_render")),
                        want_audio=bool(t.get("want_audio")),
                        predicates=t.get("predicates"),
                        start_patch=t.get("start_patch"),
                        bin_path=args.bin,
                    )
                    ok = bool(sc.get("ok"))
                    comp = bool(sc.get("compiled"))
                    errs = (sc.get("errors") or [])[:2]
                except Exception as e:
                    ok, comp, errs = False, False, [str(e)[:120]]
                if comp:
                    compiled += 1
                if ok:
                    passed += 1
                    dom_ok[dom] += 1
                items.append({"id": t["id"], "domain": dom, "kind": t["kind"], "ok": ok, "compiled": comp, "errors": errs})
            n = len(split_tasks)
            arm_res[split] = {
                "n": n,
                "passed": passed,
                "pass_pct": round(100.0 * passed / n, 1),
                "compiled": compiled,
                "compile_pct": round(100.0 * compiled / n, 1),
                "by_domain": {d: f"{dom_ok[d]}/{dom_tot[d]}" for d in sorted(dom_tot)},
                "items": items,
            }
            print(f"[{arm_name} | {split}] pass@1={passed}/{n} ({100*passed/n:.1f}%) | compiled={compiled}/{n} ({100*compiled/n:.1f}%) | {arm_res[split]['by_domain']}", flush=True)
        summary["arms"][arm_name] = arm_res

    if args.out:
        args.out.parent.mkdir(parents=True, exist_ok=True)
        args.out.write_text(json.dumps(summary, indent=2), encoding="utf-8")
        print(f"Saved report -> {args.out}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
