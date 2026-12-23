#!/usr/bin/env python3
"""Calls every command with wrong, odd and nearly right arguments, and checks that the app is still there after each.

  tools/api/fuzz.py [--bin PATH] [--rounds 6] [--seed 1] [--only NAME,NAME]
  tools/api/fuzz.py --old           runs tools/api/old_script.json, calls written for contract 1.0

Runs without a window, in a home folder of its own, and every path it hands over points into that folder. A call fails
the run when the app goes away, hangs, or answers with neither a result nor a reason."""
import argparse, json, os, pathlib, queue, random, shutil, subprocess, sys, tempfile, threading

ROOT = pathlib.Path(__file__).resolve().parents[2]
APP = next((p for p in (ROOT / "build-bench/Infinite.app/Contents/MacOS/Infinite", ROOT / "build-linux/Infinite") if p.exists()), ROOT / "build-bench/Infinite.app/Contents/MacOS/Infinite")
SKIP = {"quit"}                       # ends the session by design
PATHS = ("path", "file", "folder", "dir", "to", "out", "from")
WAIT = 90                             # seconds before a call counts as hung
SETUP = [("add", {"type": "Cube", "id": "a"}), ("add", {"type": "Render 3D", "id": "r"}), ("connect", {"src": "a", "dst": "r", "slot": 0}),
         ("add", {"type": "Circle", "id": "c"}), ("add", {"type": "Oscillator", "id": "o"}), ("add", {"type": "LFO", "id": "l"}),
         ("add", {"type": "Field Pixel", "id": "f"}), ("view2d", {"op": "add", "kind": "fill"})]


class Session:
    def __init__(self, app, home):
        env = dict(os.environ, HOME=str(home), CFFIXED_USER_HOME=str(home))
        env.pop("INFINITE_SESSION", None)
        self.log = open(home / "stderr.txt", "w")
        self.p = subprocess.Popen([str(app), "--cli", "mcp"], stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=self.log, text=True, env=env)
        self.lines, self.id = queue.Queue(), 0
        threading.Thread(target=lambda: [self.lines.put(l) for l in self.p.stdout] + [self.lines.put(None)], daemon=True).start()
        self.ask("initialize", {"protocolVersion": "2025-06-18", "capabilities": {}, "clientInfo": {"name": "fuzz", "version": "1"}})

    def ask(self, method, params):
        self.id += 1
        self.p.stdin.write(json.dumps({"jsonrpc": "2.0", "id": self.id, "method": method, "params": params}) + "\n")
        self.p.stdin.flush()
        while True:
            line = self.lines.get(timeout=WAIT)
            if line is None:
                raise EOFError
            if line.startswith("{") and (a := json.loads(line)).get("id") == self.id:
                return a

    def call(self, name, params, edits):
        tool, args = ("infinite_change", {"calls": [{"command": name, "params": params}]}) if edits else ("infinite_read", {"command": name, "params": params})
        a = self.ask("tools/call", {"name": tool, "arguments": args})
        if not edits and "use infinite_change" in json.dumps(a):      # undo, new_patch and the like: no undo step of their own, but not a read
            return self.call(name, params, True)
        return a

    def close(self):
        self.p.stdin.close()
        try:
            self.p.wait(20)
        except subprocess.TimeoutExpired:
            self.p.kill()


def odd(rng, arg, home):
    if arg["name"].lower() in PATHS or "path" in arg["name"].lower():
        return str(home / "files" / rng.choice(["x", "x.inf", "x.png", "x.glb", "x.wav", "missing/x"]))
    good = {"node": ["a", "r", "c", "o", "l", "f", "v", 0, "selected"], "text": ["a", "sizeX", "noise", "cube"], "number": [0, 1, 0.5], "int": [0, 1, 3],
            "bool": [True, False], "choice": arg.get("choices", ["x"]), "list": [[], [0, 1], ["a"]], "object": [{}, {"a": 1}], "any": [1, "a", None]}
    bad = [None, "", "x" * 5000, "🎛\u0000é", -1, 0, 1e300, -1e300, 2**31, -2**31, [], {}, [[]], [None] * 50, {"a": {"b": []}}, True, "../..", "%s%n"]
    return rng.choice(good.get(arg["type"], bad) if rng.random() < 0.6 else bad)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--bin", default=APP)
    ap.add_argument("--rounds", type=int, default=6)
    ap.add_argument("--seed", type=int, default=1)
    ap.add_argument("--only", default="")
    ap.add_argument("--old", action="store_true")
    o = ap.parse_args()
    commands = json.loads((ROOT / "docs/api/commands.json").read_text())["commands"]
    edits = {c["name"]: c["edits"] for c in commands}
    home = pathlib.Path(tempfile.mkdtemp(prefix="infinite_fuzz_"))
    (home / "files").mkdir()
    session, bad, calls = Session(o.bin, home), [], 0
    try:
        if o.old:
            for name, params in json.loads((ROOT / "tools/api/old_script.json").read_text()):
                a = session.call(name, params, edits.get(name, True))
                calls += 1
                if "error" in a or a["result"].get("isError"):
                    bad.append(f"{name} {json.dumps(params)}: {json.dumps(a)[:300]}")
        else:
            rng, only = random.Random(o.seed), set(filter(None, o.only.split(",")))
            fresh = True
            for c in commands:
                if c["name"] in SKIP or (only and c["name"] not in only):
                    continue
                for turn in range(o.rounds):
                    params = dict((c.get("example") or {}).get("params") or {}) if turn % 2 else {}
                    for a in c["args"]:
                        if a["name"] in PATHS or a["required"] or rng.random() < 0.4:
                            params[a["name"]] = odd(rng, a, home)
                    try:
                        if fresh or turn == 0:
                            session.call("new_patch", {}, True)
                            for s in SETUP:
                                session.call(*s, True)
                            fresh = False
                        a = session.call(c["name"], params, c["edits"])
                        calls += 1
                        if "error" not in a and not a["result"].get("content"):
                            bad.append(f"{c['name']} {json.dumps(params)[:300]}: no answer")
                    except (EOFError, BrokenPipeError, queue.Empty) as e:
                        what = "hung" if isinstance(e, queue.Empty) else f"ended the app ({session.p.poll()})"
                        bad.append(f"{c['name']} {json.dumps(params)[:400]}: {what}")
                        print(bad[-1], flush=True)
                        session.p.kill()
                        session, fresh = Session(o.bin, home), True
    finally:
        session.close()
        shutil.rmtree(home, ignore_errors=True)
    print("\n".join(bad))
    print(f"{calls} calls, {len(bad)} bad")
    sys.exit(bool(bad))


if __name__ == "__main__":
    main()
