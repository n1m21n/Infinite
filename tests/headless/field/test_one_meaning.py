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


if __name__ == "__main__":
    unittest.main()
