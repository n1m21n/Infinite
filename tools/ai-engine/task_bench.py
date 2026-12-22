#!/usr/bin/env python3
"""Agent task benchmark: everyday 2D, 3D and audio jobs, driven through the headless agent path.

Each task is what an agent would do in Photoshop/Affinity (2D), Blender (3D) or Ableton/Bitwig (audio):
a list of agent calls (the same JSON the open window's RPC takes) applied to a blank patch with
`Infinite --edit`, then judged on the RESULT: a rendered frame (`--frame`) or the measured sound
(`--audio-summary`), compared where useful with a reference patch that differs in one call.
A task passes only if the edit applies AND every check on the output holds.

  task_bench.py [--bin PATH] [--only id,id] [--group 2d|3d|audio|robust] [--out DIR] [--json FILE]

Prints one line per task and one `HUNT lane=agent-task status=FAIL ...` row per failure (tools/hunt format).
Exit 1 if any task fails.

Infinite, by Naman Soni (n1m21n), https://infinitedevices.org
"""
import argparse, json, os, subprocess, sys, time

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
DEFAULT_BIN = os.path.join(ROOT, "build-dev", "Infinite.app", "Contents", "MacOS", "Infinite")

BASE = "infinite-patch 1\nnode 1 Utility Output\n  id out\nend\n"
BASE_AUDIO = "infinite-patch 1\nnode 1 Utility Audio Out\n  id aout\nend\n"


def add(t, i, **p):
    return {"method": "add", "params": {"type": t, "id": i, "params": p}}


def con(src, dst, slot=0, **kw):
    return {"method": "connect", "params": {"src": src, "dst": dst, "slot": slot, **kw}}


def setp(node, key, value):
    return {"method": "set", "params": {"node": node, "key": key, "value": value}}


# ----- checks ---------------------------------------------------------------------------------------------
# A check is (name, fn(res, ref)) where res / ref are the measured dicts for the task's output / reference.
def luma(res): return res["frame_stats"][0]["mean_luma"]
def rgb(res): return res["frame_stats"][0]["mean_rgb"]
def spread(res): f = res["frame_stats"][0]; return f["max_luma"] - f["min_luma"]
def aud(res): return res["audio_summary"]


def not_black(res, ref): return luma(res) > 0.02
def brighter(res, ref): return luma(res) > luma(ref) + 0.01
def darker(res, ref): return luma(res) < luma(ref) - 0.01
def smoother(res, ref): return spread(res) < spread(ref) * 0.92
def reddish(res, ref): r, g, b = rgb(res); return r > 0.25 and r > 2 * g and r > 2 * b
def bluish(res, ref): r, g, b = rgb(res); return b > 0.2 and b > 1.5 * r
def differs(res, ref): return abs(luma(res) - luma(ref)) > 0.005 or any(abs(a - b) > 0.01 for a, b in zip(rgb(res), rgb(ref)))
def not_silent(res, ref): return aud(res)["silence_ratio"] < 0.5 and aud(res)["sample_peak"] > 0.01
def no_clip(res, ref): return aud(res)["clipped_frames"] == 0 and aud(res)["non_finite_frames"] == 0
def quieter(res, ref): return aud(res)["integrated_lufs"] < aud(ref)["integrated_lufs"] - 3
def band(lo, hi): return lambda res, ref: lo <= aud(res)["loudest_band_hz"] <= hi
def onsets(n): return lambda res, ref: aud(res)["onset_count_estimate"] >= n
def loud_range(lo, hi): return lambda res, ref: lo <= aud(res)["integrated_lufs"] <= hi


def T(id, group, calls, checks, kind="frame", at=0.5, ref=None, base=None, bpm=None, expect_fail=False, dur=4, expect_msg=""):
    # kind "edit": no render, the checks read the edit result itself (res = the --edit JSON).
    return dict(id=id, group=group, calls=calls, checks=checks, kind=kind, at=at, ref=ref,
                base=base or (BASE_AUDIO if kind == "audio" else BASE), bpm=bpm, expect_fail=expect_fail, dur=dur, expect_msg=expect_msg)


