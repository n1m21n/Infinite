#!/usr/bin/env python3
"""Is a lost pair lost because of the join, or because the piece is not the same twice? Added after the held-out score.

    INFINITE_BIN=build-linux/Infinite xvfb-run -a python3 repeat.py held_out --jobs 4

Every pair that lost a goal it could have kept is opened again in OPENINGS new apps. Each time both goals are read on the
untouched piece, on each change alone and on the joined piece. Rule, written before the first run:
  real    each change alone meets its goal in at least 5 of 6 openings, and one goal fails in the joined piece in at least 5 of 6
  unsteady   anything else: one of the two did not reliably work alone, or the joined piece does not reliably fail
"""
import argparse, json, multiprocessing, sys

from score import impossible  # first: pairs.py puts another study's score.py in front
from pairs import DATA, ROOT, Piece, Session, both, holds

OPENINGS, MOST = 6, 5


def one(job):
    r, _ = job
    a, b = r["a"], r["b"]
    goals = [a["goal"], b["goal"]]
    with Session() as app:
        piece = Piece(app, open(ROOT / r["patch"], errors="replace").read())
        texts = {"base": piece.text}
        for name, t in (("a", a), ("b", b)):
            texts[name] = piece.make([piece.set(t["node"], t["key"], t["to"])])
        texts["joined"] = piece.read("tree.merge", base=piece.text, mine=texts["a"], theirs=texts["b"])["patch"]
        values = {k: both(piece, t, goals) for k, t in texts.items()}
    return {k: {"values": v, "met": [holds(x, g) for x, g in zip(v, goals)]} for k, v in values.items()}


if __name__ == "__main__":
    ap = argparse.ArgumentParser()
    ap.add_argument("set", choices=["calibration", "held_out"])
    ap.add_argument("--jobs", type=int, default=4)
    a = ap.parse_args()
    rows = [json.loads(line) for line in (DATA / f"{a.set}.jsonl").read_text().splitlines()]
    rows = [r for r in rows if r.get("clean") and not all(r["met"]) and not impossible(r)]
    with multiprocessing.Pool(a.jobs, maxtasksperchild=1) as pool:
        got = pool.map(one, [(r, i) for r in rows for i in range(OPENINGS)], chunksize=1)
    out = []
    for n, r in enumerate(rows):
        mine = got[n * OPENINGS:(n + 1) * OPENINGS]
        count = {k: [sum(o[k]["met"][g] for o in mine) for g in (0, 1)] for k in ("base", "a", "b", "joined")}
        alone = count["a"][0] >= MOST and count["b"][1] >= MOST
        out.append({"patch": r["patch"], "a": f"{r['a']['node']}.{r['a']['key']}", "b": f"{r['b']['node']}.{r['b']['key']}", "goals": [r["a"]["goal"]["name"], r["b"]["goal"]["name"]],
                    "openings": OPENINGS, "met": count, "real": alone and min(count["joined"]) <= OPENINGS - MOST, "values": [{k: v["values"] for k, v in o.items()} for o in mine]})
        print(json.dumps({k: v for k, v in out[-1].items() if k != "values"}), flush=True)
    (DATA / f"{a.set}_repeat.json").write_text(json.dumps(out, indent=1) + "\n")
