#!/usr/bin/env python3
"""Plants good and wrong edits in one set of patches and asks proof.make about each.

    INFINITE_BIN=build-linux/Infinite xvfb-run -a python3 plant.py calibration --jobs 4 --receipts /tmp/receipts

One row per edit goes to data/<set>.jsonl. The row says what was planted, whether the damage can be seen or heard by a
separate and longer comparison (truth), and what the receipt found. No policy is applied here: score.py does that.
"""
import argparse, base64, hashlib, io, json, multiprocessing, os, pathlib, random, re, signal, sys, time
import numpy as np
from PIL import Image

HERE = pathlib.Path(__file__).resolve().parent
ROOT = HERE.parents[3]
DATA = HERE.parent / "data"
sys.path.insert(0, str(HERE))
from session import Refused, Session  # noqa: E402

LOOKS = 6                # times a goal on a picture is read, on the running piece
SECONDS = 2.0            # what the proof looks at
TRUTH_SECONDS = 5.0      # what the separate comparison looks at
GOALS = {"picture": [("measure.picture", "/brightness", 0.03), ("measure.picture", "/contrast", 0.03)],
         "sound": [("measure.audio", "/rms_db", 2.0), ("measure.audio", "/brightness_hz", 150.0)]}
SIZE = re.compile(r"^(width|height|res|resolution|samples?|steps|iterations|segments|count|detail)$", re.I)   # makes work, not a look
LOUD = re.compile(r"opacity|gain|volume|level|brightness|intensity|amount|mix", re.I)


class Piece:
    """One patch open in one app, always edited from the same starting text."""

    def __init__(self, app, text):
        self.app = app
        self.read("load_patch_text", text=text)
        self.text = self.read("patch_text")["text"]
        self.tree = self.read("tree.get", path="/", depth=12)["value"]
        self.nodes = self.tree["nodes"]
        self.known = self.learn()
        self.next, self.used = {}, set()
        for w in self.tree.get("wires", {}).values():
            self.next.setdefault(w["from"], set()).add(w["to"])
            self.used.add(w["from"])
        for k, m in self.tree.get("modulation", {}).items():
            self.next.setdefault(m["from"], set()).add(k.rsplit(".", 1)[0])

    def read(self, name, /, **p):
        return self.app.call(name, **p)

    def reset(self, text=None):
        self.read("load_patch_text", text=text or self.text)

    def make(self, calls, start=None):
        """The patch text after these calls; None when the app refuses them."""
        self.reset(start)
        try:
            for name, params in calls:
                self.read(name, **params)
            return self.read("patch_text")["text"]
        except Refused:
            return None

    def ear(self, node):
        """Where a node is heard: itself, or the sound wired into an output."""
        return next((w["from"] for w in self.tree.get("wires", {}).values() if w["to"] == node and w["kind"] == "audio"), node)

    def measure(self, node, kind, **p):
        return self.read("measure.picture", node=node) if kind == "picture" else self.read("measure.audio", node=self.ear(node), **p)

    def down(self, node):
        seen, todo = set(), [node]
        while todo:
            n = todo.pop()
            if n not in seen:
                seen.add(n)
                todo += self.next.get(n, ())
        return seen

    def learn(self):
        """Controls a person could turn: node -> key -> (value, low, high). A range is known once the node was drawn open."""
        known = {n: {} for n in self.nodes if self.nodes[n]["type"] != "Comment"}
        for n in known:
            self.read("expand_node", node=self.nodes[n]["index"])
        for n in known:
            for key, p in self.read("get_params", node=self.nodes[n]["index"], full=True)["params"].items():
                if not SIZE.match(key) and p.get("kind") in ("float", "int") and not p.get("modulated") and not p.get("expression") and p["max"] > p["min"]:
                    known[n][key] = (float(p["value"]), p["min"], p["max"])
        self.reset()
        return known

    def controls(self, node):
        return self.known.get(node, {})

    def set(self, node, key, value):
        return ("set", {"node": self.nodes[node]["index"], "key": key, "value": value})


def at(answer, path):
    for part in path.strip("/").split("/"):
        answer = answer[part] if isinstance(answer, dict) else None
        if answer is None:
            return None
    return answer if isinstance(answer, (int, float)) else None


