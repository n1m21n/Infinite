#!/usr/bin/env python3
"""Scores data/<set>.jsonl and writes data/<set>_scores.json. No app needed.

    python3 score.py calibration
"""
import collections, json, pathlib, sys
import numpy as np

DATA = pathlib.Path(__file__).resolve().parents[1] / "data"


def told(proof):
    """What a proof complains of, without the numbers in its words; a goal is known by its name."""
    return {(c, what if c.startswith("goal") else node, kind) for c, node, kind, what in proof["findings"]}


def new_in_join(r):
    """The proof of the joined piece has a complaint that the proof of neither change alone has."""
    return bool(told(r["proof"]) - told(r["a"]["proof"]) - told(r["b"]["proof"]))


def join_breaks(r):
    return any(c == "broke" for c, _, _ in told(r["proof"]) - told(r["a"]["proof"]) - told(r["b"]["proof"]))


LEVELS = {"L0": lambda r: not r["clean"], "L1": lambda r: r["same_node"], "L2": lambda r: r["shared_output"], "L3": lambda r: r["proof"]["verdict"] != "done", "L4": new_in_join}


def impossible(r):
    """The same number of the same output, wanted over a line and under one that is not above it."""
    a, b = r["a"]["goal"], r["b"]["goal"]
    if (a["method"], a["params"], a["path"]) != (b["method"], b["params"], b["path"]) or a["is"] == b["is"]:
        return False
    over, under = (a, b) if a["is"] == "over" else (b, a)
    return over["value"] >= under["value"]


def share(hits):
    return float(np.mean(hits)) if len(hits) else float("nan")


def rates(rows):
    lost = [r for r in rows if not all(r["met"])]
    kept = [r for r in rows if all(r["met"])]
    out = {"lost": share([not all(r["met"]) for r in rows]), "lost, possible pairs only": share([not all(r["met"]) for r in rows if not impossible(r)]), "repaired": share([r["repaired"] is not None for r in lost])}
    for name, warns in LEVELS.items():
        out[name + " finds"] = share([warns(r) for r in lost])
        out[name + " false alarm"] = share([warns(r) for r in kept])
        out[name + " warnings that are false"] = share([all(r["met"]) for r in rows if warns(r)])
    return out


def main(name):
    rows = [json.loads(line) for line in (DATA / f"{name}.jsonl").read_text().splitlines()]
    pairs = [r for r in rows if "clean" in r]
    clean = [r for r in pairs if r["clean"] and "proof" in r]
    unsteady = [r for r in clean if r["met"] != r["met_again"]]
    clean = [r for r in clean if r["met"] == r["met_again"]]
    by_patch = collections.defaultdict(list)
    for r in clean:
        by_patch[r["patch"]].append(r)
    names, rng = sorted(by_patch), np.random.default_rng(20261224)
    draws = collections.defaultdict(list)
    for _ in range(4000):
        for k, v in rates([r for n in rng.choice(names, len(names)) for r in by_patch[n]]).items():
            draws[k].append(v)
    lost = [r for r in clean if not all(r["met"])]
    num = lambda v: None if np.isnan(v) else round(float(v), 4)
    out = {"set": name, "patches_in_set": len({r["patch"] for r in rows}), "patches_with_pairs": len(names), "pairs": len(pairs),
           "conflicts": sum(not r["clean"] for r in pairs), "clean": len(clean), "lost": len(lost), "impossible": sum(map(impossible, clean)), "both_goals_met_but_the_join_breaks_an_output": sum(all(r["met"]) and join_breaks(r) for r in clean), "patches_with_a_loss": len({r["patch"] for r in lost}),
           "dropped_measured_twice_differently": len(unsteady), "errors": [r for r in rows if "error" in r],
           "no_pairs": dict(collections.Counter(r["none"] for r in rows if "none" in r)),
           "rates": {k: {"value": num(v), "95": [num(x) for x in np.nanpercentile(draws[k], [2.5, 97.5])] if not np.all(np.isnan(draws[k])) else None}
                     for k, v in rates(clean).items()},
           "lost_by_kinds": dict(collections.Counter("+".join(sorted((r["a"]["kind"], r["b"]["kind"]))) for r in lost)),
           "clean_by_kinds": dict(collections.Counter("+".join(sorted((r["a"]["kind"], r["b"]["kind"]))) for r in clean)),
           "lost_pairs": [{"patch": r["patch"], "a": f"{r['a']['node']}.{r['a']['key']}: {r['a']['goal']['name']}", "b": f"{r['b']['node']}.{r['b']['key']}: {r['b']['goal']['name']}",
                           "met": r["met"], "impossible": impossible(r), "warned": [k for k, w in LEVELS.items() if w(r)], "repaired": r["repaired"]} for r in lost]}
    (DATA / f"{name}_scores.json").write_text(json.dumps(out, indent=1) + "\n")
    print(json.dumps({k: v for k, v in out.items() if k != "lost_pairs"}, indent=1))


if __name__ == "__main__":
    main(sys.argv[1])
