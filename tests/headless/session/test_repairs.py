#!/usr/bin/env python3
"""Repairs to what a session with no window gives back.

    INFINITE_BIN=build-linux/Infinite xvfb-run -a python3 tests/headless/session/test_repairs.py

A menu choice written as a word is set, and a piece measured twice (also after another piece) gives the same answer.
A node that remembers earlier frames belongs in PIECES.
"""
import unittest

from session import Session

NAMED = """infinite-patch 1
node 1 Notes Random Note Generator
  id notes
  i scale natural minor
  i root A
end
node 2 Synths Wavetable
  id voice
  i a.table Vocal
end
node 3 Utility Audio Out
  id o
end
note voice 0 notes
aud o 0 voice
"""

SMALL = "  f width 160\n  f height 120\n"
SHAPE = f"node 1 Source Shape\n  id a\n{SMALL}end\n"
OUT = "node 8 Utility Output\n  id out\nend\n"
MOVE = "node 9 Modulators LFO\n  id lfo\n  f rateBeats 5\nend\nmod a posX lfo 0 0 0.3 0.5\n"
PIECES = {
    "trails": SHAPE + "node 2 Compositing Trails\n  id b\nend\n" + OUT + "cable b 0 a\ncable out 0 b\n" + MOVE,
    "a kernel that adds up what it saw": f"node 1 Source FieldPixel\n  id a\n{SMALL}  s code state float total = 0;\\ntotal = total + 0.02;\\ncol = vec3(total * 0.3);\nend\n" + OUT + "cable out 0 a\n",
    "a kernel that reads the time and the frame": f"node 1 Source FieldPixel\n  id a\n{SMALL}  s code col = vec3(dt * 30.0, t * 0.2, fract(frame * 0.01));\nend\n" + OUT + "cable out 0 a\n",
}


class Repairs(unittest.TestCase):
    def test_choices_by_name(self):
        """It opened in another key with another sound."""
        with Session() as app:
            app.call("load_patch_text", text=NAMED)
            for _ in range(5):
                app.call("status")
            got = {n: app.call("tree.get", path=f"/nodes/{n}", depth=3)["value"]["params"] for n in ("notes", "voice")}
        self.assertEqual((got["notes"]["scale"], got["notes"]["root"], got["voice"]["a.table"]), (1, 9, 5))

    def measure(self, app, text):
        app.call("load_patch_text", text="infinite-patch 1\n" + text)
        for _ in range(5):
            app.call("status")
        return app.call("measure.change", node="out", seconds=1.0)

    def test_measured_twice_and_after_another_piece(self):
        for name, text in PIECES.items():
            other = PIECES["trails" if name != "trails" else "a kernel that reads the time and the frame"]
            with self.subTest(name), Session() as fresh, Session() as used:
                first = self.measure(fresh, text)
                self.assertEqual(first, fresh.call("measure.change", node="out", seconds=1.0))
                self.measure(used, other)
                self.assertEqual(first, self.measure(used, text))


if __name__ == "__main__":
    unittest.main()
