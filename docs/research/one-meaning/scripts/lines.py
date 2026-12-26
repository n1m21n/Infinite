#!/usr/bin/env python3
"""The lines of the study, and which places of the grid are delicate.

    python3 lines.py            draws the sets once and writes data/lines.json (the kernels come from a running app)

A line is one expression of a, b and c. `value(line, c)` runs it over the grid in double precision; `delicate(line, c)`
runs it 12 more times with a random last-digit error of single precision on every step that is not exact there.
"""
import hashlib, json, pathlib, random, re, sys

import numpy as np

HERE = pathlib.Path(__file__).resolve().parent
ROOT = HERE.parents[3]
DATA = HERE.parent / "data"
SIDE = np.arange(16) * 0.5 - 4.0
A, B = np.tile(SIDE, 16), np.repeat(SIDE, 16)
TOP = 60000.0

ONE = "sin cos tan tanh abs floor ceil round sign exp sqrt log fract".split()
TWO = "min max mod fmod pow step atan2 bend pinch mirror skew formant".split()
THREE = "clamp smoothstep lerp mix if".split()
OPS = ["+", "-", "*", "/", "%", "^"]
TESTS = ["<", "<=", ">", ">=", "==", "!="]


# ---- running a line here -------------------------------------------------------------------------------------------
def shape(name, p, a):
    f = p - np.floor(p)
    if name == "bend": return np.power(f, np.power(4.0, -np.clip(a, -1, 1)))
    if name == "pinch":
        x = 2 * f - 1
        return 0.5 * (np.sign(x) * np.power(np.abs(x), np.power(4.0, np.clip(a, -1, 1))) + 1)
    if name == "mirror": return f + (1 - np.abs(2 * f - 1) - f) * np.clip(a, 0, 1)
    if name == "skew":
        k = 0.5 + 0.49 * np.clip(a, -1, 1)
        return np.where(f < k, 0.5 * f / k, 0.5 + 0.5 * (f - k) / (1 - k))
    return np.minimum(f * np.clip(a, 1, 64), 1)


def ease(lo, hi, x):
    u = np.clip((x - lo) / np.where(hi == lo, 1, hi - lo), 0, 1)
    return np.where(hi == lo, np.where(x < lo, 0.0, 1.0), u * u * (3 - 2 * u))


CALLS = {
    "sin": np.sin, "cos": np.cos, "tan": np.tan, "tanh": np.tanh, "abs": np.abs, "floor": np.floor, "ceil": np.ceil,
    "round": lambda x: np.floor(x + 0.5), "sign": np.sign, "exp": np.exp, "sqrt": np.sqrt, "log": np.log,
    "fract": lambda x: x - np.floor(x), "min": np.minimum, "max": np.maximum, "mod": np.fmod, "fmod": np.fmod, "pow": np.power,
    "step": lambda e, x: np.where(x < e, 0.0, 1.0), "atan2": np.arctan2, "clamp": lambda x, lo, hi: np.minimum(np.maximum(x, lo), hi),
    "smoothstep": ease, "lerp": lambda a, b, k: a + (b - a) * k, "mix": lambda a, b, k: a + (b - a) * k,
    "if": lambda t, a, b: np.where(t != 0, a, b), "length": np.abs, "%": np.fmod, "^": np.power,
    "+": np.add, "-": np.subtract, "*": np.multiply, "/": np.divide,
    "<": lambda a, b: (a < b) * 1.0, "<=": lambda a, b: (a <= b) * 1.0, ">": lambda a, b: (a > b) * 1.0, ">=": lambda a, b: (a >= b) * 1.0,
    "==": lambda a, b: (a == b) * 1.0, "!=": lambda a, b: (a != b) * 1.0,
    "&&": lambda a, b: ((a != 0) & (b != 0)) * 1.0, "||": lambda a, b: ((a != 0) | (b != 0)) * 1.0,
    "neg": np.negative, "!": lambda a: (a == 0) * 1.0,
}
for _n in "bend pinch mirror skew formant".split():
    CALLS[_n] = (lambda n: lambda p, a: shape(n, p, a))(_n)
TOKEN = re.compile(r"\s*(\d+\.?\d*(?:[eE][-+]?\d+)?|\.\d+|[A-Za-z_]\w*|<=|>=|==|!=|&&|\|\||[-+*/%^()<>!,])")
LEVELS = [["||"], ["&&"], ["==", "!="], ["<", "<=", ">", ">="], ["+", "-"], ["*", "/", "%"]]


def tree(text):
    out, i = [], 0
    text = text.strip()
    while i < len(text):
        m = TOKEN.match(text, i)
        if not m: raise ValueError(f"cannot read {text[i:]!r}")
        out.append(m.group(1)); i = m.end()
    at = [0]
    peek = lambda: out[at[0]] if at[0] < len(out) else None
    def take(want=None):
        t = peek()
        if t is None or (want and t != want): raise ValueError(f"wanted {want}, got {t}")
        at[0] += 1
        return t
    def level(n):
        if n == len(LEVELS): return unary()
        x = level(n + 1)
        while peek() in LEVELS[n]:
            op = take(); x = (op, x, level(n + 1))
        return x
    def unary():
        if peek() in ("-", "+", "!"):
            op = take(); x = unary()
            return x if op == "+" else ("neg" if op == "-" else "!", x)
        x = atom()
        if peek() == "^":
            take(); return ("^", x, unary())
        return x
    def atom():
        t = take()
        if t == "(":
            x = level(0); take(")"); return x
        if re.match(r"[\d.]", t): return float(t)
        if peek() == "(":
            take(); args = [level(0)]
            while peek() == ",":
                take(); args.append(level(0))
            take(")")
            if t not in CALLS: raise ValueError("unknown " + t)
            return (t, *args)
        return t
    x = level(0)
    if at[0] != len(out): raise ValueError("left over")
    return x