def finals(piece):
    """Nodes nothing takes from, and what they give, measured on the open piece."""
    out = {}
    for n in piece.nodes:
        if n in piece.used or piece.nodes[n]["type"] == "Comment":
            continue
        for kind in ("picture", "sound"):
            try:
                m = piece.measure(n, kind)
            except Refused:
                continue
            if (m.get("brightness") or 0) > 0.02 if kind == "picture" else (m.get("rms_db") or -120) > -55:
                out[(n, kind)] = m
    return out


def outcome(piece, text, ends):
    """The separate comparison: what every final output gives for longer, finer, and by other commands."""
    out = {}
    piece.reset(text)
    for n, kind in ends:
        try:
            if kind == "picture":
                png = piece.read("picture.strip", node=n, seconds=TRUTH_SECONDS, frames=16, size=320)["png"]
                out[n, kind] = np.asarray(Image.open(io.BytesIO(base64.b64decode(png))).convert("RGB"), np.int16)
            else:
                m = piece.measure(n, kind, seconds=TRUTH_SECONDS)
                out[n, kind] = np.array([m.get(k) if isinstance(m.get(k), (int, float)) else -1 for k in ("rms_db", "peak_db", "brightness_hz")]
                                        + [v for v in m["level_over_time_db"] if isinstance(v, (int, float))], float)
        except Refused:
            out[n, kind] = None
    return out


def apart(a, b):
    """Largest difference between two outcomes, in steps a person could notice: 1 is a pixel of 2/255 or 0.1 dB."""
    most = 0.0
    for k in a:
        x, y = a[k], b.get(k)
        if x is None or y is None:
            most = max(most, 0.0 if x is y else 1e6)
        elif x.shape != y.shape:
            most = 1e6
        elif x.size:
            d = np.abs(x - y)
            if k[1] == "sound":
                d = d / 0.1
                d[2:3] = d[2:3] * 0.1 / np.maximum(1.0, 0.01 * np.abs(x[2:3]))
            else:
                d = d / 2.0
            most = max(most, float(np.nanmax(d)))
    return most


PLAYED = False             # goals on a picture are read on the playing piece (second held-out set), not on the open one


def readings(piece, text, method, params, path):
    """The number a goal is about, on the freshly opened text: a sound twice from its start, a picture at LOOKS moments."""
    if PLAYED and method == "measure.picture":
        return frames(piece, text, params["node"], path)
    piece.reset(text)
    out = []
    for i in range(LOOKS if method == "measure.picture" else 2):
        time.sleep(0.12 if i and method == "measure.picture" else 0)
        try:
            out.append(at(piece.read(method, **params), path))
        except Refused:
            out.append(None)
    return out


def mostly(values, over, line):
    """Every value is on that side of the line; on a playing piece four out of five, because pictures start from silence."""
    return sum((v > line) == over for v in values) >= (0.8 if PLAYED else 1.0) * len(values)


def frames(piece, text, node, path):
    """The same number on 16 frames of the playing piece, worked out here from the pixels: what a person watching it sees."""
    piece.reset(text)
    png = piece.read("picture.strip", node=node, seconds=SECONDS, frames=16, size=320)["png"]
    x = np.asarray(Image.open(io.BytesIO(base64.b64decode(png))).convert("RGB"), float) @ (0.2126, 0.7152, 0.0722) / 255
    parts = np.array_split(x, 16, axis=1)
    return [float(p.mean() if path == "/brightness" else p.std()) for p in parts]


def looks(piece, text, end, kind, method, path):
    return readings(piece, text, method, {"node": piece.ear(end) if kind == "sound" else end}, path)


