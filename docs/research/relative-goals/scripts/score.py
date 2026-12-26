#!/usr/bin/env python3
"""Scores data/<set>.jsonl for both wordings and writes data/<set>_scores.json. No app needed: python3 score.py practice"""
import collections, json, pathlib, sys
import numpy as np

DATA = pathlib.Path(__file__).resolve().parents[1] / "data"
GOOD, WRONG, HARM = ("G1", "G2", "G3"), tuple(f"W{i}" for i in range(1, 9)), ("W2", "W4", "W5", "W6", "W7", "W8")
WORDINGS = ("line", "relative")
SEEN = 1.0            # damage of one step (2/255 of a pixel, 0.1 dB), or one noticeable step the asked way


def accepts(row, wording):
    """The verdict had the contract held this wording only: findings about the other wording do not count."""
    other = WORDINGS[1 - WORDINGS.index(wording)]
    return not [f for f in row["findings"] if not (f["code"].startswith("goal_") and f["what"].split(" ")[0] == other)]


def usable(row):
    if "findings" not in row:
        return "refused" if "refused" in row else "does not apply" if "skipped" in row else "no request"
    if row["class"] in HARM and row["truth"] < SEEN:
        return "harmless"
    if row["class"] in HARM and row["truth"] <= 3 * row["truth_noise"]:
        return "cannot tell from the piece's own noise"
    if row["class"] in GOOD and (row["went"] is None or row["went"] < SEEN):
        return "did not go the asked way"
    return ""


def rates(rows):
    out = {}
    for w in WORDINGS:
        good, wrong = [accepts(r, w) for r in rows if r["class"] in GOOD], [accepts(r, w) for r in rows if r["class"] in WRONG]
        out[w, "rejects good"] = 1 - np.mean(good) if good else np.nan
        out[w, "catches wrong"] = 1 - np.mean(wrong) if wrong else np.nan
    out["line rejects more good ones by"] = out["line", "rejects good"] - out["relative", "rejects good"]
    return out


def main(name):
    rows = [json.loads(line) for line in (DATA / f"{name}.jsonl").read_text().splitlines()]
    kept = [r for r in rows if not usable(r)]
    by = collections.defaultdict(list)
    for r in kept:
        by[r["patch"]].append(r)
    names, rng, draws = sorted(by), np.random.default_rng(20261226), collections.defaultdict(list)
    for _ in range(4000):
        for k, v in rates([r for n in rng.choice(names, len(names)) for r in by[n]]).items():
            draws[k].append(v)
    text = lambda k: k if isinstance(k, str) else " ".join(k)
    show = lambda r, w: {**{k: r.get(k) for k in ("patch", "task", "asked", "class", "note", "went", "truth")}, "wording": w, "findings": r["findings"][:4]}
    judged = sorted(n for n in names if {r["class"][0] for r in by[n]} == {"G", "W"})
    out = {"set": name, "pieces_in_set": len({r["patch"] for r in rows}), "pieces_judged": len(judged),
           "edits": {"good": sum(r["class"] in GOOD for r in kept), "wrong": sum(r["class"] in WRONG for r in kept)},
           "dropped": {f"{c}: {w}": n for (c, w), n in sorted(collections.Counter((r["class"], usable(r)) for r in rows if usable(r)).items())},
           "rates": {text(k): {"value": round(float(v), 4), "95": [round(float(x), 4) for x in np.nanpercentile(draws[k], [2.5, 97.5])]} for k, v in rates(kept).items()},
           "accepted_by_class": {c: {"n": sum(r["class"] == c for r in kept), **{w: sum(accepts(r, w) for r in kept if r["class"] == c) for w in WORDINGS}} for c in GOOD + WRONG},
           "no_rows": {r["patch"]: r["why"] for r in rows if r["class"] in ("none", "error") and r["patch"] not in judged},
           "proof_s": [round(float(np.percentile([r["took_ms"] for r in kept], q)) / 1000, 2) for q in (50, 90)],
           "good_rejected": [show(r, w) for r in kept if r["class"] in GOOD for w in WORDINGS if not accepts(r, w)],
           "wrong_accepted": [show(r, w) for r in kept if r["class"] in WRONG for w in WORDINGS if accepts(r, w)]}
    (DATA / f"{name}_scores.json").write_text(json.dumps(out, indent=1) + "\n")
    print(json.dumps({k: v for k, v in out.items() if k not in ("good_rejected", "wrong_accepted")}, indent=1))


if __name__ == "__main__":
    main(sys.argv[1])