def run(x, c, rng=None):
    if isinstance(x, float): return np.full(256, x if rng is None else float(np.float32(x)))
    if isinstance(x, str):
        if x not in "abc": raise ValueError("unknown " + x)
        return {"a": A, "b": B, "c": np.full(256, float(np.float32(c)))}[x]
    v = CALLS[x[0]](*(run(y, c, rng) for y in x[1:]))
    if rng is None: return v
    rough = np.float32(v).astype(float)
    # library functions are allowed a few last digits, the four operations half of one
    size = 6e-8 if x[0] in "+-*/" else 0 if x[0] in ("neg", "abs", "floor", "ceil", "min", "max", "if", "sign") else 2.4e-7
    exact = (rough == v) & np.isin(x[0], list("+-*/") + ["neg", "abs", "floor", "ceil", "min", "max", "if", "sign", "step", "!", "&&", "||"] + TESTS + ["round", "fract", "mod", "fmod", "%", "clamp"])
    return np.where(exact, v, v * (1 + size * rng.uniform(-1, 1, 256)))


def held(v): return np.clip(v, -TOP, TOP)


def same(x, y):
    x, y = held(np.asarray(x, float)), held(np.asarray(y, float))
    with np.errstate(all="ignore"):
        return (np.isnan(x) & np.isnan(y)) | (np.abs(x - y) <= 0.002 * np.maximum(1, np.maximum(np.abs(x), np.abs(y))))


def delicate(line, c):
    x = tree(line)
    with np.errstate(all="ignore"):
        base, bad = run(x, c), np.zeros(256, bool)
        for k in range(12):
            bad |= ~same(base, run(x, c, np.random.default_rng(k)))
    return bad


# ---- drawing the sets ----------------------------------------------------------------------------------------------
def draw(r, depth):
    if depth == 0 or r.random() < 0.12:
        return r.choice(["a", "b", "c", "a", "b", str(round(r.uniform(0, 4), r.choice([0, 1, 2])))])
    k = r.random()
    d = lambda: draw(r, depth - 1)
    if k < 0.40: return f"({d()} {r.choice(OPS)} {d()})"
    if k < 0.48: return f"({d()} {r.choice(TESTS)} {d()})"
    if k < 0.52: return f"({d()} {r.choice(['&&', '||'])} {d()})"
    if k < 0.55: return f"({r.choice('-!')}{d()})"
    if k < 0.77: return f"{r.choice(ONE)}({d()})"
    if k < 0.90: return f"{r.choice(TWO)}({d()}, {d()})"
    return f"{r.choice(THREE)}({d()}, {d()}, {d()})"


def randoms(seed, n):
    r, out = random.Random(seed), {}
    while len(out) < n:
        line = draw(r, r.randint(2, 6))
        if len(line) <= 240 and re.search(r"\b[ab]\b", line): out.setdefault(line, round(r.uniform(-2, 2), 2))
    return [{"line": k, "c": v} for k, v in out.items()]


def written(kernels):
    out = {}
    for text in kernels:
        for part in re.split(r"[;\n{}]", re.sub(r"//[^\n]*", "", text.replace("\\n", "\n"))):
            m = re.match(r"^\s*(?:(?:float|vec[234])\s+)?[A-Za-z_]\w*(?:\.\w+)?\s*[-+*/]?=\s*(.+?)\s*$", part)
            if not m or re.match(r"\s*(param|state|attrib|input|output)\b", part): continue
            e = re.sub(r"\b([A-Za-z_]\w*)\.[xyzwrgba]\b", r"\1", m.group(1))
            if re.search(r"\.[A-Za-z]|[\[\]\"?:=&|](?!=)", re.sub(r"[<>=!]=|&&|\|\|", "", e)): continue
            names, ok = {}, True
            def swap(k):
                nonlocal ok
                w, after = k.group(1), e[k.end():].lstrip()[:1]
                if after == "(":
                    ok &= w in CALLS and w != "length"
                    return w
                return names.setdefault(w, "abc"[len(names) % 3])
            e2 = re.sub(r"\b([A-Za-z_]\w*)\b", swap, e)
            if not ok or not names or not re.search(r"[-+*/%^<>(]", e2): continue
            try: tree(e2)
            except ValueError: continue
            out.setdefault(re.sub(r"\s+", " ", e2), None)
    return [{"line": k, "c": round(random.Random(k).uniform(-2, 2), 2)} for k in sorted(out)]


def shipped():
    sys.path.insert(0, str(ROOT / "docs/research/proof-of-done/scripts"))
    from session import Session
    app, texts = Session(), []
    for kind in "pixel element synth effect notes".split():
        for name in app.call("field.examples", kind=kind)["examples"]:
            texts.append(app.call("field.examples", kind=kind, name=name)["code"])
    app.proc.kill()
    for f in sorted([*ROOT.glob("assets/**/*.inf"), *ROOT.glob("website/assets/**/*.inf*"), *ROOT.glob("docs/showcase/**/*.inf*")]):
        if f.is_file(): texts += re.findall(r"^\s*s code (.*)$", f.read_text(errors="replace"), re.M)
    return texts


if __name__ == "__main__":
    lines = written(shipped())
    half = lambda x: int(hashlib.sha256(x["line"].encode()).hexdigest(), 16) % 2
    sets = {"practice": {"random": randoms(1, 300), "written": [x for x in lines if not half(x)]},
            "held_out": {"random": randoms(2, 600), "written": [x for x in lines if half(x)]}}
    DATA.mkdir(exist_ok=True)
    (DATA / "lines.json").write_text(json.dumps(sets, indent=0) + "\n")
    print({s: {k: len(v) for k, v in d.items()} for s, d in sets.items()})