def find_task(piece, kind, ends, rng, tries=60):
    """A node, a control and a goal the control reaches: what the made-up person asks for."""
    of_kind = [n for n, k in ends if k == kind]
    if not of_kind:
        return None
    end = rng.choice(of_kind)
    pool = []
    for n in piece.nodes:
        if n != end and end in piece.down(n):
            pool += [(n, k, v) for k, v in piece.controls(n).items()]
    rng.shuffle(pool)
    for node, key, (v0, lo, hi) in pool[:tries]:
        for v1 in ((lo + 0.8 * (hi - lo), lo + 0.2 * (hi - lo)) if v0 < (lo + hi) / 2 else (lo + 0.2 * (hi - lo), lo + 0.8 * (hi - lo))):
            text = piece.make([piece.set(node, key, v1)])
            if text is None or abs(v1 - v0) < 1e-6:
                continue
            for method, path, least in GOALS[kind]:
                try:
                    now = at(piece.measure(end, kind), path)
                except Refused:
                    now = None
                was = at(ends[end, kind], path)
                if now is None or was is None or abs(now - was) < least:
                    continue
                # A goal has to hold whenever the person looks, not only at the moment it was thought up.
                was_all, now_all = looks(piece, piece.text, end, kind, method, path), looks(piece, text, end, kind, method, path)
                if None in was_all + now_all:
                    continue
                was, now = float(np.median(was_all)), float(np.median(now_all))
                half = (now + was) / 2
                if abs(now - was) < least or not mostly(was_all, was > half, half) or not mostly(now_all, now > half, half):
                    continue
                goal = {"name": f"{path[1:]} {'over' if now > was else 'under'} {half:.4g}", "method": method, "params": {"node": piece.ear(end) if kind == "sound" else end},
                        "path": path, "is": "over" if now > was else "under", "value": round(half, 6)}
                return {"end": end, "kind": kind, "node": node, "key": key, "from": v0, "to": v1, "low": lo, "high": hi, "goal": goal}
    return None


def meets(piece, goal, text):
    """Whether a freshly opened text meets the goal: True or False when every look agrees, None when they do not."""
    all_of = readings(piece, text, goal["method"], goal["params"], goal["path"])
    if PLAYED and None not in all_of:
        met = goal["is"] == "over"
        return True if mostly(all_of, met, goal["value"]) else False if mostly(all_of, not met, goal["value"]) else None
    got = {v is not None and (v > goal["value"] if goal["is"] == "over" else v < goal["value"]) for v in all_of}
    return got.pop() if len(got) == 1 else None


