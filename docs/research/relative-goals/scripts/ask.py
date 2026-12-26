#!/usr/bin/env python3
"""Plants good and wrong edits in one set and asks proof.make about each, with the request worded both ways in one contract.

    INFINITE_BIN=build-linux/Infinite xvfb-run -a python3 ask.py practice --jobs 3

The planter is the one of docs/research/proof-of-done, reading the piece at rest as an agent would. One row per edit goes to
data/<set>.jsonl; score.py judges. A piece gets BUDGET seconds; the requests it finished in that time count.
"""
import argparse, hashlib, json, multiprocessing, os, pathlib, random, signal, sys, tempfile, time
import numpy as np

HERE = pathlib.Path(__file__).resolve().parent
ROOT = HERE.parents[3]
DATA = HERE.parent / "data"
sys.path.insert(0, str(ROOT / "docs/research/proof-of-done/scripts"))
import plant  # noqa: E402
from plant import Piece, SECONDS, TooSlow, apart, at, finals, find_task, frames, outcome, stop  # noqa: E402
from session import Refused, Session  # noqa: E402

BUDGET = 45 * 60
GOOD, HARM = ("G1", "G2", "G3"), ("W2", "W4", "W5", "W6", "W7", "W8")
SEEN = {"/brightness": 0.005, "/contrast": 0.005, "/rms_db": 1.0}     # a move a person could notice; pitch of the sound: 2 %


def went(piece, goal, was, text):
    """How far the asked number moved the asked way on the playing piece, in noticeable steps: by a reading of our own."""
    now = played(piece, goal, text)
    if now is None or was is None:
        return None
    d = (np.array(now) - np.array(was)) * (1 if goal["is"] == "over" else -1)
    step = SEEN.get(goal["path"]) or 0.02 * max(1.0, float(np.mean(np.abs(was))))
    return round(float(d.mean()) / step, 3)


def played(piece, goal, text):
    if goal["method"] == "measure.picture":
        return frames(piece, text, goal["params"]["node"], goal["path"])
    piece.reset(text)
    v = at(piece.read("measure.audio", seconds=SECONDS, **goal["params"]), goal["path"])
    return None if v is None else [v]


def request(piece, task, ends, rng, base, rows):
    line = {**task["goal"], "name": "line"}
    more = {"name": "relative", "method": line["method"], "params": line["params"], "path": line["path"], "is": "more" if line["is"] == "over" else "less"}
    contract = {"targets": [task["node"]], "goal": [line, more], "seconds": SECONDS}
    was, truth = played(piece, line, piece.text), {}
    for cls, after, note in plant.plant(piece, task, ends, rng):
        if cls.startswith("A"):
            break                      # adversarial edits belong to the first study
        row = {**base, "task": task["kind"], "asked": more["is"] + " " + line["path"][1:], "class": cls, "note": note}
        rows.append(row)
        if after is None:
            row["skipped"] = "does not apply"
            continue
        if cls in GOOD:
            row["went"] = went(piece, line, was, after)
        if cls in HARM or cls == "G1":
            if "before" not in truth:
                truth["before"] = outcome(piece, piece.text, ends)
                truth["noise"] = apart(truth["before"], outcome(piece, piece.text, ends))
            got = outcome(piece, after, ends)
            if cls == "G1":
                truth["reference"] = got
            row["truth"] = round(apart(truth["before" if cls in ("G1", "W2") else "reference"], got), 3)
            row["truth_noise"] = round(truth["noise"], 3)
        try:
            r = piece.read("proof.make", before=piece.text, after=after, **contract)
            row.update(findings=[{k: f[k] for k in ("code", "node", "kind", "what", "hint") if k in f} for f in r["findings"]], took_ms=r["took_ms"],
                       goal=[{s: {k: g[s].get(k) for k in ("pass", "found", "found_at_each_look") if k in g[s]} for s in ("before", "after")} for g in r["goal"]],
                       unsteady=len(r["unsteady"]))
        except Refused as e:
            row["refused"] = str(e)[:300]


def one_patch(where):
    signal.signal(signal.SIGALRM, stop)
    signal.alarm(BUDGET)
    base, done, began = {"patch": where["path"]}, [], time.time()
    rng = random.Random("relative-goals 20261226 " + where["path"])
    try:
        with Session() as app:
            piece = Piece(app, open(ROOT / where["path"], errors="replace").read())
            ends = finals(piece)
            if not ends:
                done.append({**base, "class": "none", "why": "no output that can be seen or heard"})
            for kind in ("picture", "sound") if ends else ():
                task, rows = find_task(piece, kind, ends, rng), []
                if task is None:
                    rows.append({**base, "class": "none", "task": kind, "why": "no control reaches a goal of this kind"})
                else:
                    request(piece, task, ends, rng, base, rows)
                done += rows
    except TooSlow:
        done.append({**base, "class": "none", "why": f"over {BUDGET} s"})
    except Exception as e:             # a piece that ends the app is a result, not a reason to stop
        done.append({**base, "class": "error", "why": f"{type(e).__name__}: {e}"[:300]})
    finally:
        signal.alarm(0)
    print(f"{where['path']}: {len(done)} rows, {time.time() - began:.0f} s", flush=True)
    return done


if __name__ == "__main__":
    ap = argparse.ArgumentParser()
    ap.add_argument("set", choices=["practice", "T", "U"])
    ap.add_argument("--jobs", type=int, default=3)
    ap.add_argument("--only", default="")
    ap.add_argument("--out", default="")
    ap.add_argument("--resume", action="store_true")
    a = ap.parse_args()
    corpus = [w for w in json.loads((DATA / "corpus.json").read_text())[a.set] if a.only in w["path"]]
    for w in corpus:
        assert hashlib.sha256((ROOT / w["path"]).read_bytes()).hexdigest() == w["sha256"], w["path"] + " is not the file that was registered"
    out = pathlib.Path(a.out or DATA / f"{a.set}.jsonl")
    have = {json.loads(line)["patch"] for line in out.read_text().splitlines()} if a.resume and out.exists() else set()
    os.environ.setdefault("LP_NUM_THREADS", "1")
    with open(out, "a" if a.resume else "w") as f, multiprocessing.Pool(a.jobs, maxtasksperchild=1) as pool:
        for rows in pool.imap_unordered(one_patch, [w for w in corpus if w["path"] not in have], chunksize=1):
            f.writelines(json.dumps(r, sort_keys=True) + "\n" for r in rows)
            f.flush()
