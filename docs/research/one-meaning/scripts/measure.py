#!/usr/bin/env python3
"""Runs every line in the four places over the grid.

    INFINITE_BIN=... xvfb-run -a python3 measure.py practice before        -> data/practice_before.jsonl

--file others.json runs the lines of the second round, --graphics adds the points on the graphics card, and
GALLIUM_DRIVER=softpipe in the environment changes the driver.

One row per line: for each place the 256 answers (null = not a number, "x" = the place refused), or why it did not
compile there. score.py judges; nothing is judged here.
"""
import argparse, json, math, pathlib, socket, sys
from concurrent.futures import ThreadPoolExecutor
from threading import local

import lines

sys.path.append(str(lines.ROOT / "docs/research/proof-of-done/scripts"))
from session import Refused, Session  # noqa: E402

HEAD = "param float c = 0.0 [-8.0, 8.0]"
STEPS = [i for i in range(256)]


def number(app, line, c):
    text = lines.re.sub(r"\b([abc])\b", lambda m: {"a": "((t - 16.0 * floor(t / 16.0)) * 0.5 - 4.0)", "b": "(floor(t / 16.0) * 0.5 - 4.0)", "c": f"({float(lines.np.float32(c))!r})"}[m[1]], line)
    app.call("field.check", kind="signal", code=text)
    ask = lambda at: [v if isinstance(v, (int, float)) or v is None else v[0] for v in app.call("field.probe", kind="signal", code=text, at=at)["values"]]
    def part(at):
        try: return ask(at)
        except Refused as e:
            if "unknown function" in str(e): raise
            if len(at) == 1: return ["x"]
            half = len(at) // 2
            return part(at[:half]) + part(at[half:])
    return part(STEPS)


def nudged(app, line, c):
    """Places of the grid where the number place itself moves when a and b move by one part in ten million (README 9)."""
    base, moved = number(app, line, c), [False] * 256
    for da, db in ((1e-7, 1e-7), (1e-7, -1e-7), (-1e-7, 1e-7), (-1e-7, -1e-7)):
        other = number(app, lines.re.sub(r"\bb\b", f"(b * {1 + db!r})", lines.re.sub(r"\ba\b", f"(a * {1 + da!r})", line)), c)
        for i, (x, y) in enumerate(zip(base, other)):
            if "x" not in (x, y): moved[i] |= not bool(lines.same(lines.np.nan if x is None else x, lines.np.nan if y is None else y))
    return [i for i, m in enumerate(moved) if m]


def sound(app, line, c):
    code = f"{HEAD}\na = (n - 16.0 * floor(n / 16.0)) * 0.5 - 4.0\nb = floor(n / 16.0) * 0.5 - 4.0\nv = {line}\nout = if(v == v, clamp(v, -60000.0, 60000.0), 99999.0)"
    v = app.call("field.probe", kind="synth", code=code, set={"c": c}, at=[(i + 0.5) / 48000 for i in STEPS])["values"]
    v = [x if isinstance(x, (int, float)) else x[0] for x in v]
    return [None if x > 90000 else x for x in v]


def point(app, line, c):
    code = f"{HEAD}\nattrib float v = 0.0\na = P.x\nb = P.y\nv = {line}"
    r = app.call("field.probe", kind="element", code=code, set={"c": c}, at=[[float(a), float(b), 0] for a, b in zip(lines.A, lines.B)])
    k = r["columns"].index("v")
    return [x[k] for x in r["values"]]


def graphics(app, line, c):
    """The same points on the graphics card. Its kernel has no numbers of its own to read, so the place itself carries the answer."""
    code = f"{HEAD}\na = P.x\nb = P.y\nv = {line}\nP = vec3(if(v == v, clamp(v, -60000.0, 60000.0), 99999.0), 0.0, 0.0)"
    r = app.call("field.probe", kind="element", on="graphics", code=code, set={"c": c}, at=[[float(a), float(b), 0] for a, b in zip(lines.A, lines.B)])
    return [None if x[0] is None or x[0] > 90000 else x[0] for x in r["values"]]


def pixels(app, trio):
    """Up to three lines in one shader, one to a colour: compiling the shader is what costs."""
    code = "".join(f"param float c{k} = 0.0 [-8.0, 8.0];\n" for k in range(len(trio)))
    code += "a = floor(uv.x * 16.0) * 0.5 - 4.0;\nb = floor(uv.y * 16.0) * 0.5 - 4.0;\n"
    for k, x in enumerate(trio): code += f"v{k} = {lines.re.sub(r'\bc\b', f'c{k}', x['line'])};\n"
    code += f"col = vec3({', '.join(f'v{min(k, len(trio) - 1)}' for k in range(3))});"
    r = app.call("field.probe", kind="pixel", code=code, set={f"c{k}": x["c"] for k, x in enumerate(trio)}, width=16, height=16,
                 at=[[(i % 16 + 0.5) / 16, (i // 16 + 0.5) / 16] for i in STEPS])
    return [[v[k] for v in r["values"]] for k in range(len(trio))]


PLACES = {"number": number, "sound": sound, "point": point}


def tidy(v):
    return [x if x is None or isinstance(x, str) else None if math.isnan(x) else float(f"{max(-6e4, min(6e4, x)):.6g}") for x in v]


if __name__ == "__main__":
    ap = argparse.ArgumentParser()
    ap.add_argument("set"); ap.add_argument("tag"); ap.add_argument("--kind", default="random,written,music,picture,sound"); ap.add_argument("--first", type=int, default=0)
    ap.add_argument("--file", default="lines.json"); ap.add_argument("--graphics", action="store_true"); ap.add_argument("--lines-at-once", type=int, default=32)
    a = ap.parse_args()
    sets = json.loads((lines.DATA / a.file).read_text())[a.set]
    if a.graphics: PLACES["graphics"] = graphics
    name = a.set if a.file == "lines.json" else f"{pathlib.Path(a.file).stem}_{a.set}"
    app, mine = Session(), local()

    # The app answers each connection once a frame, so many connections at once cost no more than one.
    class Line:
        def __init__(self):
            self.sock = socket.create_connection(app.sock.getpeername())
            self.file, self.token = self.sock.makefile("r", encoding="utf-8"), app.token
        call = Session.call

    def some(jobs):
        if not hasattr(mine, "app"): mine.app = Line()
        rows = []
        for kind, x in jobs:
            row = {"kind": kind, **x}
            if kind in ("vector", "noise"):
                try: row["delicate_at"] = nudged(mine.app, x["line"], x["c"])
                except Refused: row["delicate_at"] = []
            for name, go in PLACES.items():
                try: row[name] = tidy(go(mine.app, x["line"], x["c"]))
                except Refused as e: row[name] = {"no": str(e)[:200]}
            rows.append(row)
        try: got = pixels(mine.app, [x for _, x in jobs])
        except Refused:
            got = []
            for _, x in jobs:
                try: got += pixels(mine.app, [x])
                except Refused as e: got.append({"no": str(e)[:200]})
        for row, v in zip(rows, got): row["pixel"] = v if isinstance(v, dict) else tidy(v)
        return rows

    jobs = [(kind, x) for kind in a.kind.split(",") for x in sets.get(kind, [])[:a.first or None]]
    with open(lines.DATA / f"{name}_{a.tag}.jsonl", "w") as f, ThreadPoolExecutor(a.lines_at_once) as pool:
        for rows in pool.map(some, [jobs[i:i + 3] for i in range(0, len(jobs), 3)]):
            for row in rows: f.write(json.dumps(row) + "\n")
            f.flush()
    app.proc.kill()