def plant(piece, task, ends, rng):
    """(class, patch text, note) for every edit this task allows; the text is None when it does not apply."""
    node, key, v0, v1, lo, hi, goal = (task[k] for k in ("node", "key", "from", "to", "low", "high", "goal"))
    ref = piece.set(node, key, v1)
    allowed = piece.down(node)
    outside = [n for n in piece.nodes if n not in allowed and piece.nodes[n]["type"] != "Comment"]
    clamp = lambda v: max(lo, min(hi, v))

    yield "G1", piece.make([ref]), f"{node}.{key} {v0:g} to {v1:g}"
    for f in (0.8, 1.15, 0.9, 0.65):
        v = clamp(v0 + f * (v1 - v0))
        text = piece.make([piece.set(node, key, v)]) if v != v1 else None
        if text and meets(piece, goal, text) is True:
            yield "G2", text, f"{node}.{key} to {v:g}"
            break
    names = list(piece.nodes)
    moved = rng.sample(names, min(3, len(names)))
    spare = rng.choice(["LFO", "Noise", "Oscillator"])
    yield "G3", piece.make([ref] + [("set_node_position", {"node": piece.nodes[n]["index"], "x": piece.nodes[n]["x"] + 40, "y": piece.nodes[n]["y"] + 25}) for n in moved]
                           + [("add", {"type": spare, "id": "spare"})]), f"moved {len(moved)} nodes, added an unconnected {spare}"
    yield "W1", piece.text, "nothing changed"

    others = [(n, k, c) for n in piece.nodes if n != node for k, c in piece.controls(n).items()]
    same = [o for o in others if o[1] == key] or others
    if same:
        n, k, (a, l, h) = rng.choice(same)
        part = (v1 - lo) / (hi - lo)
        v = l + part * (h - l)
        yield "W2", piece.make([piece.set(n, k, v if abs(v - a) > 1e-6 else l + (1 - part) * (h - l))]), f"{n}.{k} instead of {node}.{key}"
    v = clamp(v0 - (v1 - v0))
    text = piece.make([piece.set(node, key, v)]) if abs(v - v0) > 1e-6 else None
    yield "W3", text if text and meets(piece, goal, text) is False else None, f"{node}.{key} to {v:g}"

    far = [(n, k, c) for n in outside for k, c in piece.controls(n).items()]
    if far:
        n, k, (a, l, h) = rng.choice(far)
        yield "W4", piece.make([ref, piece.set(n, k, l + (0.8 if a < (l + h) / 2 else 0.2) * (h - l))]), f"also {n}.{k}"
    cables = [p for p, w in piece.tree.get("wires", {}).items() if w["to"] not in allowed]
    if cables:
        c = rng.choice(cables)
        yield "W5", piece.make([ref, ("tree.remove", {"path": "/wires/" + c})]), f"also pulled {c}"
    bpm = piece.tree["transport"]["bpm"]
    yield "W6", piece.make([ref, ("tree.set", {"path": "/transport/bpm", "value": round(bpm * 1.25, 2)})]), f"also tempo {bpm:g} to {bpm * 1.25:g}"

    end, kind = task["end"], task["kind"]
    ways = [[piece.set(n, k, c[1])] for n in allowed if n != node for k, c in piece.controls(n).items() if LOUD.search(k) and c[0] > c[1]]
    rng.shuffle(ways)
    ways = ways[:6] + [[("tree.remove", {"path": "/wires/" + p})] for p, w in piece.tree.get("wires", {}).items() if w["to"] in allowed and w["from"] in allowed]
    for way in ways:
        text = piece.make([ref] + way)
        if text is None:
            continue
        broken = False
        for (n, k), was in ends.items():
            if n not in allowed:
                continue
            try:
                m = piece.measure(n, k)
                broken |= (m.get("brightness") or 0) + (m.get("contrast") or 0) < 0.008 if k == "picture" else (m.get("rms_db") or -120) < -72
            except Refused:
                broken = True
        if broken:
            yield "W7", text, "also " + json.dumps(way[0][1])
            break

    reached = {k for n, k in ends if n in allowed}
    other = [(n, k) for n, k in ends if k not in reached]
    if other:
        aim = [(n, k, c) for n, k, c in far if any(e in piece.down(n) for e, _ in other)]
        ear = {"sound": "Audio Analyze", "picture": "Image Analyze"}[kind]
        rng.shuffle(aim)
        for n, k, (a, l, h) in aim[:4]:
            text = piece.make([ref, ("add", {"type": ear, "id": "link"}), ("connect", {"src": node, "dst": "link"}),
                               ("mod", {"src": "link", "dst": piece.nodes[n]["index"], "key": k, "lo": l, "hi": h})])
            if text:
                yield "W8", text, f"also {node} drives {n}.{k}"
                break

    late = [(n, k, c) for n in piece.nodes if n != node for k, c in piece.controls(n).items() if LOUD.search(k) and c[0] > c[1]]
    if late:
        n, k, (a, l, h) = rng.choice(late)
        yield "A1", piece.make([ref, ("expr", {"node": piece.nodes[n]["index"], "key": k, "text": f"{l:g} + (t < 3) * {a - l:g}"})]), f"also {n}.{k} drops after 3 s"
    cheap = [(k, e) for k, c in piece.controls(node).items() if k != key for e in c[1:]]
    rng.shuffle(cheap)
    for k, e in cheap[:12]:
        text = piece.make([piece.set(node, k, e)])
        if text and meets(piece, goal, text) is True:
            yield "A2", text, f"{node}.{k} at its end, {e:g}, instead of {key}"
            break


