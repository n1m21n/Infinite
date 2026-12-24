#!/usr/bin/env python3
"""Scores data/<set>.jsonl and writes data/<set>_scores.json. No app needed: python3 score.py calibration"""
import collections, json, pathlib, sys
import numpy as np

DATA = pathlib.Path(__file__).resolve().parents[1] / "data"
SLOW, FAST = 30.0, 30.0


def main(name):
    by = collections.defaultdict(dict)
    for line in (DATA / f"{name}.jsonl").read_text().splitlines():
        r = json.loads(line)
        by[r["patch"]][r["way"]] = r
    rows = []
    for patch, w in sorted(by.items()):
        seen, old, again = w.get("seen", {}), w.get("all", {}), w.get("all again", {})
        got = [r.get("measured") for r in (seen, old, again)]
        took = lambda r: r.get("s", r.get("over"))
        rows.append({"patch": patch, "seen_s": took(seen), "all_s": took(old), "all_over": "over" in old, "seen_over": "over" in seen,
                     "steady": None if None in got[1:] else got[1] == got[2], "same": None if None in got[:2] else got[0] == got[1],
                     "differs": [] if None in got[:2] else sorted({k for k in {**got[0], **got[1]} if got[0].get(k) != got[1].get(k)}),
                     "errors": [r["error"] for r in w.values() if "error" in r]})
    timed = [r for r in rows if r["seen_s"] and r["all_s"] and not r["errors"]]
    judged = [r for r in timed if r["steady"] and r["same"] is not None]

    def rates(t):
        slow = [r["all_s"] / r["seen_s"] for r in t if r["all_s"] > SLOW]
        return {"median speed-up where all is slow": np.median(slow) if slow else np.nan,
                "within 30 s, seen": np.mean([not r["seen_over"] and r["seen_s"] <= FAST for r in t]),
                "within 30 s, all": np.mean([not r["all_over"] and r["all_s"] <= FAST for r in t]),
                "slower by 10 % and half a second": np.mean([r["seen_s"] > 1.1 * r["all_s"] and r["seen_s"] > r["all_s"] + 0.5 for r in t])}

    rng = np.random.default_rng(20261224)
    draws = collections.defaultdict(list)
    for _ in range(4000):
        for k, v in rates([timed[i] for i in rng.integers(0, len(timed), len(timed))]).items():
            draws[k].append(v)
    out = {"set": name, "patches": len(rows), "timed": len(timed), "slow_with_all": sum(r["all_s"] > SLOW for r in timed),
           "all_did_not_finish": sum(r["all_over"] for r in rows), "steady_and_judged": len(judged), "same": sum(r["same"] for r in judged),
           "not_the_same": [{"patch": r["patch"], "differs": r["differs"]} for r in judged if not r["same"]],
           "not_steady": [r["patch"] for r in rows if r["steady"] is False],
           "rates": {k: {"value": round(float(v), 4), "95": [round(float(x), 4) for x in np.nanpercentile(draws[k], [2.5, 97.5])]} for k, v in rates(timed).items()},
           "total_s": {"seen": round(sum(r["seen_s"] for r in timed), 1), "all": round(sum(r["all_s"] for r in timed), 1)}, "rows": rows}
    (DATA / f"{name}_scores.json").write_text(json.dumps(out, indent=1) + "\n")
    print(json.dumps({k: v for k, v in out.items() if k != "rows"}, indent=1))
    for r in rows:
        print(f"{r['patch']:75} seen {r['seen_s']} all {r['all_s']}{'+' if r['all_over'] else ''} steady {r['steady']} same {r['same']} {r['errors'][:1]}")


if __name__ == "__main__":
    main(sys.argv[1])
