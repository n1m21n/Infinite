#!/usr/bin/env python3
"""A check draws only the frames it looks at, and has to come out bit for bit as if it had drawn them all.

    INFINITE_BIN=build-linux/Infinite xvfb-run -a python3 tests/headless/session/test_unseen.py

Each piece holds a node that would give itself away: one whose picture depends on frames nobody looks at. A new node with
an INode::CookUnseen of its own belongs here if it remembers anything at all.
"""
import pathlib, sys, unittest

ROOT = pathlib.Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / "docs/research/proof-of-done/scripts"))
from session import Session  # noqa: E402

MOVE = "node 9 Modulators LFO\n  id lfo\n  f rateBeats 5\nend\n"
OUT = "node 8 Utility Output\n  id out\nend\n"
SMALL = "  f width 160\n  f height 120\n"
SHAPE = f"node 1 Source Shape\n  id a\n{SMALL}end\n"
SCENE = "node 1 3D Torus Knot\n  id a\nend\nnode 3 3D Camera\n  id cam\n  f orbitPerBeat 1\nend\nnode 2 3D Render 3D\n  id view\n" + SMALL + "{}end\n" + OUT + "geo view 0 a\ngeo view camera cam\ncable out 0 view\n"
PIECES = {
    "a filter behind a moving shape": SHAPE + "node 2 Effects bloom\n  id b\nend\n" + OUT + MOVE + "cable b 0 a\ncable out 0 b\nmod a posX lfo 0 0 0.3 0.5\n",
    "text that stands still for a while": f"node 1 Source Text\n  id a\n  s text Infinite\n{SMALL}end\n" + OUT + MOVE.replace("LFO", "Random") + "cable out 0 a\nmod a posX lfo 0 0 0.3 0.5\n",
    "a kernel that adds up what it saw": f"node 1 Source FieldPixel\n  id a\n{SMALL}  s code state float total = 0;\\ntotal = total + 0.02;\\ncol = vec3(total * 0.3);\nend\n" + OUT + "cable out 0 a\n",
    "a kernel that reads the time since its last frame": f"node 1 Source FieldPixel\n  id a\n{SMALL}  s code col = vec3(dt * 30.0, t * 0.2, 0.0);\nend\n" + OUT + "cable out 0 a\n",
    "a formula": f"node 1 Source Formula\n  id a\n{SMALL}  b animate 1\nend\n" + OUT + "cable out 0 a\n",
    "3D": SCENE.format(""),
    "3D with motion blur": SCENE.format("  b motionBlur 1\n  f motionShutter 1\n"),
}


def check(text, everything):
    app = Session({"INFINITE_DRAW_UNSEEN": "1"} if everything else {})
    try:
        r = app.call("load_patch_text", text="infinite-patch 1\n" + text)
        t = app.call("patch_text")["text"]
        return r, app.call("proof.make", before=t, after=t, targets=[], goal=[], seconds=1.0)
    finally:
        app.close()


class Unseen(unittest.TestCase):
    def test_nothing_shows(self):
        for name, text in PIECES.items():
            with self.subTest(name):
                (_, every), (_, seen) = check(text, True), check(text, False)
                looks = every["measured"]["before"]["out"]["picture"]["looks"]
                self.assertGreater(len({str(k) for k in looks}), 1, "the piece has to move, or it shows nothing")
                self.assertEqual(every["measured"], seen["measured"])


if __name__ == "__main__":
    unittest.main()
