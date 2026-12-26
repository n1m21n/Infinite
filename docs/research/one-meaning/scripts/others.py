#!/usr/bin/env python3
"""Lines written by other people, for other programs, put into Field's spelling: README 8.

    apt-get download projectm-data kodi-visualization-shadertoy-data faust-common, each unpacked with dpkg-deb -x into DIR/<package>
    python3 others.py DIR      -> data/others.json

music   MilkDrop presets (projectm-data 2.1.0): equations that move a picture with the music
picture shaders of the Kodi Shadertoy add-on (20.3.0)
sound   the libraries of Faust (2.70.3)

Only the text of a right-hand side is taken; its names become a, b, c in the order they appear, as in lines.py. A line is
input here, not a port: it need not mean what it meant at home. One file is one source.
"""
import collections, hashlib, json, pathlib, random, re, sys

import lines

ALIKE = {"above": ">", "below": "<", "equal": "==", "band": "&&", "bor": "||", "bnot": "!", "int": "floor", "rint": "round"}
for w in [*ALIKE, "sqr", "log10", "select2", "atan"]: lines.CALLS.setdefault(w, None)
OPS = {"+", "-", "*", "/", "%", "^", *lines.TESTS, "&&", "||"}


def spell(x):
    """A tree back to text in Field's spelling; ValueError for what Field does not have."""
    if isinstance(x, float): return repr(x)
    if isinstance(x, str): return x
    f, a = x[0], [spell(y) for y in x[1:]]
    f = ALIKE.get(f, f)
    if f == "sqr" and len(a) == 1: return f"({a[0]} ^ 2.0)"
    if f == "log10" and len(a) == 1: return f"(log({a[0]}) / 2.302585)"
    if f == "atan" and len(a) in (1, 2): return f"atan2({a[0]}, {a[1] if len(a) == 2 else '1.0'})"
    if f == "select2" and len(a) == 3: return f"if({a[0]}, {a[2]}, {a[1]})"
    if f == "neg": return f"(-{a[0]})"
    if f == "!" and len(a) == 1: return f"(!{a[0]})"
    if f in OPS and len(a) == 2: return f"({a[0]} {f} {a[1]})"
    want = 1 if f in lines.ONE else 2 if f in lines.TWO else 3 if f in lines.THREE else 0
    if len(a) != want: raise ValueError(f)
    return f"{f}({', '.join(a)})"


def line(text):
    text = text.strip()
    if not text or len(text) > 400: return None
    names, ok = {}, True
    def swap(k):
        nonlocal ok
        w = k.group(1)
        if text[k.end():].lstrip()[:1] == "(":
            ok &= w.lower() in lines.CALLS and w != "length"
            return w.lower()
        return names.setdefault(w, "abc"[len(names) % 3])
    e = re.sub(r"(?<![\w.])([A-Za-z_]\w*)", swap, text)
    if not ok or not names: return None
    try: x = lines.tree(e)
    except (ValueError, RecursionError): return None
    if isinstance(x, (str, float)) or (x[0] == "neg" and isinstance(x[1], (str, float))): return None
    try: return spell(x)
    except ValueError: return None


def music(text):
    codes = collections.defaultdict(str)
    for m in re.finditer(r"^((?:per_frame|per_pixel|per_frame_init|wave_\d+_per_\w+?|shape_\d+_per_\w+?|wavecode_\d+_\w+?|shapecode_\d+_\w+?)_)\d+=(.*)$", text, re.M): codes[m[1]] += m[2].split("//")[0] + "\n"
    for c in codes.values():
        for part in c.replace("\n", " ").split(";"):
            m = re.match(r"\s*\w+\s*=(?!=)\s*(.+)$", part)
            if m: yield m[1]


def picture(text):
    text = re.sub(r"/\*.*?\*/", " ", re.sub(r"//[^\n]*", "", text), flags=re.S)
    for part in re.split(r"[;{}]", text):
        m = re.match(r"\s*(?:const\s+)?(?:(?:float|vec[234]|int)\s+)?\w+(?:\.\w+)?\s*[-+*/]?=(?!=)\s*(.+)$", part, re.S)
        if m: yield re.sub(r"\b([A-Za-z_]\w*)\.[xyzwrgba]\b", r"\1", m[1])
        m = re.match(r"\s*return\s+(.+)$", part, re.S)
        if m: yield re.sub(r"\b([A-Za-z_]\w*)\.[xyzwrgba]\b", r"\1", m[1])


def sound(text):
    text = re.sub(r"/\*.*?\*/", " ", re.sub(r"//[^\n]*", "", text), flags=re.S)
    for part in re.split(r"[;{}]", text):
        m = re.match(r"\s*\w+\s*(?:\([^()]*\))?\s*=(?!=)\s*(.+)$", part, re.S)
        if m and not re.search(r"[:~'@\\\[\]\"]|(?<!\w)_(?!\w)", m[1]): yield re.sub(r"\b[a-z]{2}\.(?=\w)", "", m[1])


FROM = {"music": ("projectm-data", "*.milk", music), "picture": ("kodi-visualization-shadertoy-data", "*.frag.glsl", picture), "sound": ("faust-common", "*.lib", sound)}

if __name__ == "__main__":
    seen = {x["line"] for s in json.loads((lines.DATA / "lines.json").read_text()).values() for k in s.values() for x in k}
    out = {"practice": {}, "held_out": {}}
    for kind, (package, pattern, read) in FROM.items():
        files = sorted(pathlib.Path(sys.argv[1], package).rglob(pattern), key=lambda f: f.name)
        for f in files:
            name = f"{package}/{f.name}"
            s = "practice" if int(hashlib.sha256(name.encode()).hexdigest(), 16) % 8 == 0 else "held_out"
            for text in read(f.read_text(errors="replace")):
                e = line(text)
                if e and e not in seen:
                    seen.add(e)
                    out[s].setdefault(kind, []).append({"line": e, "c": round(random.Random(e).uniform(-2, 2), 2), "from": name})
    (lines.DATA / "others.json").write_text(json.dumps(out, indent=0) + "\n")
    for s, d in out.items():
        for k, v in d.items(): print(s, k, len(v), "lines from", len({x["from"] for x in v}), "files")
