#!/usr/bin/env python3
"""One line of Field gives the same number as a control, a sound, a point and a pixel, also where arithmetic has no answer.

    INFINITE_BIN=build-linux/Infinite xvfb-run -a python3 tests/headless/field/test_one_meaning.py

A function that is new to Field belongs in LINES. The rules are in src/core/field/FieldRules.h.
"""
import pathlib, sys, unittest

ROOT = pathlib.Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / "docs/research/one-meaning/scripts"))
import lines, measure, score  # noqa: E402

LINES = ["a / b", "a % b", "mod(a, b)", "fmod(a, 0.7)", "sqrt(a)", "log(b)", "a ^ b", "pow(a, 2.0)", "pow(a - a, b)", "exp(a * 40.0)", "clamp(a, 1.0, b)",
         "atan2(a, b)", "atan2(-a, b)", "round(a)", "sign(a)", "step(a, b)", "smoothstep(a, b, c)", "if(b > 0.0, a / b, a)", "(a / b) * (b / a)",
         *[f"{f}(a)" for f in "sin cos tan tanh abs floor ceil exp fract".split()], *[f"{f}(a, b)" for f in "min max bend pinch mirror skew formant".split()],
         "lerp(a, b, c)", "mix(a, b, c)", "(a > b) && !(a == 1.0)", "(a >= b) || (a != 2.0)", "-a - -b"]


class OneMeaning(unittest.TestCase):
    def test_the_same_number_everywhere(self):
        app = measure.Session()
        self.addCleanup(app.proc.kill)
        for line in LINES:
            with self.subTest(line):
                row = {"kind": "test", "line": line, "c": 0.37}
                for name, go in measure.PLACES.items(): row[name] = measure.tidy(go(app, line, 0.37))
                row["pixel"] = measure.tidy(measure.pixels(app, [row])[0])
                r = score.judge(row)
                self.assertTrue(r["agrees"], r)
                self.assertNotIn(None, row["sound"] + row["point"] + row["pixel"], "nothing may be 'not a number'")

    def test_a_line_worked_out_once_a_frame_is_the_same_line(self):
        """A pixel kernel's line that does not depend on the pixel runs on the processor. It once gave 0 there for most functions."""
        app = measure.Session()
        self.addCleanup(app.proc.kill)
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
        for fn in ("rand", "noise", "sh"):
            with self.subTest(fn):
                self.assertTrue(0.399 <= value(f"v = {fn}(0.4, 0.6, 1.0, 0.0);") <= 0.601)   # a picture holds half floats


if __name__ == "__main__":
    unittest.main()
