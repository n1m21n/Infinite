#!/usr/bin/env python3
"""Compares every run with the reference: python3 score.py calibration before. Writes data/<set>_<tag>_scores.json."""
import json, pathlib, random, sys

DATA = pathlib.Path(__file__).resolve().parents[1] / "data"
DB, COLOUR, SIZE, SILENT = 0.5, 3.0 / 255.0, 1e-3, -70.0   # checked against ApiProof.cpp by slack()


def slack():
    import re
    src = (DATA.parents[3] / "src/app/graph/ApiProof.cpp").read_text()
    got = tuple(eval(re.search(rf"{k} = ([-\d./e ]+)[,;]", src).group(1)) for k in ("kDbSlack", "kColourSlack", "kSizeSlack", "kSilentDb"))
    assert got == (DB, COLOUR, SIZE, SILENT), f"the tolerances in ApiProof.cpp are {got}"


def far(a, b, at=""):
    """Paths of the numbers that proof.check would not accept."""
    leaf = at.rsplit("/", 1)[-1]
    if leaf == "mark":
        return []
    if isinstance(a, dict) and isinstance(b, dict) and a.keys() == b.keys():
        return [x for k in a for x in far(a[k], b[k], f"{at}/{k}")]
    if isinstance(a, list) and isinstance(b, list) and len(a) == len(b):
        return [x for i, (p, q) in enumerate(zip(a, b)) for x in far(p, q, f"{at}/{i}")]
    if leaf == "colours" and isinstance(a, str) and isinstance(b, str) and len(a) == len(b):
        p, q = bytes.fromhex(a), bytes.fromhex(b)
        return [at] if sum(abs(x - y) for x, y in zip(p, q)) / 255 / max(1, len(p)) > COLOUR else []
    if isinstance(a, (int, float)) and isinstance(b, (int, float)):
        loud = "_db" in at
        ok = DB if loud else COLOUR if leaf in ("mean", "spread") else SIZE * max(1.0, abs(a)) if "/box" in at else 0.0
        return [] if abs(a - b) <= ok or (loud and a < SILENT and b < SILENT) else [at]
    return [] if a == b else [at]


def verdict(ref, run):
    """same, close, different or error, and the outputs that are not the same."""
    if "measured" not in run:
        return "error", []
    a, b = ref["measured"], run["measured"]
    if a == b:
        return "same", []
    return ("different" if far(a, b) else "close"), sorted(f"{n}/{k}" for n in a.keys() | b.keys() for k in a.get(n, {}).keys() | b.get(n, {}).keys()
                                                           if a.get(n, {}).get(k) != b.get(n, {}).get(k))


def interval(hits, rng, times=2000):
    if not hits:
        return None
    got = sorted(sum(rng.choices(hits, k=len(hits))) / len(hits) for _ in range(times))
    return [round(got[int(0.025 * times)], 4), round(got[int(0.975 * times) - 1], 4)]


if __name__ == "__main__":
    slack()
    name, rng = "_".join(sys.argv[1:3]), random.Random(20261224)
    runs = {}
    for line in (DATA / f"{name}.jsonl").read_text().splitlines():
        r = json.loads(line)
        runs.setdefault(r["patch"], {})[r["condition"]] = r
    out, patches, dropped = {"set": sys.argv[1], "tag": sys.argv[2]}, {}, []
    for p, r in sorted(runs.items()):
        if "measured" not in r["reference"]:
            dropped.append({"patch": p, "error": r["reference"].get("error", "over 5 minutes"), "every condition": all("measured" not in x for x in r.values())})
            continue
        if not r["reference"]["measured"]:
            dropped.append({"patch": p, "error": "no output to measure"})
            continue
        patches[p] = {c: verdict(r["reference"], x) for c, x in r.items() if c != "reference" and "over" not in x}   # README 3.1: stopped = not measured
        patches[p]["twice in one process"] = ("different" if r["reference"]["unsteady"] else "same", [])
    out["patches"], out["dropped"] = len(patches), dropped
    out["conditions"] = {}
    for c in ("again", "used", "busy", "other path", "twice in one process"):
        v = [p[c][0] for p in patches.values() if c in p]
        out["conditions"][c] = {k: v.count(k) for k in ("same", "close", "different", "error")}
        out["conditions"][c]["same_share"] = round(v.count("same") / max(1, len(v)), 4)
        out["conditions"][c]["same_95"] = interval([x == "same" for x in v], rng)
    out["stopped"] = {c: sum("over" in r.get(c, {}) for p, r in runs.items() if p in patches) for c in ("again", "used", "busy", "other path")}
    near = [p["other path"][0] in ("same", "close") for p in patches.values() if "other path" in p]
    out["other_path_same_or_close"] = [round(sum(near) / max(1, len(near)), 4), interval(near, rng)]
    full = [p for p in patches.values() if all(c in p for c in ("again", "used", "busy"))]
    passed = [p for p in full if p["again"][0] == "same"]
    missed = [p["used"][0] != "same" or p["busy"][0] != "same" for p in passed]
    out["missed_by_the_usual_test"] = {"passed": len(passed), "missed": sum(missed), "share": round(sum(missed) / max(1, len(missed)), 4), "share_95": interval(missed, rng)}
    every = [all(p[c][0] == "same" for c in ("again", "used", "busy")) for p in full]
    out["same_in_all_three"] = [round(sum(every) / max(1, len(every)), 4), interval(every, rng)]
    out["not_same"] = {p: {c: [v, w[:8]] for c, (v, w) in r.items() if v != "same"} for p, r in patches.items() if any(v != "same" for v, _ in r.values())}
    (DATA / f"{name}_scores.json").write_text(json.dumps(out, indent=1) + "\n")
    print(json.dumps(out, indent=1))