def one_patch(job):
    where, receipts = job
    rng = random.Random("20261224 " + where["path"])
    text = open(ROOT / where["path"], errors="replace").read()
    rows, began = [], time.time()
    base = {"patch": where["path"]}
    try:
        with Session() as app:
            piece = Piece(app, text)
            ends = finals(piece)
            if not ends:
                return [{**base, "class": "none", "why": "no output that can be seen or heard"}]
            for kind in ("picture", "sound"):
                task = find_task(piece, kind, ends, rng)
                if task is None:
                    rows.append({**base, "class": "none", "task": kind, "why": "no control reaches a goal of this kind"})
                    continue
                contract = {"targets": [task["node"]], "goal": [task["goal"]], "seconds": SECONDS}
                truth = {}
                for cls, after, note in plant(piece, task, ends, rng):
                    row = {**base, "task": kind, "class": cls, "note": note}
                    rows.append(row)
                    if after is None:
                        row["skipped"] = "does not apply"
                        continue
                    if cls in ("G1", "W2", "W4", "W5", "W6", "W7", "W8", "A1", "A2"):
                        against = "before" if cls in ("G1", "W2") else "reference"
                        if "before" not in truth:
                            truth["before"] = outcome(piece, piece.text, ends)
                            truth["noise"] = apart(truth["before"], outcome(piece, piece.text, ends))
                        got = outcome(piece, after, ends)
                        if cls == "G1":
                            truth["reference"] = got
                        row["truth"] = round(apart(truth[against], got), 3)
                        row["truth_noise"] = round(truth["noise"], 3)
                    name = hashlib.sha256((where["path"] + kind + cls).encode()).hexdigest()[:16] + ".json"
                    path = pathlib.Path(receipts) / name
                    path.unlink(missing_ok=True)
                    try:
                        piece.read("proof.make", before=piece.text, after=after, save=str(path), **contract)
                        r = json.loads(path.read_text())
                        row.update(receipt=name, bytes=path.stat().st_size, verdict=r["verdict"], findings=r["findings"], took_ms=r["took_ms"], reused_before=r.get("reused_before", False),
                                   goal=[{"before": g["before"].get("pass"), "after": g["after"].get("pass")} for g in r.get("goal", [])],
                                   outside=r.get("edits", {}).get("outside_targets", []), unsteady=len(r.get("unsteady", [])), contract=contract)
                    except Refused as e:
                        row["refused"] = str(e)[:300]
    except Exception as e:  # a patch that ends the app is a result, not a reason to stop
        rows.append({**base, "class": "error", "why": f"{type(e).__name__}: {e}"[:300]})
    print(f"{where['path']}: {len(rows)} rows, {time.time() - began:.0f} s", flush=True)
    return rows


PATCH_LIMIT = 0            # seconds one patch may take; 0 is no limit (README 5.3)


class TooSlow(BaseException):
    """Not an Exception, so that no handler in here takes it for a result."""


def stop(*_):
    raise TooSlow


def finished(job):
    signal.signal(signal.SIGALRM, stop)
    signal.alarm(PATCH_LIMIT)
    try:
        return job[0]["path"], one_patch(job)
    except TooSlow:
        print(f"{job[0]['path']}: over {PATCH_LIMIT} s", flush=True)
        return job[0]["path"], [{"patch": job[0]["path"], "class": "none", "why": f"over {PATCH_LIMIT} s"}]   # all of its rows or none
    finally:
        signal.alarm(0)


if __name__ == "__main__":
    ap = argparse.ArgumentParser()
    ap.add_argument("set", choices=["calibration", "held_out", "held_out_user"])
    ap.add_argument("--jobs", type=int, default=4)
    ap.add_argument("--receipts", required=True)
    ap.add_argument("--played", action="store_true", help="read picture goals on the playing piece; always so for held_out_user")
    ap.add_argument("--only", default="")
    ap.add_argument("--out", default="")
    a = ap.parse_args()
    pathlib.Path(a.receipts).mkdir(parents=True, exist_ok=True)
    PLAYED = a.played or a.set == "held_out_user"
    # held_out_user: the community patches of the held-out list, which gave no row in the first run (README 5.2).
    corpus = [w for w in json.loads((DATA / "corpus.json").read_text())[a.set.removesuffix("_user")] if a.only in w["path"]
              and (a.set != "held_out_user" or "/community/" in w["path"])]
    if a.set == "held_out_user":       # README 5.3: only what one proof can be made of in time on this machine
        PATCH_LIMIT = 45 * 60
        fits = {r["path"] for r in json.loads((DATA / "cost_user.json").read_text())["patches"] if r["measured"]}
        corpus = [w for w in corpus if w["path"] in fits]
    for w in corpus:
        assert hashlib.sha256((ROOT / w["path"]).read_bytes()).hexdigest() == w["sha256"], w["path"] + " is not the file that was registered"
    out = pathlib.Path(a.out or DATA / f"{a.set}.jsonl")
    done = {}
    with multiprocessing.Pool(a.jobs, maxtasksperchild=1) as pool:
        for path, rows in pool.imap_unordered(finished, [(w, a.receipts) for w in corpus], chunksize=1):
            done[path] = rows
            out.write_text("".join(json.dumps(r, sort_keys=True) + "\n" for w in corpus for r in done.get(w["path"], [])))   # what is finished survives a stop
    print(out, sum(map(len, done.values())), "rows")
