#!/usr/bin/env python3
"""R5: the scalar lines of the shipped kernels, at the values their own kernel gives them, in all four places.

    INFINITE_BIN=... xvfb-run -a python3 home.py practice before     -> data/home_practice_before.jsonl
    python3 home.py practice before score                            -> data/home_practice_before_scores.json

A kernel is stopped at a line by keeping the numbers the line is about to read and giving those out instead of its result.
Then the line is run in every place at 16 of those sets of numbers. Kernels are split by hash of their name, one in eight for practice.
"""
import hashlib, json, random, re, socket, sys
from concurrent.futures import ThreadPoolExecutor
from threading import local

import lines
from lines import np

sys.path.append(str(lines.ROOT / "docs/research/proof-of-done/scripts"))
from session import Refused, Session  # noqa: E402

SETS = 16
R = random.Random(20261226)
AT = {"pixel": [[R.random(), R.random()] for _ in range(SETS)], "element": [[R.uniform(-1, 1) for _ in range(3)] for _ in range(SETS)],
      "synth": sorted(R.uniform(0, 0.4) for _ in range(SETS)), "effect": sorted(R.uniform(0, 0.4) for _ in range(SETS))}
DECLARE = re.compile(r"\s*(param|state|attrib|input|output)\b")
ASSIGN = re.compile(r"^(\s*)((?:float|vec[234])\s+)?([A-Za-z_]\w*)(\.\w+)?\s*([-+*/]?)=(?!=)\s*(.+?)\s*;?\s*$")
NAME = re.compile(r"(?<![\w.])([A-Za-z_]\w*(?:\.[xyzwrgba](?!\w))?)")


def standing(code):
    """Every line of a kernel that is one assignment of plain numbers: (number of the line, the line in a, b, c, what a, b, c are)."""
    for k, text in enumerate(code.splitlines()):
        text = text.split("//")[0]
        m = ASSIGN.match(text)
        if not m or DECLARE.match(text) or ";" in m[6]: continue
        names, e = {}, m[6]
        def swap(x):
            if e[x.end():].lstrip()[:1] == "(": return x[1]
            return names.setdefault(x[1], "abc"[len(names)] if len(names) < 3 else "d")
        out = NAME.sub(swap, e)
        if not names or len(names) > 3 or not re.search(r"[-+*/%^<>(]", out): continue
        try: lines.tree(out)
        except (ValueError, TypeError): continue
        yield k, re.sub(r"\s+", " ", out), list(names)


def kept(app, kind, code, k, reads):
    """The numbers `reads` hold when line k is reached, at each place of AT."""
    end = ";" if kind == "pixel" else ""
    body = code.splitlines()
    last = max([i for i, t in enumerate(body) if DECLARE.match(t)], default=-1)
    pad = re.match(r"\s*", body[k])[0]
    take = [f"{pad}zz{i} = {r}{end}" for i, r in enumerate(reads)]
    start = [f"zz{i} = 0.0{end}" for i in range(3)]
    new = body[:last + 1] + start + body[last + 1:k] + take + body[k:] if k > last else None
    if new is None: raise Refused("before the declarations")
    ask = lambda tail, **q: app.call("field.probe", kind=kind, code="\n".join(new + [tail]), at=AT[kind], **q)["values"]
    if kind == "pixel": got = [v[:3] for v in ask("col = vec3(zz0, zz1, zz2);", frames=12, time=1.7, width=64, height=64)]
    elif kind == "element": got = [v[:3] for v in ask("P = vec3(zz0, zz1, zz2)", frames=12, time=1.7)]
    else:
        each = [[v if not isinstance(v, list) else v[0] for v in ask(f"out = zz{i}", hz=220)] for i in range(len(reads))]
        got = [list(v) + [0.0] * (3 - len(reads)) for v in zip(*each)]
    return got


def pick(values, i):
    return "(" + " + ".join(f"{float(np.float32(v))!r} * ({i} == {k}.0)" for k, v in enumerate(values)) + ")"


def moved(app, line, sets):
    v = list(zip(*sets))
    def number():
        out = []
        for one in sets:   # written out: a control's expression has little room
            text = lines.re.sub(r"\b([abc])\b", lambda m: f"({float(np.float32(one['abc'.index(m[1])]))!r})", line)
            app.call("field.check", kind="signal", code=text)
            try:
                x = app.call("field.probe", kind="signal", code=text, at=[0])["values"][0]
                out.append(x[0] if isinstance(x, list) else x)
            except Refused as e:
                if "unknown function" in str(e) or "register" in str(e): raise
                out.append("x")
        return out
    head = lambda i, end="": "".join(f"{n} = {pick(v[k], i)}{end}\n" for k, n in enumerate("abc"))
    safe = "if(v == v, clamp(v, -60000.0, 60000.0), 99999.0)"
    def sound():
        # sixteen sets of numbers in one kernel are more than a sound kernel has room for: as controls, one set at a time
        code = "".join(f"param float {n} = 0.0 [-1000000.0, 1000000.0]\n" for n in "abc") + f"v = {line}\nout = {safe}"
        x = [app.call("field.probe", kind="synth", code=code, set=dict(zip("abc", s)), at=[0.5 / 48000])["values"][0] for s in sets]
        x = [y[0] if isinstance(y, list) else y for y in x]
        return [None if y is None or y > 90000 else y for y in x]
    def point():
        r = app.call("field.probe", kind="element", code=f"attrib float v = 0.0\nkk = P.x\n{head('kk')}v = {line}", at=[[k, 0, 0] for k in range(SETS)])
        c = r["columns"].index("v")
        return [y[c] for y in r["values"]]
    def pixel():
        r = app.call("field.probe", kind="pixel", code=f"i = floor(uv.x * {SETS}.0);\n{head('i', ';')}v = {line};\ncol = vec3(v, v, v);", width=SETS, height=1,
                     at=[[(k + 0.5) / SETS, 0.5] for k in range(SETS)])
        return [y[0] for y in r["values"]]
    out = {}
    for name, go in (("number", number), ("sound", sound), ("point", point), ("pixel", pixel)):
        try: out[name] = [y if y is None or y == "x" else max(-6e4, min(6e4, float(y))) for y in go()]
        except Refused as e: out[name] = {"no": str(e)[:160]}
    return out


