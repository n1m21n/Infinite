#!/usr/bin/env python3
"""Reported beside the registered results, decides nothing (README 3.2): python3 baselines.py T -> data/<set>_baselines.json

Simpler ways to say "done", read from the same rows, and an exact paired sign test of the two wordings over pieces.
No app is needed.
"""
import collections, json, math, pathlib, sys

from score import DATA, GOOD, WRONG, accepts, usable

POLICIES = {"believe the agent": lambda r: True,
            "the line passes after the edit (today's verify)": lambda r: bool(r["goal"] and r["goal"][0]["after"]["pass"]),
            "line": lambda r: accepts(r, "line"),
            "relative": lambda r: accepts(r, "relative")}


def sign_test(plus, minus):
    """Two-sided exact p of this split if a piece were as likely to go either way."""
    n = plus + minus
    return 1.0 if n == 0 else min(1.0, 2 * sum(math.comb(n, i) for i in range(min(plus, minus) + 1)) / 2 ** n)


def main(name):
    rows = [json.loads(line) for line in (DATA / f"{name}.jsonl").read_text().splitlines()]
    kept = [r for r in rows if not usable(r)]
    out = {"set": name, "policies": {}}
    for p, ok in POLICIES.items():
        good = [ok(r) for r in kept if r["class"] in GOOD]
        wrong = [ok(r) for r in kept if r["class"] in WRONG]
        out["policies"][p] = {"good refused": [good.count(False), len(good)], "wrong caught": [wrong.count(False), len(wrong)]}
    by = collections.defaultdict(lambda: [0, 0])
    for r in kept:
        if r["class"] in GOOD:
            by[r["patch"]][0] += not accepts(r, "line")
            by[r["patch"]][1] += not accepts(r, "relative")
    plus = sum(line > rel for line, rel in by.values())
    minus = sum(line < rel for line, rel in by.values())
    out["pieces where the line refuses more good edits, fewer, the same"] = [plus, minus, len(by) - plus - minus]
    out["sign test p"] = float(f"{sign_test(plus, minus):.3g}")
    (DATA / f"{name}_baselines.json").write_text(json.dumps(out, indent=1) + "\n")
    print(json.dumps(out, indent=1))


if __name__ == "__main__":
    main(sys.argv[1])