ASSET_PNG = os.path.join(ROOT, "art", "brand", "3d", "renders", "brand_ball.png")
ASSET_GLB = os.path.join(ROOT, "art", "brand", "3d", "brand_ball.glb")
ASSET_KICK = os.path.join(ROOT, "assets", "drumkits", "infinite-basic", "01-kick.wav")
RED = [1, 0.1, 0.1, 1]
circle = [add("Circle", "c", fillColor=RED), con("c", "out")]

TASKS = [
    # ---- 2D: what people do in Photoshop / Affinity ----
    T("2d-shape", "2d", circle, [("not black", not_black), ("red", reddish)]),
    T("2d-blur", "2d", [add("Noise", "n"), add("gaussianblur", "b", uRadius=14), con("n", "b"), con("b", "out")],
      [("smoother than unblurred", smoother)], ref=[add("Noise", "n"), con("n", "out")]),
    T("2d-brighten", "2d", [add("Ramp", "r"), add("color adjustments", "ca", uBrightness=0.4), con("r", "ca"), con("ca", "out")],
      [("brighter", brighter)], ref=[add("Ramp", "r"), con("r", "out")]),
    T("2d-vignette", "2d", [add("Noise", "n", brightness=0.3), add("vignette", "v", uAmount=1.0), con("n", "v"), con("v", "out")],
      [("darker", darker)], ref=[add("Noise", "n", brightness=0.3), con("n", "out")]),
    T("2d-text", "2d", [add("Text", "t", text="HELLO", fontSize=200), con("t", "out")], [("not black", not_black)]),
    T("2d-invert", "2d", circle[:1] + [add("invert", "i"), con("c", "i"), con("i", "out")],
      [("brighter than source", brighter)], ref=circle),
    T("2d-blend-layers", "2d", [add("Circle", "a", fillColor=RED), add("Rectangle", "b", fillColor=[0.1, 0.1, 1, 1]),
                                 add("Blend", "m"), con("a", "m", 0), con("b", "m", 1), con("m", "out")],
      [("not black", not_black)]),
    T("2d-chain-4", "2d", [add("Noise", "n"), add("gaussianblur", "b"), add("color adjustments", "ca", uSaturation=0.5),
                           add("vignette", "v"), con("n", "b"), con("b", "ca"), con("ca", "v"), con("v", "out")],
      [("not black", not_black)]),
    T("2d-mod-animates", "2d", [add("Noise", "n"), add("gaussianblur", "b"), add("LFO", "l", rateBeats=1),
                                 con("n", "b"), con("b", "out"),
                                 {"method": "mod", "params": {"src": "l", "dst": "b", "key": "uRadius", "depth": 1.0}}],
      [("renders", not_black)]),
    T("2d-bypass", "2d", [add("Noise", "n"), add("gaussianblur", "b", uRadius=14), con("n", "b"), con("b", "out"),
                          {"method": "bypass", "params": {"node": "b", "on": True}}],
      [("bypassed blur = unblurred", lambda res, ref: abs(spread(res) - spread(ref)) < 0.05)],
      ref=[add("Noise", "n"), con("n", "out")]),
    T("2d-retarget", "2d", circle + [add("Circle", "d", fillColor=[0.1, 0.1, 1, 1]), con("d", "out")],
      [("rewire: out now blue", bluish)]),
    # ---- 3D: what people do in Blender ----
    T("3d-sphere-lit", "3d", [add("Sphere", "s"), add("Render 3D", "r"), add("Camera", "cam"), add("Light", "li"),
                              con("s", "r", 0), con("cam", "r", 4), con("li", "r", 5), con("r", "out")],
      [("not black", not_black)]),
    T("3d-camera-verb", "3d", [add("Sphere", "s"), add("Render 3D", "r"), con("s", "r", 0), con("r", "out"),
                               {"method": "camera", "params": {"azimuth": 30, "elevation": 20, "distance": 4}},
                               {"method": "light", "params": {"intensity": 2}}],
      [("not black", not_black)]),
    T("3d-material-red", "3d", [add("Sphere", "s"), add("Material", "m", color=[1, 0.05, 0.05, 1], roughness=0.5),
                                add("Render 3D", "r"), add("Light", "li"), con("s", "m", 0), con("m", "r", 0),
                                con("li", "r", 5), con("r", "out")],
      [("red sphere", lambda res, ref: rgb(res)[0] > 1.5 * rgb(res)[2] and luma(res) > 0.01)]),
    T("3d-camera-orbit", "3d", [add("Cube", "s"), add("Camera", "cam"), add("Render 3D", "r"), add("Light", "li"),
                                con("s", "r", 0), con("cam", "r", 4), con("li", "r", 5), con("r", "out"),
                                {"method": "camera", "params": {"azimuth": 80, "elevation": 10, "distance": 3}}],
      [("view changed vs default", differs)],
      ref=[add("Cube", "s"), add("Camera", "cam"), add("Render 3D", "r"), add("Light", "li"),
           con("s", "r", 0), con("cam", "r", 4), con("li", "r", 5), con("r", "out")]),
    T("3d-place", "3d", [add("Cube", "a"), add("Cube", "b"), add("Render 3D", "r"), add("Light", "li"),
                         con("a", "r", 0), con("b", "r", 1), con("li", "r", 5), con("r", "out"),
                         {"method": "place", "params": {"node": "b", "at": [2, 0, 0]}}],
      [("two cubes differ from one", differs)],
      ref=[add("Cube", "a"), add("Render 3D", "r"), add("Light", "li"), con("a", "r", 0), con("li", "r", 5), con("r", "out")]),
    T("3d-torus-knot", "3d", [add("Torus Knot", "k"), add("Render 3D", "r"), add("Light", "li"),
                              con("k", "r", 0), con("li", "r", 5), con("r", "out")], [("not black", not_black)]),
    T("3d-ground-and-object", "3d", [add("Plane", "g"), add("Sphere", "s"), add("Render 3D", "r"), add("Light", "li"),
                                     con("g", "r", 0), con("s", "r", 1), con("li", "r", 5), con("r", "out"),
                                     {"method": "place", "params": {"node": "s", "at": [0, 1, 0]}}],
      [("not black", not_black)]),
    T("3d-two-lights-brighter", "3d", [add("Sphere", "s"), add("Render 3D", "r"), add("Light", "l1"), add("Light", "l2"),
                                       con("s", "r", 0), con("l1", "r", 5), con("l2", "r", 6), con("r", "out")],
      [("brighter than one light", brighter)],
      ref=[add("Sphere", "s"), add("Render 3D", "r"), add("Light", "l1"), con("s", "r", 0), con("l1", "r", 5), con("r", "out")]),
    # ---- audio: what people do in Ableton / Bitwig ----
    T("au-osc-tone", "audio", [add("Oscillator", "o", frequency=440, volume=0.5), add("Audio Out", "ao2"), con("o", "aout")],
      [("audible", not_silent), ("pitch near 440", band(380, 500)), ("no clipping", no_clip)], kind="audio"),
    T("au-gain-down", "audio", [add("Oscillator", "o", frequency=440, volume=0.5), add("Gain", "g", gainDb=-12),
                                con("o", "g"), con("g", "aout")],
      [("quieter than ref", quieter)], kind="audio", ref=[add("Oscillator", "o", frequency=440, volume=0.5), con("o", "aout")]),
    T("au-sequence-synth", "audio", [add("Note Sequencer", "sq", steps=4), add("Analog", "an"), con("sq", "an"), con("an", "aout")],
      [("audible", not_silent), ("has onsets", onsets(2))], kind="audio", bpm=120, dur=6),
    T("au-fx-chain-no-clip", "audio", [add("Oscillator", "o", frequency=220, volume=0.9), add("Reverb", "rv"), add("EQ", "eq"),
                                       add("Limiter", "lm"), con("o", "rv"), con("rv", "eq"), con("eq", "lm"), con("lm", "aout")],
      [("audible", not_silent), ("no clipping", no_clip)], kind="audio"),
    T("au-delay", "audio", [add("Oscillator", "o", frequency=330, volume=0.4), add("Delay", "d", mix=0.5), con("o", "d"), con("d", "aout")],
      [("audible", not_silent), ("no clipping", no_clip)], kind="audio"),
    T("au-mixer-two", "audio", [add("Oscillator", "o1", frequency=220, volume=0.4), add("Oscillator", "o2", frequency=330, volume=0.4),
                                add("Mixer", "mx"), con("o1", "mx", 0), con("o2", "mx", 1), con("mx", "aout")],
      [("audible", not_silent), ("no clipping", no_clip)], kind="audio"),
    T("au-lfo-filter", "audio", [add("Oscillator", "o", frequency=110, volume=0.5, waveform=1), add("Audio Filter", "f", type=0, freq=800),
                                 add("LFO", "l", rateBeats=1), con("o", "f"), con("f", "aout"),
                                 {"method": "mod", "params": {"src": "l", "dst": "f", "key": "freq", "depth": 0.5}}],
      [("audible", not_silent), ("no clipping", no_clip)], kind="audio"),
    T("au-arp", "audio", [add("Note Sequencer", "sq", steps=2), add("Arpeggiator", "ar"), add("Analog", "an"),
                          con("sq", "ar"), con("ar", "an"), con("an", "aout")],
      [("audible", not_silent), ("many onsets", onsets(4))], kind="audio", bpm=120, dur=6),
    T("au-fm", "audio", [add("FM", "f"), add("Note Sequencer", "sq", steps=4), con("sq", "f"), con("f", "aout")],
      [("audible", not_silent), ("no clipping", no_clip)], kind="audio", bpm=100, dur=5),
    T("au-compress", "audio", [add("Oscillator", "o", frequency=220, volume=0.9), add("Dynamics", "dy", threshold=-24, ratio=8),
                               con("o", "dy"), con("dy", "aout")],
      [("compressed is quieter", quieter)], kind="audio",
      ref=[add("Oscillator", "o", frequency=220, volume=0.9), con("o", "aout")]),
    # ---- harder: layer documents, expressions, groups, undo, the timeline ----
    T("2d-layers-doc", "2d", [add("Scene 2D", "sc"), con("sc", "out"),
                              {"method": "view2d", "params": {"op": "apply", "calls": [
                                  {"op": "add", "kind": "fill"},
                                  {"op": "set", "layer": -1, "values": {"name": "red", "color": [1, 0, 0]}}]}}],
      [("red fill shows", reddish)]),
    T("2d-expr-animates", "2d", [add("Circle", "c", fillColor=RED), con("c", "out"),
                                 {"method": "expr", "params": {"node": "c", "key": "sizeX", "expr": "0.2+0.1*sin(t*6)"}}],
      [("not black", not_black)]),
    T("rb-undo-refused-in-batch", "robust", [add("Circle", "c"), {"method": "undo", "params": {}}], [], expect_fail=True),
    T("rb-expr-unknown-key-helpful", "robust", [add("Circle", "c"), {"method": "expr", "params": {"node": "c", "key": "size", "expr": "0.2"}}],
      [], expect_fail=True, expect_msg="sizeX"),
    T("2d-duplicate-wire", "2d", [add("Circle", "c", fillColor=RED), add("Circle", "d", fillColor=RED, posX=0.3),
                                  add("Blend", "m"), con("c", "m", 0), con("d", "m", 1), con("m", "out"),
                                  {"method": "disconnect", "params": {"dst": "m", "slot": 1}}, con("c", "m", 1)],
      [("not black", not_black)]),
    T("au-timeline-midi", "audio", [add("Analog", "an"), con("an", "aout"),
                                    {"method": "timeline", "params": {"noun": "track", "action": "add", "args": ["midi", "Lead"]}}],
      [("track made", lambda res, ref: any("id" in r for r in res.get("results", [])))], kind="edit", base=BASE_AUDIO),
    T("au-tempo-and-notes", "audio", [add("Note Sequencer", "sq", steps=4), add("Analog", "an"), con("sq", "an"), con("an", "aout"),
                                      {"method": "transport", "params": {"action": "tempo", "bpm": 90}}],
      [("audible", not_silent)], kind="audio", bpm=90, dur=6),
    # ---- real files: an image to retouch, a model to light, a sample to play ----
    T("2d-image-retouch", "2d", [add("Image Source", "im", path=ASSET_PNG), add("color adjustments", "ca", uSaturation=0.2),
                                 add("vignette", "v"), con("im", "ca"), con("ca", "v"), con("v", "out")],
      [("not black", not_black)]),
    T("2d-image-threshold", "2d", [add("Image Source", "im", path=ASSET_PNG), add("threshold", "th"), con("im", "th"), con("th", "out")],
      [("not black", not_black)]),
    T("3d-import-model", "3d", [add("Model 3D", "m", path=ASSET_GLB), add("Render 3D", "r"), add("Light", "li"),
                                con("m", "r", 0), con("li", "r", 5), con("r", "out")],
      [("model visible", not_black)]),
    T("3d-textured-sphere", "3d", [add("Sphere", "s"), add("Noise", "n"), add("Material", "m"), con("n", "m", 1), con("s", "m", 0),
                                   add("Render 3D", "r"), add("Light", "li"), con("m", "r", 0), con("li", "r", 5), con("r", "out")],
      [("not black", not_black)]),
    T("au-sampler-kick", "audio", [add("Sampler", "sa", path=ASSET_KICK), add("Note Sequencer", "sq", steps=4), con("sq", "sa"), con("sa", "aout")],
      [("audible", not_silent), ("has onsets", onsets(2))], kind="audio", bpm=120, dur=6),
    T("au-drum-lane", "audio", [add("Drum Sequencer", "dr", lane0_path=ASSET_KICK, **{f"lane0_step{i}": 1 for i in range(0, 32, 4)}), con("dr", "aout")],
      [("audible", not_silent)], kind="audio", bpm=120, dur=6),
    # ---- robustness: what an agent gets wrong ----
    T("rb-clamp-reported", "robust", [add("Noise", "n"), add("gaussianblur", "b", uRadius=9999), con("n", "b"), con("b", "out")],
      [("result says the value was clamped", lambda res, ref: any("clamped" in r for r in res.get("results", [])))], kind="edit"),
    T("rb-no-stale-warning", "robust", circle, [("no warning about the Output the edit wired",
                                                  lambda res, ref: not any(w["code"] == "W_OUTPUT_EMPTY" for w in res.get("warnings", [])))],
      kind="edit"),
    T("rb-bad-ref-atomic", "robust", [add("Circle", "c"), con("c", "nope")], [], expect_fail=True),
    T("rb-unknown-type", "robust", [add("Gaussian Blurr", "b")], [], expect_fail=True),
    T("rb-bad-key", "robust", [add("Circle", "c"), setp("c", "noSuchKey", 1)], [], expect_fail=True),
]


