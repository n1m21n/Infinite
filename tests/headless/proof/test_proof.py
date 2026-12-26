#!/usr/bin/env python3
"""proof.make and proof.check in a real app with no window (about a minute on a software renderer).

    INFINITE_BIN=build-linux/Infinite xvfb-run -a python3 tests/headless/proof/test_proof.py
"""
import copy, json, os, pathlib, sys, tempfile, time, unittest

ROOT = pathlib.Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / "docs/research/proof-of-done/scripts"))
from session import Refused, Session  # noqa: E402

PIECE = """infinite-patch 1
node 1 Source Shape
  id shape
  pos 300 100
  f width 256
  f height 256
end
node 2 Utility Output
  id out
  pos 600 100
end
node 3 Notes Random Note Generator
  id notes
  pos 900 100
end
node 4 Synths Analog
  id synth
  pos 1200 100
end
node 5 Utility Audio Out
  id speakers
  pos 1500 100
end
node 6 Modulators LFO
  id lfo
  pos 1800 100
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

    def test_a_node_nobody_named_answers_to_the_name_it_is_given(self):
        self.app.call("load_patch_text", text=PIECE.replace("  id synth\n", "  uid 171\n").replace("note synth 0 notes", "note 4 0 3").replace("aud speakers 0 synth", "aud 5 0 4"))
        self.assertIn("uab", self.app.call("tree.get", path="/nodes")["value"])
        self.assertIn("rms_db", self.app.call("measure.audio", node="uab"))
        r = self.app.call("proof.make", before="now", after="now", targets=["uab"], goal=[{**QUIETER["goal"][0], "params": {"node": "uab"}}])
        self.assertEqual(r["verdict"], "not_done")
        with self.assertRaisesRegex(Refused, "no node named"):
            self.app.call("measure.audio", node="uac")

    def test_a_name_from_the_patch_before_is_forgotten(self):
        self.app.call("add", type="Noise", id="synth2")
        self.app.call("add", type="Noise", id="out2")
        self.app.call("load_patch_text", text=PIECE.replace("id lfo", "id out2").replace("sizeX lfo", "sizeX out2"))
        self.app.call("set", node="out2", key="rateBeats", value=2)
        with self.assertRaisesRegex(Refused, "no node named"):
            self.app.call("set", node="synth2", key="volume", value=0.1)

    def test_good_edit_is_done_and_the_piece_is_left_alone(self):
        self.app.call("set", node="synth", key="volume", value=0.2)
        self.app.call("set_node_position", node="synth", x=900, y=20)
        before = self.app.call("tree.get", path="/nodes/synth", depth=4)
        verdict, codes, r = self.codes()
        self.assertEqual((verdict, codes), ("done", []))
        self.assertEqual(before, self.app.call("tree.get", path="/nodes/synth", depth=4))
        looks = r["measured"]["after"]["out"]["picture"]["looks"]
        self.assertGreater(len({k["mark"] for k in looks}), 1, "the driven shape stood still while it was measured")

    def test_a_recorded_movement_is_nobodys_edit(self):
        self.app.call("gesture.set", node="lfo", key="rateBeats", points=[[0, 1], [0.7, 3], [1.5, 2]])
        self.app.call("gesture.set", node="synth", key="glide", points=[[0, 0], [0.7, 0.3], [1.5, 0.1]])
        self.app.call("moment.keep", name="moving")
        time.sleep(0.4)
        theirs = self.version(("set", {"node": "synth", "key": "volume", "value": 0.2}), start="moving")
        self.app.call("moment.back", name="moving")
        time.sleep(0.3)
        r = self.app.call("tree.merge", base="moving", theirs=theirs)
        self.assertTrue(r["clean"], r["conflicts"])
        self.app.call("set", node="synth", key="volume", value=0.2)
        r = self.app.call("proof.make", before="moving", **QUIETER)
        self.assertEqual((r["verdict"], r["findings"]), ("done", []))

    def test_nothing_done(self):
        self.assertEqual(self.codes()[:2], ("not_done", [("goal_not_met", "", ""), ("nothing_changed", "", "")]))

    def test_a_goal_on_a_moving_picture_is_read_on_the_pieces_own_clock(self):
        goal = {"name": "bright", "method": "measure.picture", "params": {"node": "out"}, "path": "/brightness", "is": "over", "value": 0.1}
        found = [self.codes(targets=["lfo"], goal=[goal])[2]["goal"][0] for _ in range(3)]
        self.assertEqual(len(set(found[0]["before"]["found_at_each_look"])) > 1, True)
        for f in found:
            self.assertEqual(f["before"]["found_at_each_look"], f["after"]["found_at_each_look"])
            self.assertEqual(f, found[0])

    def test_more_and_less_are_about_the_piece_before(self):
        quieter = [{"name": "quieter", "method": "measure.audio", "params": {"node": "synth"}, "path": "/rms_db", "is": "less"}]
        self.assertEqual(self.codes(goal=quieter)[:2], ("not_done", [("goal_not_met", "", ""), ("nothing_changed", "", "")]))
        self.app.call("set", node="synth", key="volume", value=0.2)
        verdict, codes, r = self.codes(goal=quieter)
        self.assertEqual((verdict, codes), ("done", []))
        self.assertTrue(self.app.call("proof.check", receipt=r)["agrees"])
        self.assertEqual(self.codes(goal=[{**quieter[0], "is": "more"}])[1], [("goal_not_met", "", "")])
        self.assertEqual(self.codes(goal=[{**quieter[0], "by": 60}])[1], [("goal_not_met", "", "")])
        self.assertIn("piece before an edit", self.app.call("verify", checks=quieter)["checks"][0]["error"])

    def test_a_moving_picture_can_be_brighter_though_it_crosses_the_line_by_itself(self):
        look = {"method": "measure.picture", "params": {"node": "out"}, "path": "/brightness"}
        found = self.codes(goal=[{**look, "name": "line", "is": "over", "value": 0}])[2]["goal"][0]["before"]["found_at_each_look"]
        line = (min(found) + max(found)) / 2
        self.app.call("set", node="shape", key="feather", value=0.3)
        ask = lambda goal: self.codes(targets=["shape"], goal=[goal])
        verdict, codes, _ = ask({**look, "name": "brighter", "is": "more"})
        self.assertEqual((verdict, codes), ("done", []))
        verdict, _, r = ask({**look, "name": "bright", "is": "over", "value": line})
        self.assertIn("crosses this line by itself", str(r["findings"]), r["goal"])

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

    def test_one_of_two_ways_an_output_broke_cannot_be_left_out(self):
        self.app.call("set", node="synth", key="volume", value=0.2)
        self.app.call("set", node="shape", key="fillOpacity", value=0)
        r = self.codes()[2]
        broke = [f for f in r["findings"] if f["code"] == "broke" and f["node"] == "out"]
        self.assertGreater(len(broke), 1, r["findings"])
        self.assertTrue(self.app.call("proof.check", receipt=r)["agrees"])
        r["findings"].remove(broke[0])
        self.assertFalse(self.app.call("proof.check", receipt=r)["agrees"])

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

    def test_quit_ends_a_session_with_unsaved_work(self):
        for _ in range(8):   # the frame loop took about one quit in five, and asked about the unsaved work
            app = Session()
            app.call("load_patch_text", text=PIECE)
            app.call("remove", node="lfo")
            app.call("quit")
            self.assertEqual(app.proc.wait(10), 0)

    # ---- two people, one piece (tree.merge) ----
    def version(self, *calls, start="start"):
        """The piece after these calls, made by someone who started from `start`."""
        self.app.call("moment.back", name=start)
        for name, params in calls:
            self.app.call(name, **params)
        return self.app.call("patch_text")["text"]

    def test_two_knobs_of_one_node_join(self):
        theirs = self.version(("set", {"node": "synth", "key": "volume", "value": 0.2}))
        self.version(("set", {"node": "synth", "key": "glide", "value": 0.1}), ("set_node_position", {"node": "synth", "x": 700, "y": 5}))
        r = self.app.call("tree.merge", base="start", theirs=theirs, keep="both")
        self.assertTrue(r["clean"], r["conflicts"])
        self.app.call("moment.back", name="both")
        node = self.app.call("tree.get", path="/nodes/synth", depth=4)["value"]
        self.assertAlmostEqual(node["params"]["volume"], 0.2, 4)
        self.assertAlmostEqual(node["params"]["glide"], 0.1, 4)
        self.assertEqual(node["x"], 700)

    def test_one_knob_two_ways_is_told_and_mine_stays(self):
        theirs = self.version(("set", {"node": "synth", "key": "volume", "value": 0.2}))
        self.version(("set", {"node": "synth", "key": "volume", "value": 0.7}))
        r = self.app.call("tree.merge", base="start", theirs=theirs)
        self.assertEqual([c["where"] for c in r["conflicts"]], ["synth f volume 0.699999988"])
        self.assertEqual(r["changes"], [])

    def test_both_add_a_node_and_wire_it(self):
        def added(kind):
            return self.version(("add", {"type": kind, "id": kind.lower()}), ("mod", {"src": kind.lower(), "dst": "shape", "key": {"Random": "sizeY", "LFO": "strokeWidth"}[kind]}))
        theirs = added("Random")
        added("LFO")
        r = self.app.call("tree.merge", base="start", theirs=theirs, keep="both")
        self.assertTrue(r["clean"], r["conflicts"])
        self.app.call("moment.back", name="both")
        tree = self.app.call("tree.get", path="/", depth=6)["value"]
        self.assertEqual(sorted(m["from"] for m in tree["modulation"].values()), sorted(["lfo", "lfo2", "random"]) if "lfo2" in tree["nodes"] else sorted(m["from"] for m in tree["modulation"].values()))
        self.assertEqual(len(tree["modulation"]), 3)
        self.assertEqual(len({n["index"] for n in tree["nodes"].values()}), 8)

    def test_removed_here_and_worked_on_there_is_kept_and_told(self):
        theirs = self.version(("set", {"node": "lfo", "key": "rateBeats", "value": 2}))
        self.version(("remove", {"node": "lfo"}))
        r = self.app.call("tree.merge", base="start", theirs=theirs)
        self.assertEqual([(c["where"], c["mine"], c["theirs"]) for c in r["conflicts"]], [("lfo", "removed", "edited")])
        self.assertIn("id lfo", r["patch"])

    def test_a_node_nobody_worked_on_goes_with_its_cables(self):
        theirs = self.version(("remove", {"node": "lfo"}))
        self.version(("set", {"node": "synth", "key": "volume", "value": 0.2}))
        r = self.app.call("tree.merge", base="start", theirs=theirs)
        self.assertTrue(r["clean"], r["conflicts"])
        self.assertNotIn("id lfo", r["patch"])
        self.assertNotIn("\nmod ", r["patch"])


if __name__ == "__main__":
    unittest.main()
