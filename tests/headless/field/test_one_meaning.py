#!/usr/bin/env python3
"""One line of Field gives the same number as a control, a sound and a point, also where arithmetic has no answer.

    INFINITE_BIN=build-linux/Infinite xvfb-run -a python3 tests/headless/field/test_one_meaning.py

A function that is new to Field belongs in LINES. The rules are in src/core/field/FieldRules.h.
"""
import math, pathlib, re, sys, unittest

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1] / "session"))
from session import Refused, Session  # noqa: E402

LINES = ["a / b", "a % b", "mod(a, b)", "fmod(a, 0.7)", "sqrt(a)", "log(b)", "a ^ b", "pow(a, 2.0)", "pow(a - a, b)", "exp(a * 40.0)", "clamp(a, 1.0, b)",
         "atan2(a, b)", "atan2(-a, b)", "round(a)", "sign(a)", "step(a, b)", "smoothstep(a, b, c)", "if(b > 0.0, a / b, a)", "(a / b) * (b / a)",
         *[f"{f}(a)" for f in "sin cos tan tanh abs floor ceil exp fract".split()], *[f"{f}(a, b)" for f in "min max bend pinch mirror skew formant".split()],
         "lerp(a, b, c)", "mix(a, b, c)", "(a > b) && !(a == 1.0)", "(a >= b) || (a != 2.0)", "-a - -b"]

HEAD = "param float c = 0.0 [-8.0, 8.0]"
STEPS = list(range(256))                       # a and b each run from -4 to 3.5 in halves
A = [(i % 16) * 0.5 - 4.0 for i in STEPS]
B = [(i // 16) * 0.5 - 4.0 for i in STEPS]
C, TOP, NAN = 0.37, 60000.0, 99999.0
REFUSED = "refused"


def first(values):
    return [v if isinstance(v, (int, float)) or v is None else v[0] for v in values]


def number(app, line):
    put = {"a": "((t - 16.0 * floor(t / 16.0)) * 0.5 - 4.0)", "b": "(floor(t / 16.0) * 0.5 - 4.0)", "c": f"({C})"}
    code = re.sub(r"\b([abc])\b", lambda m: put[m[1]], line)
    try:
        return first(app.call("field.probe", kind="signal", code=code, at=STEPS)["values"])
    except Refused:
        # A control's expression says so instead of answering (FieldRules.h): ask place by place and leave those out.
        out = []
        for i in STEPS:
            try:
                out.append(first(app.call("field.probe", kind="signal", code=code, at=[i])["values"])[0])
            except Refused:
                out.append(REFUSED)
        return out


def sound(app, line):
    code = f"{HEAD}\na = (n - 16.0 * floor(n / 16.0)) * 0.5 - 4.0\nb = floor(n / 16.0) * 0.5 - 4.0\nv = {line}\nout = if(v == v, clamp(v, -{TOP}, {TOP}), {NAN})"
    v = first(app.call("field.probe", kind="synth", code=code, set={"c": C}, at=[(i + 0.5) / 48000 for i in STEPS])["values"])
    return [None if x is not None and x > 90000 else x for x in v]


def point(app, line):
    code = f"{HEAD}\nattrib float v = 0.0\na = P.x\nb = P.y\nv = {line}"
    r = app.call("field.probe", kind="element", code=code, set={"c": C}, at=[[a, b, 0] for a, b in zip(A, B)])
    k = r["columns"].index("v")
    return [x[k] for x in r["values"]]


def tidy(x):
    if x == REFUSED:
        return x
    return None if x is None or math.isnan(x) else max(-TOP, min(TOP, x))


class OneMeaning(unittest.TestCase):
    def test_the_same_number_everywhere(self):
        with Session() as app:
            for line in LINES:
                with self.subTest(line):
                    places = {name: [tidy(x) for x in go(app, line)] for name, go in (("number", number), ("sound", sound), ("point", point))}
                    for name, got in places.items():
                        self.assertNotIn(None, got, f"{name}: not a number")
                    for i in STEPS:
                        x = [places[name][i] for name in places if name != "apart" and places[name][i] != REFUSED]
                        # single precision: a last-digit step at a jump may fall either way, so a few places may differ
                        if max(x) - min(x) > 1e-3 * max(1.0, abs(x[0])):
                            places.setdefault("apart", []).append((i, A[i], B[i], x))
                    self.assertLess(len(places.get("apart", [])), 4, places.get("apart", [])[:5])

    def test_a_filter_gets_its_input(self):
        """The sound optimizer once threw allpass's input away. A new echo's first sample is -gain times the input."""
        with Session() as app:
            got = first(app.call("field.probe", kind="synth", code="out = allpass(0.5 + 0.0 * n, 4, 0.5)", at=[0.5 / 48000])["values"])[0]
            self.assertAlmostEqual(got, -0.25, delta=1e-4)

    def test_a_line_worked_out_once_a_frame_is_the_same_line(self):
        """A pixel kernel's line that does not depend on the pixel runs on the processor. It once gave 0 there for most functions."""
        app = Session()
        self.addCleanup(app.close)
        head = "param float c = 0.5 [-8.0, 8.0];\n"
        def value(body):
            return app.call("field.probe", kind="pixel", code=head + body + "\ncol = vec3(v);", width=4, height=4, at=[[0.5, 0.5]], time=0.3)["values"][0][0]
        for line in ["fract(K + 0.25)", "tanh(K)", "atan2(K, 1.0)", "step(0.1, K)", "smoothstep(0.0, 1.0, K)", "noise3(vec3(K, K, K))", "length(vec3(K, 0.2, K))",
                     "dot(vec2(K, K), vec2(1.0, 1.0))", "fmod(K, 0.3)", "checker(vec3(K, K, K)) + 0.25", "bend(K, 0.5)", "log(K - K) + 21.0"]:
            with self.subTest(line):
                self.assertAlmostEqual(value("v = " + line.replace("K", "c") + ";"), value("v = " + line.replace("K", "(c + uv.x * 0.0)") + ";"), delta=0.003)
        with self.subTest("an if block"):
            self.assertAlmostEqual(value("v = 0.25;\nif (c > 0.0) { v = 0.75; }"), 0.75, delta=0.003)
        with self.subTest("a name the shader changes later"):
            self.assertAlmostEqual(value("v = fract(c + 0.25);\nw = v * 0.5;\nv = w + 0.1;"), 0.475, delta=0.003)
        # Pieces that opened before lines moved into the shader still open, and read the same.
        with self.subTest("a type word before a name"):
            self.assertAlmostEqual(value("float h = c * 1.5;\nfloat v = fract(h);"), 0.75, delta=0.003)
        with self.subTest("a name nobody declares is 0"):
            self.assertAlmostEqual(value("v = fract(c + 0.25) + nobody;"), 0.75, delta=0.003)
        with self.subTest("a random beside a shader function"):
            self.assertTrue(0.399 <= value("v = rand(0.4, 0.6, 1.0, 0.0) + fract(c * 0.0);") <= 0.601)
        for fn in ("rand", "noise", "sh"):
            with self.subTest(fn):
                self.assertTrue(0.399 <= value(f"v = {fn}(0.4, 0.6, 1.0, 0.0);") <= 0.601)   # a picture holds half floats


if __name__ == "__main__":
    unittest.main()
