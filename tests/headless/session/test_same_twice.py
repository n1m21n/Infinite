#!/usr/bin/env python3
"""One piece played twice from its start gives the same sound and picture, bit for bit, also after another piece.

    INFINITE_BIN=build-linux/Infinite xvfb-run -a python3 tests/headless/session/test_same_twice.py

Each piece holds a node that once carried something over from an earlier play. A new node that remembers belongs here.
"""
import pathlib, sys, unittest

ROOT = pathlib.Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / "docs/research/proof-of-done/scripts"))
from session import Session  # noqa: E402

MOVE = "node 9 Modulators LFO\n  id lfo\n  f rateBeats 5\nend\n"
OUT = "node 8 Utility Output\n  id out\nend\n"
SMALL = "  f width 160\n  f height 120\n"
SHAPE = f"node 1 Source Shape\n  id a\n{SMALL}end\n"
MOVING = MOVE + "mod a posX lfo 0 0 0.3 0.5\n"
PIECES = {
    "trails": SHAPE + "node 2 Compositing Trails\n  id b\nend\n" + OUT + "cable b 0 a\ncable out 0 b\n" + MOVING,
    "a kernel that adds up what it saw": f"node 1 Source FieldPixel\n  id a\n{SMALL}  s code state float total = 0;\\ntotal = total + 0.02;\\ncol = vec3(total * 0.3);\nend\n" + OUT + "cable out 0 a\n",
    "a kernel that reads the time and the frame": f"node 1 Source FieldPixel\n  id a\n{SMALL}  s code col = vec3(dt * 30.0, t * 0.2, fract(frame * 0.01));\nend\n" + OUT + "cable out 0 a\n",
}


def differs(r):
    return [(u["node"], u["kind"], u["noise"]) for u in r["unsteady"]] + [(u["node"], u["kind"], u["amount"]) for u in r["changed"]]


class SameTwice(unittest.TestCase):
    def play(self, app, text):
        return app.call("proof.make", before=text, after=text, targets=[], goal=[], seconds=1.0, everywhere=True)

    def opened(self, text):
        app = Session()
        self.addCleanup(app.proc.kill)
        app.call("load_patch_text", text="infinite-patch 1\n" + text)
        return app, app.call("patch_text")["text"]

    def test_twice_in_one_session(self):
        for name, text in PIECES.items():
            with self.subTest(name):
                app, t = self.opened(text)
                self.assertEqual(differs(self.play(app, t)), [])

    def test_a_fresh_session_and_a_used_one(self):
        for name, text in PIECES.items():
            with self.subTest(name):
                fresh, t = self.opened(text)
                used, other = self.opened(PIECES["trails"] if name != "trails" else PIECES["a kernel that reads the time and the frame"])
                self.play(used, other)
                self.assertEqual(self.play(fresh, t)["measured"], self.play(used, t)["measured"])

    def test_every_template_plays_the_same_twice(self):
        for f in ("assets/templates/effects.inf", "assets/templates/compositing.inf"):
            with self.subTest(f):
                app = Session()
                self.addCleanup(app.proc.kill)
                t = (ROOT / f).read_text()
                app.call("load_patch_text", text=t)
                self.assertEqual(differs(self.play(app, t)), [])

    def test_a_piece_saved_without_ids(self):
        """Old files have no ids. The ones made up at loading have to be the same every time."""
        text = "infinite-patch 1\n" + (SHAPE + "node 2 Compositing Trails\n  id b\nend\n").replace("  id a\n", "").replace("  id b\n", "")
        names = []
        for _ in range(2):
            app = Session()
            self.addCleanup(app.proc.kill)
            app.call("load_patch_text", text=text)
            names.append(sorted(app.call("tree.get", path="/nodes", depth=1)["value"]))
        self.assertEqual(names[0], names[1])


if __name__ == "__main__":
    unittest.main()
