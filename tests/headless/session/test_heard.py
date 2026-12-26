"""What is heard is what is exported: docs/research/heard-and-exported.

    INFINITE_BIN=build-linux/Infinite xvfb-run -a python3 tests/headless/session/test_heard.py
"""
import os, pathlib, sys, tempfile, unittest

ROOT = pathlib.Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / "docs/research/heard-and-exported/scripts"))
import takes  # noqa: E402
from session import Session  # noqa: E402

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


class Heard(unittest.TestCase):
    def test_choices_by_name(self):
        """A menu choice written as a word is set, not dropped (it opened in another key with another sound)."""
        with Session() as app:
            app.call("load_patch_text", text=NAMED)
            for _ in range(5): app.call("status")
            got = {n: app.call("tree.get", path=f"/nodes/{n}", depth=3)["value"]["params"] for n in ("notes", "voice")}
        self.assertEqual((got["notes"]["scale"], got["notes"]["root"], got["voice"]["a.table"]), (1, 9, 5))

    @unittest.skipUnless(sys.platform.startswith("linux"), "needs the null sound device")
    def test_play_again(self):
        """Pressing play from the start gives the same take each time, and the take is the export."""
        with tempfile.TemporaryDirectory() as t:
            t = pathlib.Path(t)
            (t / "p.inf").write_text(NAMED)
            takes.live(NAMED, 2.0, [t / "a.wav", t / "b.wav"])
            takes.export(t / "p.inf", 2.0, t / "e.wav")
            a, b, e = (takes.read(t / f"{k}.wav") for k in "abe")
        self.assertGreater(abs(a).max(), 0.01)
        for other in (b, e):
            self.assertLess(takes.apart(a, other)["band_db_95"], 1.0)


if __name__ == "__main__":
    unittest.main()
