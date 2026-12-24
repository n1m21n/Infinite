#!/usr/bin/env python3
"""Which community patches this machine can measure at all (README 5.3): the time of one proof of an edit that changes nothing
anyone can see, a loose LFO. It reads the clock only, never the verdict. Writes data/cost_user.json.

    INFINITE_BIN=build-linux/Infinite LP_NUM_THREADS=1 xvfb-run -a python3 cost.py --jobs 4
"""
import argparse, json, multiprocessing, signal, time

from plant import DATA, ROOT, SECONDS
from session import Session

LIMIT = 30     # seconds one proof may take


def late(*_):
    raise TimeoutError


def one(path):
    signal.signal(signal.SIGALRM, late)
    app, took, why = Session(), None, ""
    try:
        signal.alarm(4 * LIMIT)          # loading and adding the loose node are not the proof
        app.call("load_patch_text", text=open(ROOT / path, errors="replace").read())
        before = app.call("patch_text")["text"]
        app.call("add", type="LFO", id="spare")
        after = app.call("patch_text")["text"]
        signal.alarm(LIMIT)
        began = time.time()
        app.call("proof.make", before=before, after=after, seconds=SECONDS)
        took = round(time.time() - began, 2)
    except TimeoutError:
        why = f"over {LIMIT} s"
    except Exception as e:
        why = f"{type(e).__name__}: {e}"[:200]
    finally:
        signal.alarm(0)
        app.proc.kill()
        app.proc.wait()
    return {"path": path, "proof_s": took, "measured": took is not None, "why": why}


if __name__ == "__main__":
    ap = argparse.ArgumentParser()
    ap.add_argument("--jobs", type=int, default=4)
    a = ap.parse_args()
    paths = [w["path"] for w in json.loads((DATA / "corpus.json").read_text())["held_out"] if "/community/" in w["path"]]
    with multiprocessing.Pool(a.jobs, maxtasksperchild=1) as pool:
        rows = pool.map(one, paths, chunksize=1)
    (DATA / "cost_user.json").write_text(json.dumps({"limit_s": LIMIT, "jobs": a.jobs, "patches": rows}, indent=1) + "\n")
    for r in rows:
        print(r["path"].split("/")[-1], r["proof_s"] or r["why"])