# ----- runner ---------------------------------------------------------------------------------------------
def run(cmd, timeout=240):
    t0 = time.time()
    try:
        p = subprocess.run(cmd, capture_output=True, text=True, timeout=timeout, errors="replace")
    except subprocess.TimeoutExpired:
        return 124, {}, time.time() - t0
    out = (p.stdout or "").strip().splitlines()
    try:
        j = json.loads(out[-1]) if out else {}
    except ValueError:
        j = {}
    return p.returncode, j, time.time() - t0


def build_and_measure(binp, work, task, calls, tag):
    d = os.path.join(work, task["id"]); os.makedirs(d, exist_ok=True)
    base = os.path.join(d, "base.inf"); open(base, "w").write(task["base"])
    cf = os.path.join(d, tag + ".calls.json"); json.dump(calls, open(cf, "w"))
    out = os.path.join(d, tag + ".inf")
    rc, j, _ = run([binp, "--edit", base, cf, out])
    if rc != 0:
        return rc, j, None
    if task["kind"] == "edit":
        return 0, j, j
    if task["kind"] == "frame":
        rc2, m, _ = run([binp, "--frame", out, str(task["at"]), os.path.join(d, tag + ".png")])
    else:
        cmd = [binp, "--audio-summary", out, os.path.join(d, tag + ".json"), "--duration", str(task["dur"])]
        if task["bpm"]: cmd += ["--bpm", str(task["bpm"])]
        rc2, m, _ = run(cmd)
    if rc2 != 0 or not m.get("ok"):
        return rc2, m, None
    return 0, j, m


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--bin", default=os.environ.get("INFINITE_BIN", DEFAULT_BIN))
    ap.add_argument("--only", default="")
    ap.add_argument("--group", default="")
    ap.add_argument("--out", default=os.path.join(ROOT, "build", "task-bench"))
    ap.add_argument("--json", default="")
    a = ap.parse_args()
    only = set(filter(None, a.only.split(",")))
    work = os.path.abspath(a.out); os.makedirs(work, exist_ok=True)
    results, fails = [], 0
    for t in TASKS:
        if (only and t["id"] not in only) or (a.group and t["group"] != a.group):
            continue
        t0 = time.time(); why = ""
        rc, j, m = build_and_measure(a.bin, work, t, t["calls"], "main")
        if t["expect_fail"]:
            ok = rc == 3 and j.get("errors", [{}])[0].get("code") == "E_EDIT" and not os.path.exists(os.path.join(work, t["id"], "main.inf"))
            if ok and t["expect_msg"]:
                msg = " ".join(e.get("message", "") for e in j.get("errors", []))
                ok = t["expect_msg"] in msg
                why = "" if ok else f"refusal does not say '{t['expect_msg']}': {msg[:100]}"
            else:
                why = "" if ok else f"expected E_EDIT refusal with nothing written, got rc={rc}"
        elif m is None:
            ok = False
            why = f"rc={rc} " + "; ".join(f"{e.get('code')}: {e.get('message')}" for e in (j.get("errors") or [])[:2])
        else:
            ref = None
            if t["ref"] is not None:
                rrc, rj, ref = build_and_measure(a.bin, work, t, t["ref"], "ref")
                if ref is None:
                    ok = False; why = f"reference failed rc={rrc}"
            ok = not why
            for name, fn in t["checks"] if ok else []:
                try:
                    good = fn(m, ref)
                except Exception as e:  # missing key = a failed check, not a crash of the bench
                    good, name = False, f"{name} ({type(e).__name__}: {e})"
                if not good:
                    ok = False; why = "check failed: " + name; break
        fails += not ok
        results.append(dict(id=t["id"], group=t["group"], ok=ok, why=why, secs=round(time.time() - t0, 1)))
        print(f"{'PASS' if ok else 'FAIL'} {t['id']:<26} {why}", flush=True)
        if not ok:
            print(f"HUNT lane=agent-task status=FAIL sig=- kind=task repro={os.path.relpath(os.path.join(work, t['id']), ROOT)} "
                  f"seed=0 secs={results[-1]['secs']} task={t['id']} why={why.replace(' ', '_')[:120]}")
    n = len(results)
    print(f"# task_bench: {n - fails}/{n} tasks complete correctly")
    for g in ("2d", "3d", "audio", "robust"):
        gr = [r for r in results if r["group"] == g]
        if gr: print(f"#   {g}: {sum(r['ok'] for r in gr)}/{len(gr)}")
    if a.json:
        json.dump(results, open(a.json, "w"), indent=1)
    sys.exit(1 if fails else 0)


if __name__ == "__main__":
    main()
