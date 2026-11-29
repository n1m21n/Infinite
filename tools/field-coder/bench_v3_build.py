"""Check and freeze bench_v3.

1. Every reference must pass its own task's full checks (honest grading path, full frames).
2. Cross-check: references of 2 other same-kind tasks are graded against each task's checks.
   A task whose checks pass a different answer is too loose, and is reported.
3. Split dev 40 / test 80, stratified by area and level, with a fixed seed, and write the JSON.

  python tools/field-coder/bench_v3_build.py            # check + report + write
  python tools/field-coder/bench_v3_build.py --only v3_px_01 v3_px_02
"""
from __future__ import annotations

import argparse
import json
import random
import sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
from typing import Any, Dict, List

TOOL_DIR = Path(__file__).resolve().parent
sys.path.insert(0, str(TOOL_DIR))

from bench_v3_src import SOUND_KINDS, TASKS  # noqa: E402
from engine import verify_artifact  # noqa: E402

REPO = TOOL_DIR.parent.parent
OUT = REPO / "docs" / "research" / "field-coder" / "data" / "bench_v3.json"
REPORT = REPO / "docs" / "research" / "field-coder" / "data" / "bench_v3_check.json"
IMAGE_KEYS = ("non_black", "has_detail", "motion_changes", "hue_range", "brighter_side",
              "center_brighter", "coverage_range", "min_saturation", "max_saturation")
AUDIO_KEYS = ("audible", "min_onsets", "max_onsets", "rms_range", "bpm_range", "loudest_band_range")


def flags(t: Dict[str, Any]) -> Dict[str, bool]:
    p = t["predicates"]
    audio = t["kind"] in SOUND_KINDS or any(k in p for k in AUDIO_KEYS)
    render = t["kind"] not in SOUND_KINDS and any(k in p for k in IMAGE_KEYS)
    return {"want_render": render, "want_audio": audio}


def grade(output: str, t: Dict[str, Any]) -> Dict[str, Any]:
    f = flags(t)
    r = verify_artifact(output, domain=t["kind"], predicates=t["predicates"],
                        start_patch=t.get("start_patch"), **f)
    msgs = [e.get("message", "") for e in r.get("errors", [])][:4]
    raw = r.get("raw") or {}
    au = raw.get("audio_summary") or {}
    rms = au.get("rms_dbfs")
    m = {"rms": round(max(rms) if isinstance(rms, list) and rms else (rms or -999), 1) if au else None,
         "onsets": au.get("onset_count_estimate"), "band": au.get("loudest_band_hz")}
    at = raw.get("image_attrs") or {}
    for k in ("mean_hue", "coverage", "coloured_fraction", "mean_saturation", "luma_top", "luma_bottom",
              "luma_left", "luma_right", "luma_centre", "luma_border"):
        if at.get(k) is not None:
            m[k] = round(float(at[k]), 3)
    return {"ok": bool(r.get("ok")), "compiled": bool(r.get("compiled")), "errors": msgs, "metrics": m}


def cross_for(t: Dict[str, Any], pool: List[Dict[str, Any]], rng: random.Random) -> List[Dict[str, Any]]:
    same = [o for o in pool if o["id"] != t["id"] and o["kind"] == t["kind"]
            and (t["kind"] != "propose" or o.get("start_patch") == t.get("start_patch"))
            and o["reference"].strip() != t["reference"].strip()]
    rng.shuffle(same)
    return same[:2]


def split(tasks: List[Dict[str, Any]], seed: int = 20261127) -> None:
    rng = random.Random(seed)
    strata: Dict[str, List[Dict[str, Any]]] = {}
    for t in tasks:
        strata.setdefault(f"{t['domain']}|{t['level']}", []).append(t)
    for key in sorted(strata):
        group = strata[key]
        rng.shuffle(group)
        n_dev = round(len(group) / 3)
        for i, t in enumerate(group):
            t["split"] = "dev" if i < n_dev else "test"


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--only", nargs="*")
    ap.add_argument("--workers", type=int, default=3)
    ap.add_argument("--no-write", action="store_true")
    args = ap.parse_args()

    tasks = [dict(t) for t in TASKS]
    for t in tasks:
        t.update(flags(t))
    todo = [t for t in tasks if not args.only or t["id"] in args.only]
    rng = random.Random(7)
    jobs = []
    for t in todo:
        jobs.append((t, t, "self"))
        for o in cross_for(t, tasks, rng):
            jobs.append((t, o, "cross"))

    def run(job):
        t, o, mode = job
        return t["id"], o["id"], mode, grade(o["reference"], t)

    with ThreadPoolExecutor(max_workers=args.workers) as ex:
        results = list(ex.map(run, jobs))

    bad_self, loose = [], []
    for tid, oid, mode, r in results:
        if mode == "self" and not r["ok"]:
            bad_self.append({"task": tid, **r})
        if mode == "cross" and r["ok"]:
            loose.append({"task": tid, "passed_by": oid})
    REPORT.write_text(json.dumps({"self_fail": bad_self, "too_loose": loose,
                                  "results": [dict(task=a, answer=b, mode=c, **d) for a, b, c, d in results]},
                                 indent=1), encoding="utf-8")
    print(f"self checks: {sum(1 for r in results if r[2]=='self')} run, {len(bad_self)} reference failures")
    for b in bad_self:
        print("  SELF FAIL", b["task"], "|", "; ".join(b["errors"])[:240])
    n_cross = sum(1 for r in results if r[2] == "cross")
    print(f"cross checks: {n_cross} run, {len(loose)} passed a different answer")
    for l in loose:
        print("  LOOSE", l["task"], "passed by", l["passed_by"])

    if args.only or args.no_write or bad_self:
        return 1 if bad_self else 0
    split(tasks)
    OUT.write_text(json.dumps({"version": "bench_v3", "seed": 20261127, "tasks": tasks}, indent=1), encoding="utf-8")
    n_dev = sum(t["split"] == "dev" for t in tasks)
    print(f"wrote {OUT} ({len(tasks)} tasks, dev {n_dev}, test {len(tasks) - n_dev})")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
