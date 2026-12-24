#!/usr/bin/env python3
"""Two people each make one right change to the same piece; the changes are joined and both goals measured again.

    INFINITE_BIN=build-linux/Infinite xvfb-run -a python3 pairs.py calibration --jobs 4

One row per pair goes to data/<set>.jsonl. Nothing is judged here: score.py does that. The goals of the joined piece are
measured in one app (lost), and proof.make is asked in another (warned).
"""
import argparse, hashlib, itertools, json, multiprocessing, pathlib, random, sys, time

HERE = pathlib.Path(__file__).resolve().parent
ROOT = HERE.parents[3]
sys.path.insert(0, str(ROOT / "docs/research/proof-of-done/scripts"))
from plant import DATA as CORPUS, Piece, SECONDS, at, find_task, finals  # noqa: E402
from session import Refused, Session  # noqa: E402

DATA = HERE.parent / "data"
REQUESTS, PAIRS, OTHER_VALUES = 6, 8, 7


def value(piece, goal):
    try:
        return at(piece.read(goal["method"], **goal["params"]), goal["path"])
    except Refused:
        return None


def holds(v, goal):
    return v is not None and (v > goal["value"] if goal["is"] == "over" else v < goal["value"])


def both(piece, text, goals):
    piece.reset(text)
    return [value(piece, g) for g in goals]


def one_patch(where):
    rng = random.Random("clean-merge 20261224 " + where["path"])
    base = {"patch": where["path"]}
    rows, began = [], time.time()
    try:
        with Session() as app, Session() as other:
            piece = Piece(app, open(ROOT / where["path"], errors="replace").read())
            ends = finals(piece)
            kinds = sorted({k for _, k in ends})
            if not kinds:
                return where["path"], [{**base, "none": "no output that can be seen or heard"}]
            asked = []
            for _ in range(REQUESTS):
                t = find_task(piece, rng.choice(kinds), ends, rng, tries=20)
                if t is None or any((t["node"], t["key"], t["to"], t["goal"]) == (o["node"], o["key"], o["to"], o["goal"]) for o in asked):
                    continue   # nothing reachable, or the very same request again
                t["text"] = piece.make([piece.set(t["node"], t["key"], t["to"])])
                v = both(piece, t["text"], [t["goal"]])[0]
                if holds(v, t["goal"]) and not holds(both(piece, piece.text, [t["goal"]])[0], t["goal"]):
                    asked.append(t)
            pairs = list(itertools.combinations(asked, 2))
            rng.shuffle(pairs)
            if not pairs:
                return where["path"], [{**base, "none": "fewer than two requests"}]
            for a, b in pairs[:PAIRS]:
                goals = [a["goal"], b["goal"]]
                row = {**base, "a": {k: a[k] for k in ("node", "key", "from", "to", "end", "kind", "goal")},
                       "b": {k: b[k] for k in ("node", "key", "from", "to", "end", "kind", "goal")}}
                rows.append(row)
                joined = piece.read("tree.merge", base=piece.text, mine=a["text"], theirs=b["text"])
                row["clean"] = joined["clean"]
                row["same_node"] = a["node"] == b["node"]
                row["shared_output"] = bool({n for n, _ in ends} & piece.down(a["node"]) & piece.down(b["node"]))
                if not joined["clean"]:
                    row["conflicts"] = [c["where"] for c in joined["conflicts"]]
                    continue
                got = both(piece, joined["patch"], goals)
                again = both(piece, joined["patch"], goals)
                row["measured"], row["again"] = got, again
                row["met"] = [holds(v, g) for v, g in zip(got, goals)]
                row["met_again"] = [holds(v, g) for v, g in zip(again, goals)]
                r = other.call("proof.make", before=piece.text, after=joined["patch"], targets=sorted({a["node"], b["node"]}), goal=goals, seconds=SECONDS)
                row["proof"] = {"verdict": r["verdict"], "codes": sorted({f["code"] for f in r["findings"]}), "took_ms": r["took_ms"]}
                if all(row["met"]):
                    continue
                loser = b if not row["met"][1] else a
                lo, hi = loser["low"], loser["high"]
                row["tried"] = 0
                row["repaired"] = None
                for i in range(1, OTHER_VALUES + 1):
                    v = lo + (hi - lo) * i / (OTHER_VALUES + 1)
                    text = piece.make([piece.set(loser["node"], loser["key"], v)], start=joined["patch"])
                    row["tried"] += 1
                    if text and all(holds(x, g) for x, g in zip(both(piece, text, goals), goals)):
                        row["repaired"] = v
                        break
    except Exception as e:  # a patch that ends the app is a result, not a reason to stop
        rows.append({**base, "error": f"{type(e).__name__}: {e}"[:300]})
    print(f"{where['path']}: {len(rows)} pairs, {time.time() - began:.0f} s", flush=True)
    return where["path"], rows


if __name__ == "__main__":
    ap = argparse.ArgumentParser()
    ap.add_argument("set", choices=["calibration", "held_out"])
    ap.add_argument("--jobs", type=int, default=4)
    ap.add_argument("--only", default="")
    ap.add_argument("--out", default="")
    a = ap.parse_args()
    corpus = [w for w in json.loads((CORPUS / "corpus.json").read_text())[a.set] if a.only in w["path"]]
    for w in corpus:
        assert hashlib.sha256((ROOT / w["path"]).read_bytes()).hexdigest() == w["sha256"], w["path"] + " is not the file that was registered"
    DATA.mkdir(exist_ok=True)
    out = pathlib.Path(a.out or DATA / f"{a.set}.jsonl")
    done = {}
    with multiprocessing.Pool(a.jobs, maxtasksperchild=1) as pool:
        for path, rows in pool.imap_unordered(one_patch, corpus, chunksize=1):
            done[path] = rows
            out.write_text("".join(json.dumps(r, sort_keys=True) + "\n" for w in corpus for r in done.get(w["path"], [])))
    print(out, sum(map(len, done.values())), "rows")
