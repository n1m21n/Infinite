import os
import stat
import sys
import tempfile
import unittest

from infinite.app import App, Refused

# Stands in for the app: answers the way `infinite mcp` does, and says back what it was sent.
FAKE = '''#!%s
import json, sys
for line in sys.stdin:
    m = json.loads(line); a = m["params"].get("arguments", {}); n = m["params"].get("name"); bad = False; content = []
    if n == "infinite_discover": r = {"name": a.get("command"), "edits": a.get("command") in ("add", "scene.add")}
    elif n == "infinite_read" and a["command"] == "nope": r, bad = "no command 'nope'.", True
    elif n == "infinite_change": r = {"ok": True, "results": [{"index": i, "got": c} for i, c in enumerate(a["calls"])]}
    elif n == "infinite_see": r = {"width": 1}; content = [{"type": "image", "data": "aGk="}]
    else: r = {"tool": n, "got": a}
    content.append({"type": "text", "text": r if isinstance(r, str) else json.dumps(r)})
    print(json.dumps({"jsonrpc": "2.0", "id": m["id"], "result": {"content": content, "isError": bad}}), flush=True)
'''


@unittest.skipIf(os.name == "nt", "the stand-in is a script")
class TestApp(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.TemporaryDirectory()
        path = os.path.join(self.dir.name, "Infinite")
        with open(path, "w") as f:
            f.write(FAKE % sys.executable)
        os.chmod(path, os.stat(path).st_mode | stat.S_IXUSR)
        self.app = App(binary=path)

    def tearDown(self):
        self.app.close()
        self.dir.cleanup()

    def test_reads_and_edits_go_to_their_own_tool(self):
        self.assertEqual(self.app.mesh.read(node=3)["got"], {"command": "mesh.read", "params": {"node": 3}})
        self.assertEqual(self.app.scene.add(what="Cube")["got"], {"command": "scene.add", "params": {"what": "Cube"}})

    def test_refusal_carries_the_apps_words(self):
        with self.assertRaisesRegex(Refused, "no command 'nope'"):
            self.app.nope()

    def test_step_is_one_call_and_can_point_back(self):
        with self.app.step("two") as s:
            made = s.add(type="LFO")
            s.set(node=s.ref(made), key="rateHz", value=2)
        self.assertEqual(len(s.results), 2)
        self.assertEqual(s.results[1]["got"]["params"]["node"], "$0.index")

    def test_step_sends_nothing_after_an_error(self):
        with self.assertRaises(KeyError):
            with self.app.step() as s:
                s.add(type="LFO")
                raise KeyError
        self.assertIsNone(s.results)

    def test_picture_is_bytes(self):
        self.assertEqual(self.app.see("ball"), b"hi")


if __name__ == "__main__":
    unittest.main()
