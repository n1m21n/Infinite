#!/usr/bin/env python3
"""Checks every patch of a set the new way (only seen frames drawn) and the old way (all frames drawn), twice.

    INFINITE_BIN=build-linux/Infinite xvfb-run -a python3 look.py calibration --jobs 3

One row per patch and way goes to data/<set>.jsonl, with the hash of every output and the time. score.py judges.
The new way runs first over all patches, then the old way, so a slow old run never sits beside only fast new ones of
its own patch. --resume keeps the rows already there. A patch whose first old run did not finish gets no second one.
"""
import argparse, json, multiprocessing, os, pathlib, signal, sys, time

HERE = pathlib.Path(__file__).resolve().parent
ROOT = HERE.parents[3]
sys.path.insert(0, str(ROOT / "docs/research/proof-of-done/scripts"))
from session import Session  # noqa: E402

DATA = HERE.parent / "data"
CORPUS = ROOT / "docs/research/proof-of-done/data/corpus.json"
LIMIT = 60 * 60


class TooSlow(Exception):
    pass


def stop(*_):
    raise TooSlow


def one(job):
    path, way = job
    row = {"patch": path, "way": way}
    signal.signal(signal.SIGALRM, stop)
    app = None
    try:
        app = Session({} if way == "seen" else {"INFINITE_DRAW_UNSEEN": "1"})
        text = (ROOT / path).read_text(errors="replace")
        app.call("load_patch_text", text=text)
        signal.alarm(LIMIT)
        began = time.time()
        r = app.call("proof.make", before=text, after=text, targets=[], goal=[], seconds=2.0)
        row["s"] = round(time.time() - began, 2)
        row["measured"] = r["measured"]["before"]
        row["unsteady"] = [[u["node"], u["kind"]] for u in r["unsteady"]]
    except TooSlow:
        row["over"] = LIMIT
    except Exception as e:
        row["error"] = f"{type(e).__name__}: {e}"[:200]
    finally:
        signal.alarm(0)
        if app is not None:
            app.proc.kill()
    print(path, way, row.get("s", ""), row.get("error", ""), "over" if "over" in row else "", flush=True)
    return row


if __name__ == "__main__":
    ap = argparse.ArgumentParser()
    ap.add_argument("set")
    ap.add_argument("--jobs", type=int, default=3)
    ap.add_argument("--only", default="")
    ap.add_argument("--out")
    ap.add_argument("--resume", action="store_true")
    a = ap.parse_args()
    paths = sorted(p["path"] for p in json.loads(CORPUS.read_text())[a.set] if a.only in p["path"])
    out = pathlib.Path(a.out) if a.out else DATA / f"{a.set}.jsonl"
    have = set()
    if a.resume and out.exists():
        have = {(r["patch"], r["way"]) for r in map(json.loads, out.read_text().splitlines())}
    os.environ.setdefault("LP_NUM_THREADS", "1")
    with open(out, "a" if a.resume else "w") as f, multiprocessing.Pool(a.jobs, maxtasksperchild=1) as pool:
        for ways in (("seen",), ("all",), ("all again",)):
            over = {r["patch"] for r in map(json.loads, out.read_text().splitlines()) if "over" in r and r["way"] == "all"}
            for row in pool.imap_unordered(one, [(p, w) for w in ways for p in paths if (p, w) not in have and p not in over], chunksize=1):
                f.write(json.dumps(row, sort_keys=True) + "\n")
                f.flush()
