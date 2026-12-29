#!/usr/bin/env python3
"""python3 score.py practice before [after] -> data/<set>_<tag>_scores.json. Bars are in README 3."""
import json, pathlib, random, sys

DATA = pathlib.Path(__file__).resolve().parents[1] / "data"


STAND_IN = ("assets/examples/bci_percussive_semg.inf", "assets/examples/bci_symphonic_patch.inf")   # README 3.2


def verdict(p):
    if p is None: return "apart"
    if p["left_db"] <= -80: return "same"
    return "alike" if p["band_db_95"] is not None and p["band_db_95"] <= 1 else "apart"


def share(hits):
    rng = random.Random(20261226)
    if not hits: return None
    got = sorted(sum(rng.choices(hits, k=len(hits))) / len(hits) for _ in range(4000))
    return {"value": round(sum(hits) / len(hits), 4), "of": len(hits), "95": [round(got[100], 4), round(got[3899], 4)]}


def rows(name): return {r["patch"]: r for r in map(json.loads, (DATA / f"{name}.jsonl").read_text().splitlines())}


if __name__ == "__main__":
    which, tag = sys.argv[1:3]
    all_, out = rows(f"{which}_{tag}"), {"set": which, "tag": tag}
    silent = [p for p, r in all_.items() if max(r["peak"].get("export", 0), r["peak"].get("first", 0)) < 1e-4]
    slow = [p for p, r in all_.items() if r["frames_a_second"].get("first", 0) < 5]      # README 3.1
    r = {p: x for p, x in all_.items() if p not in silent and p not in slow and p not in STAND_IN}
    v = {p: {k: verdict(x["pairs"].get(k)) for k in ("repeat", "again", "slow", "small", "export/first", "export/again")} for p, x in r.items()}
    out["pieces"], out["silent"], out["under 5 frames a second"], out["left out, stand-in for a live input"], out["errors"] = len(r), silent, slow, [p for p in STAND_IN if p in all_], {p: x["error"] for p, x in r.items() if x["error"]}
    out["verdicts"] = {k: {w: sum(x[k] == w for x in v.values()) for w in ("same", "alike", "apart")} for k in next(iter(v.values()))}
    out["H1 export apart from what was last heard"] = share([x["export/again"] == "apart" for x in v.values()])
    out["H2 of those, export alike the first play"] = share([x["export/first"] != "apart" for x in v.values() if x["export/again"] == "apart"])
    out["H3 heard differently on another machine"] = share([x["slow"] == "apart" or x["small"] == "apart" for x in v.values() if x["repeat"] != "apart"])
    out["H4 export the same as or alike what was last heard"] = share([x["export/again"] != "apart" for x in v.values()])
    if len(sys.argv) > 3 and not sys.argv[3].startswith("--"):
        was = rows(f"{which}_{sys.argv[3]}")
        out["H5 export has the same samples as " + sys.argv[3]] = share([was[p].get("export") == x.get("export") for p, x in r.items() if p in was])
    out["not the same"] = {p: {k: [w, *(r[p]["pairs"].get(k) or {}).values()] for k, w in x.items() if w != "same"} for p, x in v.items() if any(w != "same" for w in x.values())}
    (DATA / f"{which}_{tag}_scores.json").write_text(json.dumps(out, indent=1) + "\n")
    print(json.dumps({k: w for k, w in out.items() if k != "not the same" or "--why" in sys.argv}, indent=1))
