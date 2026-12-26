#!/usr/bin/env python3
"""Plays and exports every piece of a set: INFINITE_BIN=... xvfb-run -a python3 run.py practice before --jobs 2 -> data/<set>_<tag>.jsonl

One row per piece with how far each pair of recordings is apart. The recordings are not kept, only a hash of the export.
"""
import argparse, hashlib, json, multiprocessing, pathlib, tempfile

import takes

DATA = takes.HERE.parent / "data"
SECONDS = 6.0
PAIRS = {"repeat": ("first", "repeat"), "again": ("first", "again"), "slow": ("first", "slow"), "small": ("first", "small"),
         "export/first": ("first", "export"), "export/again": ("again", "export")}


def one(path):
    row, wav = {"patch": path, "frames_a_second": {}, "error": {}}, {}
    text = (takes.ROOT / path).read_text(errors="replace")
    with tempfile.TemporaryDirectory() as t:
        t = pathlib.Path(t)
        def keep(name, do):
            try:
                do()
                wav[name] = takes.read(t / f"{name}.wav")
            except Exception as e:
                row["error"][name] = f"{type(e).__name__}: {e}"[:200]
        def play(names, **how):
            def do():
                for k, r in zip(names, takes.live(text, SECONDS, [t / f"{n}.wav" for n in names], **how)):
                    row["frames_a_second"][k] = r["frames_a_second"]
            return do
        keep("first", play(["first", "again"]))
        if (t / "again.wav").exists(): keep("again", lambda: None)
        keep("repeat", play(["repeat"]))
        keep("slow", play(["slow"], fps=15))
        keep("small", play(["small"], block=128))
        keep("export", lambda: takes.export(takes.ROOT / path, SECONDS, t / "export.wav"))
    if "export" in wav: row["export"] = hashlib.sha256(wav["export"].tobytes()).hexdigest()[:16]
    row["peak"] = {k: round(float(abs(v).max()), 5) for k, v in wav.items()}
    row["pairs"] = {k: takes.apart(wav[a], wav[b]) for k, (a, b) in PAIRS.items() if a in wav and b in wav}
    print(path, row["frames_a_second"], {k: (v["late_ms"], v["left_db"], v["band_db_95"]) for k, v in row["pairs"].items()}, row["error"] or "", flush=True)
    return row


if __name__ == "__main__":
    ap = argparse.ArgumentParser()
    ap.add_argument("set"); ap.add_argument("tag"); ap.add_argument("--jobs", type=int, default=2); ap.add_argument("--only", default="")
    a = ap.parse_args()
    paths = [p["path"] for p in json.loads((DATA / "corpus.json").read_text())[a.set] if a.only in p["path"]]
    with open(DATA / f"{a.set}_{a.tag}.jsonl", "w") as f, multiprocessing.Pool(a.jobs, maxtasksperchild=1) as pool:
        for row in pool.imap(one, paths, chunksize=1):
            f.write(json.dumps(row, sort_keys=True) + "\n"); f.flush()
