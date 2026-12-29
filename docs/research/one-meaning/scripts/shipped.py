#!/usr/bin/env python3
"""The kernels that ship with Infinite, before and after the repair: what they give and what they cost.

    INFINITE_BEFORE=... INFINITE_AFTER=... xvfb-run -a python3 shipped.py run      -> data/shipped.jsonl
    python3 shipped.py score                                                       -> data/shipped_scores.json

Both apps are open at once and take turns, so that a busy machine slows both. A kernel is the same when nothing it gives
moves by more than one step of an 8-bit picture (1/255), or for a sound 0.001 of full scale.
"""
import json, os, random, re, statistics, sys

import lines

sys.path.append(str(lines.ROOT / "docs/research/proof-of-done/scripts"))
from session import Refused, Session  # noqa: E402

OUT = lines.DATA / "shipped.jsonl"
GRID = {"pixel": [[(x + 0.5) / 24, (y + 0.5) / 24] for y in range(24) for x in range(24)],
        "element": [[(i % 7) / 3 - 1, (i % 11) / 5 - 1, (i % 13) / 6 - 1] for i in range(400)],
        "synth": [i / 997 for i in range(1000)], "effect": [i / 997 for i in range(1000)]}


def held_still(code):
    """The clock of a session runs on by itself, so two apps never read a picture at the same moment: hold it."""
    for name, v in (("t", "1.7"), ("dt", "0.0166667"), ("frame", "102.0")): code = re.sub(rf"(?<![\w.]){name}\b(?!\s*=[^=])", v, code)
    return code


def look(app, kind, code):
    if kind == "pixel": code = held_still(code)
    q = {"frames": 12, "time": 1.7} if kind in ("pixel", "element") else {"hz": 220}
    v = app.call("field.probe", kind=kind, code=code, at=GRID[kind], width=96, height=96, **q)["values"] if kind == "pixel" else app.call("field.probe", kind=kind, code=code, at=GRID[kind], **q)["values"]
    return [x if isinstance(x, list) else [x] for x in v]


def cost(app, kind, code):
    r = app.call("field.cost", kind=kind, code=code, **({"width": 480, "height": 270} if kind == "pixel" else {}))
    return next((r[k] for k in r if k.startswith("ms_per") or k.startswith("microseconds") or k.startswith("nanoseconds")), None), r


if sys.argv[1] == "run":
    apps = {}
    for side in ("before", "after"):
        os.environ["INFINITE_BIN"] = os.environ["INFINITE_" + side.upper()]
        apps[side] = Session()
    with open(OUT, "w") as f:
        for kind in GRID:
            for name in apps["before"].call("field.examples", kind=kind)["examples"]:
                code = apps["before"].call("field.examples", kind=kind, name=name)["code"]
                row = {"kind": kind, "name": name}
                try:
                    a, b = (look(apps[s], kind, code) for s in ("before", "after"))
                    pairs = [(x, y) for p, q in zip(a, b) for x, y in zip(p, q)]
                    row["bad_before"] = sum(x is None for x, _ in pairs)
                    row["largest"] = max((abs(x - y) for x, y in pairs if x is not None and y is not None), default=0)
                    row["became_a_number"] = sum(x is None and y is not None for x, y in pairs)
                    row["share_moved"] = sum(x is not None and y is not None and abs(x - y) > (0.004 if kind in ("pixel", "element") else 0.001) for x, y in pairs) / len(pairs)
                    times = {"before": [], "after": []}
                    for k in range(9):
                        for s in ("before", "after") if k % 2 else ("after", "before"): times[s].append(cost(apps[s], kind, code)[0])
                    row["cost"] = {s: min(v) for s, v in times.items()}
                except (Refused, TypeError) as e: row["error"] = str(e)[:200]
                f.write(json.dumps(row) + "\n"); f.flush()
    for a in apps.values(): a.proc.kill()
else:
    rows = [json.loads(l) for l in open(OUT)]
    ok = [r for r in rows if "error" not in r]
    out = {"kernels": len(rows), "not run": len(rows) - len(ok)}
    for kind in (*GRID, "all"):
        k = [r for r in ok if kind in (r["kind"], "all")]
        ratio = [r["cost"]["after"] / r["cost"]["before"] for r in k if r["cost"]["before"]]
        rng = random.Random(0)
        boot = sorted(statistics.median(rng.choices(ratio, k=len(ratio))) for _ in range(2000)) if ratio else [0] * 2000
        out[kind] = {"n": len(k), "same as before": round(sum(r["share_moved"] == 0 for r in k) / max(1, len(k)), 4), "median cost, after over before": round(statistics.median(ratio), 4) if ratio else None,
                     "95": [round(boot[50], 4), round(boot[1949], 4)], "moved": [r["name"] for r in k if r["share_moved"]]}
    (lines.DATA / "shipped_scores.json").write_text(json.dumps(out, indent=1) + "\n")
    print(json.dumps(out, indent=1))
