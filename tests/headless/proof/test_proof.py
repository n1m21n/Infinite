#!/usr/bin/env python3
"""proof.make and proof.check in a real app with no window (about a minute on a software renderer).

    INFINITE_BIN=build-linux/Infinite xvfb-run -a python3 tests/headless/proof/test_proof.py
"""
import copy, json, os, pathlib, sys, tempfile, unittest

ROOT = pathlib.Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / "docs/research/proof-of-done/scripts"))
from session import Refused, Session  # noqa: E402

PIECE = """infinite-patch 1
node 1 Source Shape
  id shape
  f width 256
  f height 256
end
node 2 Utility Output
  id out
end
node 3 Notes Random Note Generator
  id notes
end
node 4 Synths Analog
  id synth
end
node 5 Utility Audio Out
  id speakers
end
node 6 Modulators LFO
  id lfo
  f rateBeats 1
end
cable out 0 shape
note synth 0 notes
aud speakers 0 synth
mod shape sizeX lfo 0 0 0.25 0.5
"""
QUIETER = {"targets": ["synth"], "goal": [{"name": "quieter", "method": "measure.audio", "params": {"node": "synth"}, "path": "/rms_db", "is": "under", "value": -22}]}


class Proof(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = Session()

    @classmethod
    def tearDownClass(cls):
        cls.app.close()

    def setUp(self):
        self.app.call("load_patch_text", text=PIECE)
        self.app.call("moment.keep", name="start")

    def codes(self, **edit):
        r = self.app.call("proof.make", before="start", **{**QUIETER, **edit})
        return r["verdict"], sorted({(f["code"], f.get("node", ""), f.get("kind", "")) for f in r["findings"]}), r

    def test_a_binding_by_name_is_there_for_the_next_call(self):
        self.assertIn("shape.", " ".join(self.app.call("tree.get", path="/modulation")["value"]))

    def test_good_edit_is_done_and_the_piece_is_left_alone(self):
        self.app.call("set", node="synth", key="volume", value=0.2)
        self.app.call("set_node_position", node="synth", x=900, y=20)
        before = self.app.call("tree.get", path="/nodes/synth", depth=4)
        verdict, codes, r = self.codes()
        self.assertEqual((verdict, codes), ("done", []))
        self.assertEqual(before, self.app.call("tree.get", path="/nodes/synth", depth=4))
        looks = r["measured"]["after"]["out"]["picture"]["looks"]
        self.assertGreater(len({k["mark"] for k in looks}), 1, "the driven shape stood still while it was measured")

    def test_nothing_done(self):
        self.assertEqual(self.codes()[:2], ("not_done", [("goal_not_met", "", "")]))

    def test_a_change_elsewhere_is_seen(self):
        self.app.call("set", node="synth", key="volume", value=0.2)
        self.app.call("set", node="shape", key="fillOpacity", value=0.5)
        self.assertEqual(self.codes()[:2], ("not_done", [("stray_change", "out", "picture")]))

    def test_notes_and_tempo_cannot_be_seen_but_count(self):
        self.app.call("set", node="synth", key="volume", value=0.2)
        self.app.call("set", node="notes", key="rangeLow", value=30)
        self.assertIn(("stray_change", "notes", "control"), self.codes()[1])
        self.app.call("transport", action="tempo", bpm=150)
        self.assertIn(("stray_change", "", "control"), self.codes()[1])

    def test_silence_is_not_quieter(self):
        self.app.call("set", node="synth", key="volume", value=0)
        verdict, codes, _ = self.codes()
        self.assertEqual(verdict, "not_done")
        self.assertIn(("broke", "speakers", "sound"), codes)

    def test_a_stranger_agrees_and_a_lie_is_refused(self):
        self.app.call("set", node="synth", key="volume", value=0.2)
        self.app.call("set", node="shape", key="fillOpacity", value=0.5)
        r = self.codes()[2]
        self.app.call("new_patch")
        c = self.app.call("proof.check", receipt=r, contract=r["contract"])
        self.assertTrue(c["agrees"] and c["exact"], c["differs"])
        lie = copy.deepcopy(r)
        lie.update(verdict="done", findings=[])
        self.assertFalse(self.app.call("proof.check", receipt=lie)["agrees"])

    def test_not_inside_another_call(self):
        with self.assertRaisesRegex(Refused, "on its own"):
            self.app.call("batch", calls=[{"method": "proof.make", "params": {"before": "start", **QUIETER}}])

    def test_a_receipt_never_writes_over_a_file(self):
        with tempfile.NamedTemporaryFile(suffix=".json") as f, self.assertRaisesRegex(Refused, "exists already"):
            self.app.call("proof.make", before="start", save=f.name)

    def test_a_sound_on_a_later_pin_is_heard(self):
        # Brain Source gives pictures and numbers before its sound; the offline listener read past its buffers.
        self.app.call("load_patch", path=str(ROOT / "assets/examples/bci_alpha_bell.inf"))
        self.app.call("measure.audio", node="room", seconds=0.2)


if __name__ == "__main__":
    unittest.main()
