#!/usr/bin/env python3
"""Judges the answers of measure.py by the definitions of README 2.

    python3 score.py practice before     -> data/practice_before_scores.json, data/practice_before_lines.jsonl

--why prints the lines that do not agree, shortest first, with one place of the grid each.
"""
import argparse, json, random, re

import lines
from lines import np

PLACES = ["number", "sound", "point", "pixel", "graphics"]


def judge(row):
    out = {"kind": row["kind"], "line": row["line"], "c": row["c"], "not_accepted": [p for p in PLACES if isinstance(row.get(p), dict)]}
    if "from" in row: out["from"] = row["from"]
    here = [p for p in PLACES if p in row and p not in out["not_accepted"]]
    got = {p: row[p] for p in here}
    if "delicate_at" in row:   # README 9
        skip = np.zeros(256, bool)
        skip[row["delicate_at"]] = True
    else:
        skip = lines.delicate(row["line"], row["c"])
    out["delicate"] = int(skip.sum())
    refused = np.array([v == "x" for v in got["number"]]) if "number" in got else np.zeros(256, bool)
    out["refused"] = int(refused.sum())
    vals = {p: np.array([np.nan if v is None or v == "x" else v for v in got[p]], float) for p in here}
    apart = {}
    for i, p in enumerate(here):
        for q in here[i + 1:]:
            bad = ~lines.same(vals[p], vals[q]) & ~skip
            if p == "number": bad &= ~refused
            if bad.any(): apart[f"{p}/{q}"] = bad
    out["apart"] = {k: int(v.sum()) for k, v in apart.items()}
    if apart:
        k = int(np.argmax(np.any(list(apart.values()), axis=0)))
        inside = (lines.A >= 0) & (lines.A <= 1) & (lines.B >= 0) & (lines.B <= 1)
        out["apart_inside_0_1"] = bool(np.any([v & inside for v in apart.values()]))
        out["example"] = {"a": float(lines.A[k]), "b": float(lines.B[k]), **{p: got[p][k] for p in here}}
    out["agrees"] = not apart and not out["not_accepted"]
    return out


def rate(v):
    r, n = random.Random(0), len(v)
    if not n: return None
    b = sorted(sum(r.choices(v, k=n)) / n for _ in range(2000))
    return {"value": round(sum(v) / n, 4), "95": [round(b[50], 4), round(b[1949], 4)], "n": n}


def by_source(rows, key):
    """The interval when whole sources are drawn, not lines: lines of one file resemble each other."""
    of = {}
    for r in rows: of.setdefault(r["from"], []).append(bool(key(r)))
    r, groups = random.Random(0), list(of.values())
    b = []
    for _ in range(2000):
        pick = r.choices(groups, k=len(groups)); b.append(sum(map(sum, pick)) / sum(map(len, pick)))
    b.sort()
    return {"95 by source": [round(b[50], 4), round(b[1949], 4)], "sources": len(groups)}


if __name__ == "__main__":
    ap = argparse.ArgumentParser()
    ap.add_argument("set"); ap.add_argument("tag"); ap.add_argument("--why", type=int, default=0)
    a = ap.parse_args()
    rows = [judge(json.loads(l)) for l in open(lines.DATA / f"{a.set}_{a.tag}.jsonl")]
    out = {"set": a.set, "tag": a.tag}
    here = json.loads(open(lines.DATA / f"{a.set}_{a.tag}.jsonl").readline())
    for kind in ("random", "written", "music", "picture", "sound", "vector", "noise", "others"):
        k = [r for r in rows if r["kind"] == kind or kind == "others" and "from" in r]
        if not k: continue
        out[kind] = {"agrees": rate([r["agrees"] for r in k]), "accepted everywhere": rate([not r["not_accepted"] for r in k]),
                     "same numbers wherever it is accepted": rate([not r["apart"] for r in k]),
                     "numbers differ inside 0..1": rate([r.get("apart_inside_0_1", False) for r in k]),
                     "not accepted in": {p: sum(p in r["not_accepted"] for r in k) for p in PLACES if p in here},
                     "apart": {q: sum(q in r["apart"] for r in k) for q in sorted({q for r in k for q in r["apart"]})},
                     "delicate share of the grid": round(sum(r["delicate"] for r in k) / 256 / len(k), 4)}
        if "from" in k[0]: out[kind]["agrees"].update(by_source(k, lambda r: r["agrees"]))
    (lines.DATA / f"{a.set}_{a.tag}_scores.json").write_text(json.dumps(out, indent=1) + "\n")
    with open(lines.DATA / f"{a.set}_{a.tag}_lines.jsonl", "w") as f:
        for r in rows: f.write(json.dumps(r) + "\n")
    print(json.dumps(out, indent=1))
    for r in sorted((r for r in rows if r["apart"]), key=lambda r: len(r["line"]))[:a.why]:
        print(r["line"], r["c"], r["example"], r["apart"])
