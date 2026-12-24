#!/usr/bin/env python3
"""What an agent's session with no window has to hold to on a slow machine (under a minute on a software renderer).

    INFINITE_BIN=build-linux/Infinite xvfb-run -a python3 tests/headless/session/test_session.py
"""
import pathlib, sys, unittest

ROOT = pathlib.Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / "docs/research/proof-of-done/scripts"))
from session import Session  # noqa: E402

NODES = 12


class AgentSession(unittest.TestCase):
    def setUp(self):
        self.app = Session()
        self.addCleanup(self.app.close)

    def test_controls_are_whole_wherever_the_node_is(self):
        far = "\n".join(f"node {i} Synths Analog\n  id s{i}\n  pos {i * 9000} {i * 7000}\nend" for i in range(1, NODES + 1))
        self.app.call("load_patch_text", text="infinite-patch 1\n" + far + "\n")
        ranges = {}
        for i in range(1, NODES + 1):
            self.app.call("expand_node", node=f"s{i}")
            ranges[i] = {k for k, p in self.app.call("get_params", node=f"s{i}", full=True)["params"].items() if "min" in p}
        self.assertGreater(len(ranges[1]), 10)
        for i in ranges:
            self.assertEqual(ranges[i], ranges[1], f"node s{i}")

    @unittest.skipUnless(sys.platform == "linux", "reads /proc")
    def test_drawn_frames_do_not_pile_up(self):
        status = pathlib.Path(f"/proc/{self.app.proc.pid}/status")
        megabytes = lambda: int(status.read_text().split("VmRSS:")[1].split()[0]) // 1024
        self.app.call("load_patch_text", text=(ROOT / "assets/templates/utility.inf").read_text())
        for _ in range(50):
            self.app.call("status")
        early = megabytes()
        for _ in range(250):
            self.app.call("status")
        self.assertLess(megabytes() - early, 200)


if __name__ == "__main__":
    unittest.main()
