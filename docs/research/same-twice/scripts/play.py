#!/usr/bin/env python3
"""Plays every patch of a set from its start under five conditions and keeps the hashes of what came out.

    INFINITE_BIN=build-linux/Infinite xvfb-run -a python3 play.py calibration --jobs 3 --tag before

One row per patch and condition goes to data/<set>_<tag>.jsonl. Nothing is judged here: score.py does that.
"""
import argparse, json, multiprocessing, os, pathlib, signal, subprocess, sys, time

HERE = pathlib.Path(__file__).resolve().parent
ROOT = HERE.parents[3]
sys.path.insert(0, str(ROOT / "docs/research/proof-of-done/scripts"))
from session import Refused, Session  # noqa: E402

DATA = HERE.parent / "data"
CORPUS = DATA / "corpus.json"
LIMIT = 5 * 60          # seconds for one run (README 3.1)
OTHER = {"LP_NATIVE_VECTOR_WIDTH": "128"}
QUIET = ("reference", "again", "used", "other path")
SPINNERS = 8


def text(path):
    return (ROOT / path).read_text(errors="replace")


def played(app, path, seconds):
    t = text(path)
    return app.call("proof.make", before=t, after=t, targets=[], goal=[], seconds=seconds)


class TooSlow(Exception):
    pass


def stop(*_):
    raise TooSlow


def one(job):
    path, condition, first = job
    row, began = {"patch": path, "condition": condition}, time.time()
    signal.signal(signal.SIGALRM, stop)
    app = None
    try:
        app = Session(OTHER if condition == "other path" else None)
        if condition == "used":
            row["first"] = first
            try:
                played(app, first, 0.5)
            except Refused:
                pass   # it was opened, which is what counts
        signal.alarm(LIMIT)
        r = played(app, path, 2.0)
        row["measured"] = r["measured"]["before"]
        row["unsteady"] = [[u["node"], u["kind"]] for u in r["unsteady"]]   # the same process, twice in a row
    except TooSlow:
        row["over"] = LIMIT
    except Exception as e:
        row["error"] = f"{type(e).__name__}: {e}"[:200]
    finally:
        signal.alarm(0)
        if app is not None:
            app.proc.kill()
    row["s"] = round(time.time() - began, 1)
    print(path, condition, row["s"], row.get("error", ""), flush=True)
    return row


if __name__ == "__main__":
    ap = argparse.ArgumentParser()
    ap.add_argument("set")
    ap.add_argument("--jobs", type=int, default=3)
    ap.add_argument("--tag", required=True)
    ap.add_argument("--only")
    ap.add_argument("--out")
    a = ap.parse_args()
    paths = sorted(p["path"] for p in json.loads(CORPUS.read_text())[a.set])
    light = [p for p in paths if "templates/" in p]                      # what another piece leaves behind, not how slow it is
    after = {p: next(q for q in light + light if q > p or p >= light[-1]) for p in paths}
    if a.only:
        paths = [p for p in paths if a.only in p]
    out = pathlib.Path(a.out) if a.out else DATA / f"{a.set}_{a.tag}.jsonl"
    with open(out, "w") as f:
        def run(jobs):
            with multiprocessing.Pool(a.jobs, maxtasksperchild=1) as pool:
                for row in pool.imap_unordered(one, jobs, chunksize=1):
                    f.write(json.dumps(row, sort_keys=True) + "\n")
                    f.flush()
                    if "over" in row and row["condition"] == "reference":
                        over.add(row["patch"])
        over = set()
        run([(p, "reference", after[p]) for p in paths])
        paths = [p for p in paths if p not in over]      # left out whatever the other runs say (README 3.1)
        run([(p, c, after[p]) for p in paths for c in QUIET[1:]])
        busy = [subprocess.Popen([sys.executable, "-c", "while True: pass"]) for _ in range(SPINNERS)]
        try:
            run([(p, "busy", after[p]) for p in paths])
        finally:
            for b in busy:
                b.kill()
