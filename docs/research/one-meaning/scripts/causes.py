#!/usr/bin/env python3
"""Why the practice lines do not agree: which special case is met at the places of the grid where they differ.

    python3 causes.py practice before    -> data/practice_before_causes.json
"""
import collections, json, sys

import lines, score
from lines import np

CASES = {
    "divided by zero": lambda n, v: n == "/" and v[1] == 0,
    "remainder of zero": lambda n, v: n in ("%", "mod", "fmod") and v[1] == 0,
    "root of a negative": lambda n, v: n == "sqrt" and v[0] < 0,
    "log at or under zero": lambda n, v: n == "log" and v[0] < 1e-9,
    "power without an answer": lambda n, v: n in ("^", "pow") and ((v[0] < 0 and v[1] != np.floor(v[1])) or (v[0] == 0 and v[1] <= 0)),
    "too big for single precision": lambda n, v: n in ("^", "pow", "exp") and abs(lines.CALLS[n](*v)) > 1e30,
    "limits the wrong way round": lambda n, v: n == "clamp" and v[1] > v[2],
    "angle of nothing": lambda n, v: n == "atan2" and (v[0] == 0 or v[1] == 0),
}
FIXED = {"/": lambda a, b: np.where(b == 0, 0, a / np.where(b == 0, 1, b)), "sqrt": lambda x: np.sqrt(np.maximum(x, 0)), "log": lambda x: np.log(np.maximum(x, 1e-9)),
         "exp": lambda x: np.exp(np.minimum(x, 80))}
FIXED["%"] = FIXED["mod"] = FIXED["fmod"] = lambda a, b: np.where(b == 0, 0, np.fmod(a, np.where(b == 0, 1, b)))
FIXED["^"] = FIXED["pow"] = lambda a, b: np.where(((a < 0) & (b != np.floor(b))) | ((a == 0) & (b < 0)), 0, np.clip(np.power(a, b), -5.54e34, 5.54e34))


def met(x, c, k, out):
    if isinstance(x, (float, str)): return lines.run(x, c)
    v = [met(y, c, k, out) for y in x[1:]]
    for name, test in CASES.items():
        at = [u[k] for u in v]
        if (test(x[0], at)): out.add(name)
    return FIXED.get(x[0], lines.CALLS[x[0]])(*v)


if __name__ == "__main__":
    s, tag = sys.argv[1:3]
    rows = [json.loads(l) for l in open(lines.DATA / f"{s}_{tag}_lines.jsonl")]
    alone, with_, left, total = collections.Counter(), collections.Counter(), [], 0
    for r in rows:
        if r["agrees"]: continue
        total += 1
        why = {"a function is missing in " + p for p in r["not_accepted"]}
        if r["apart"]:
            k = int(np.flatnonzero((lines.A == r["example"]["a"]) & (lines.B == r["example"]["b"]))[0])
            here = set()
            with np.errstate(all="ignore"): met(lines.tree(r["line"]), r["c"], k, here)
            if not here: left.append((r["line"], r["c"], r["example"]))
            why |= here
        for w in why: with_[w] += 1
        if len(why) == 1: alone[next(iter(why))] += 1
    out = {"lines that do not agree": total, "with no known cause": len(left), "explained": round(1 - len(left) / max(1, total), 4),
           "met": dict(with_.most_common()), "met alone": dict(alone.most_common())}
    (lines.DATA / f"{s}_{tag}_causes.json").write_text(json.dumps(out, indent=1) + "\n")
    print(json.dumps(out, indent=1))
    for l in left[:20]: print(*l)
