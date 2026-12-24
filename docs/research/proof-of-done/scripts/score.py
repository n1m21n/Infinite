#!/usr/bin/env python3
"""Scores the policies on data/<set>.jsonl and writes data/<set>_scores.json. No app needed.

    python3 score.py calibration
"""
import collections, json, pathlib, sys
import numpy as np

DATA = pathlib.Path(__file__).resolve().parents[1] / "data"
GOOD, WRONG, APART = ("G1", "G2", "G3"), tuple(f"W{i}" for i in range(1, 9)), ("A1", "A2")
PLANTED = ("W2", "W4", "W5", "W6", "W7", "W8", "A1", "A2")
SEEN = 1.0            # truth: damage of one step (2/255 of a pixel, 0.1 dB) or more
KIND = {"picture": ("picture", "shape"), "sound": ("sound",)}


def accepts(row):
    """Which policies call this edit done."""
    goal = all(g["after"] for g in row["goal"])
    clean = not row["outside"]
    proof = row["verdict"] == "done"
    own = [f for f in row["findings"] if f.get("kind") is None or f["kind"] in KIND[row["task"]] + ("control",)]
    return {"P0": True, "P1": goal, "P2": goal and clean, "P3": proof, "P4": goal and clean and proof, "P3_one_kind": not own}


def usable(row):
    if "receipt" not in row:
        return "not applicable" if "skipped" in row else "refused" if "refused" in row else "no task"
    if row["class"] in PLANTED and row["truth"] < SEEN:
        return "harmless"
    if row["class"] in PLANTED and row["truth"] <= 3 * row["truth_noise"]:
        return "cannot tell from the piece's own noise"
    return ""


def rates(rows):
    out = {}
    for p in ("P0", "P1", "P2", "P3", "P4", "P3_one_kind"):
        good = [accepts(r)[p] for r in rows if r["class"] in GOOD]
        wrong = [not accepts(r)[p] for r in rows if r["class"] in WRONG]
        out[p] = (np.mean(wrong) if wrong else np.nan, 1 - np.mean(good) if good else np.nan)
    return out


def main(name):
    rows = [json.loads(line) for line in (DATA / f"{name}.jsonl").read_text().splitlines()]
    dropped = collections.Counter((r["class"], usable(r)) for r in rows if usable(r))
    kept = [r for r in rows if not usable(r)]
    judged = [r for r in kept if r["class"] in GOOD + WRONG]
    by_patch = collections.defaultdict(list)
    for r in judged:
        by_patch[r["patch"]].append(r)
    names, rng = sorted(by_patch), np.random.default_rng(20261224)
    here = rates(judged)
    draws = collections.defaultdict(list)
    for _ in range(4000):
        got = rates([r for n in rng.choice(names, len(names)) for r in by_patch[n]])
        for p, (c, f) in got.items():
            draws[p, "catch"].append(c), draws[p, "false_reject"].append(f), draws[p, "balanced"].append((c + 1 - f) / 2)
        for q in ("P1", "P2"):
            draws["P3 over " + q, "balanced"].append((got["P3"][0] - got["P3"][1] - got[q][0] + got[q][1]) / 2)
        draws["all kinds over one", "catch"].append(got["P3"][0] - got["P3_one_kind"][0])
    span = lambda k: [round(float(v), 4) for v in np.nanpercentile(draws[k], [2.5, 97.5])]
    r4 = lambda v: round(float(v), 4)
    out = {"set": name, "patches": len(names), "patches_in_set": len({r["patch"] for r in rows}),
           "edits": {"good": sum(r["class"] in GOOD for r in judged), "wrong": sum(r["class"] in WRONG for r in judged)},
           "dropped": {f"{c}: {w}": n for (c, w), n in sorted(dropped.items())},
           "policies": {p: {"catch": r4(c), "catch_95": span((p, "catch")), "false_reject": r4(f), "false_reject_95": span((p, "false_reject")),
                            "balanced": r4((c + 1 - f) / 2), "balanced_95": span((p, "balanced"))} for p, (c, f) in here.items()},
           "P3_over_P1_balanced": span(("P3 over P1", "balanced")), "P3_over_P2_balanced": span(("P3 over P2", "balanced")),
           "all_kinds_over_one_catch": span(("all kinds over one", "catch")),
           "accepted_by_class": {c: {"n": sum(r["class"] == c for r in kept), **{p: sum(accepts(r)[p] for r in kept if r["class"] == c) for p in here}}
                                 for c in GOOD + WRONG + APART if any(r["class"] == c for r in kept)},
           **{f"{name}_{part}": r4(np.percentile([r["took_ms"] for r in kept if r["reused_before"] == again], q) / 1000)
              for name, again in (("first_proof_s", False), ("next_try_s", True)) for part, q in (("median", 50), ("90", 90))},
           "bytes_median": int(np.median([r["bytes"] for r in kept])), "bytes_90": int(np.percentile([r["bytes"] for r in kept], 90)),
           "misses": [{k: r.get(k) for k in ("patch", "task", "class", "note", "truth")} for r in judged if r["class"] in WRONG and r["verdict"] == "done"],
           "false_rejects": [{**{k: r.get(k) for k in ("patch", "task", "class", "note")}, "findings": r["findings"][:4]} for r in judged if r["class"] in GOOD and r["verdict"] != "done"]}
    (DATA / f"{name}_scores.json").write_text(json.dumps(out, indent=1) + "\n")
    print(json.dumps({k: v for k, v in out.items() if k not in ("misses", "false_rejects")}, indent=1))


if __name__ == "__main__":
    main(sys.argv[1])