def delicate(line, sets):
    env = {n: np.array(v, np.float32).astype(float) for n, v in zip("abc", zip(*sets))}
    def go(x, rng):
        if isinstance(x, float): return np.full(SETS, x if rng is None else float(np.float32(x)))
        if isinstance(x, str): return env[x]
        v = lines.CALLS[x[0]](*(go(y, rng) for y in x[1:]))
        return v if rng is None else v * (1 + 2.4e-7 * rng.uniform(-1, 1, SETS))
    x = lines.tree(line)
    with np.errstate(all="ignore"):
        base, bad = go(x, None), np.zeros(SETS, bool)
        for k in range(12): bad |= ~lines.same(base, go(x, np.random.default_rng(k)))
    return bad


def judge(row):
    skip = delicate(row["line"], row["sets"])
    here = [p for p in ("number", "sound", "point", "pixel") if not isinstance(row[p], dict)]
    refused = np.array([v == "x" for v in row["number"]]) if "number" in here else np.zeros(SETS, bool)
    v = {p: np.array([np.nan if x is None or x == "x" else x for x in row[p]], float) for p in here}
    apart = []
    for i, p in enumerate(here):
        for q in here[i + 1:]:
            bad = ~lines.same(v[p], v[q]) & ~skip
            if p == "number": bad &= ~refused
            if bad.any(): apart.append(f"{p}/{q}")
    return {**{k: row[k] for k in ("kernel", "at_line", "line")}, "not_accepted": [p for p in ("number", "sound", "point", "pixel") if p not in here],
            "apart": apart, "refused": int(refused.sum()), "agrees": not apart and len(here) == 4}


if __name__ == "__main__":
    which, tag = sys.argv[1:3]
    file = lines.DATA / f"home_{which}_{tag}.jsonl"
    if sys.argv[-1] != "score":
        app, mine = Session(), local()
        class Line:
            def __init__(self):
                self.sock = socket.create_connection(app.sock.getpeername())
                self.file, self.token = self.sock.makefile("r", encoding="utf-8"), app.token
            call = Session.call
        jobs = []
        for kind in AT:
            for name in app.call("field.examples", kind=kind)["examples"]:
                if (int(hashlib.sha256(f"{kind}/{name}".encode()).hexdigest(), 16) % 8 == 0) != (which == "practice"): continue
                code = app.call("field.examples", kind=kind, name=name)["code"]
                jobs += [(kind, name, code, *x) for x in standing(code)]
        def one(job):
            if not hasattr(mine, "app"): mine.app = Line()
            kind, name, code, k, line, reads = job
            row = {"kernel": f"{kind}/{name}", "at_line": k + 1, "line": line}
            try: row["sets"] = kept(mine.app, kind, code, k, reads)
            except Refused as e: return {**row, "not_read": str(e)[:160]}
            if any(x is None or abs(x) > 1e6 for s in row["sets"] for x in s): return {**row, "not_read": "a value that is not a number, or over a million"}
            return {**row, **moved(mine.app, line, row["sets"])}
        with open(file, "w") as f, ThreadPoolExecutor(32) as pool:
            for row in pool.map(one, jobs): f.write(json.dumps(row) + "\n")
        app.proc.kill()
    rows = [json.loads(l) for l in open(file)]
    done = [judge(r) for r in rows if "not_read" not in r]
    groups = {}
    for r in done: groups.setdefault(r["kernel"], []).append(not r["agrees"])
    g, r0 = list(groups.values()), random.Random(0)
    boot = sorted(sum(map(sum, p)) / sum(map(len, p)) for p in (r0.choices(g, k=len(g)) for _ in range(2000)))
    out = {"lines": len(rows), "not read": len(rows) - len(done), "kernels": len(g), "do not agree": round(sum(not r["agrees"] for r in done) / len(done), 4),
           "95 by kernel": [round(boot[50], 4), round(boot[1949], 4)], "not accepted": sum(bool(r["not_accepted"]) for r in done),
           "other numbers": sum(bool(r["apart"]) for r in done), "which": [r for r in done if not r["agrees"]]}
    (lines.DATA / f"home_{which}_{tag}_scores.json").write_text(json.dumps(out, indent=1) + "\n")
    print(json.dumps({k: v for k, v in out.items() if k != "which"})); [print(r) for r in out["which"][:12]]
    import collections
    print(collections.Counter(r["not_read"][:80] for r in rows if "not_read" in r).most_common(8))
