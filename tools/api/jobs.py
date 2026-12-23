#!/usr/bin/env python3
"""The other half of the ruler: 40 everyday jobs across every department and 20 broken patches.

  tools/api/jobs.py [--bin PATH] [--only id,id] [--write]     run on Infinite, no window
  tools/api/jobs.py --blender                                 the 3D jobs again, on Blender headless with Python

A job is a list of commands and a check on the result (a frame, the sound, or what the last command answered).
Some jobs use commands that are not built yet: they fail until the step that builds them, which is the point.
A broken patch passes when `why` on its last node names the node at fault and the right reason code.
Scores are stored in tools/api/jobs_baseline.json with --write."""
import argparse, json, os, pathlib, subprocess, sys, tempfile, time

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools/ai-engine"))
from task_bench import (T, TASKS, ASSET_KICK, BASE, BASE_AUDIO, RED, add, con, setp, build_and_measure, not_black,
                        not_silent)

BASELINE = ROOT / "tools/api/jobs_baseline.json"
BLENDER = "/Applications/Blender.app/Contents/MacOS/Blender"


def call(method, **p):
    return {"method": method, "params": p}


def last(fn):
    """A check on the answer of the last command."""
    return [("answer", lambda res, ref: fn(res["results"][-1]))]


SCENE = [add("Cube", "a"), add("Sphere", "b"), add("Render 3D", "r"), add("Light", "li"), con("a", "r", 0), con("li", "r", 5),
         con("r", "out")]
WAVE = "sin(uv.x * 40. * amount)"

# 24 jobs the task bench already describes, one per kind of work, under their department.
REUSED = {
    "2d-shape": "nodes", "2d-retarget": "nodes", "2d-bypass": "nodes", "2d-mod-animates": "modulation",
    "2d-expr-animates": "modulation", "2d-text": "view2d", "2d-blend-layers": "view2d", "2d-layers-doc": "view2d",
    "2d-image-retouch": "view2d", "3d-sphere-lit": "render", "3d-camera-orbit": "scene3d", "3d-place": "scene3d",
    "3d-ground-and-object": "scene3d", "3d-material-red": "materials", "3d-textured-sphere": "materials",
    "3d-import-model": "mesh", "au-sequence-synth": "instruments", "au-fx-chain-no-clip": "mixer",
    "au-mixer-two": "mixer", "au-timeline-midi": "pianoroll", "au-tempo-and-notes": "timeline",
    "au-drum-lane": "drums", "au-sampler-kick": "instruments", "au-lfo-filter": "modulation",
}

NEW = [
    ("field", T("field-check", "api", [call("field.check", kind="pixel", code="vec3(uv.x, uv.y, )")], last(
        lambda r: not r["ok"] and r["errors"][0]["line"] == 1 and r["errors"][0]["column"] > 0), kind="edit")),
    ("field", T("field-controls", "api", [call("field.controls", kind="pixel", code=WAVE)], last(
        lambda r: [c["name"] for c in r["controls"]] == ["amount"]), kind="edit")),
    ("field", T("field-probe", "api", [call("field.probe", kind="signal", code="0.5 + 0.25 * 2", at=[0, 1])], last(
        lambda r: all(abs(v - 1) < 1e-4 for v in r["values"])), kind="edit")),
    ("field", T("field-docs", "api", [call("field.docs", name="noise")], last(
        lambda r: r["signature"] and r["domains"] and r["example"]), kind="edit")),
    ("mesh", T("mesh-read", "api", [add("Cube", "a"), call("mesh.read", node="a", what="summary")], last(
        lambda r: r["faces"] > 0 and r["closed"]), kind="edit")),
    ("mesh", T("mesh-select-up", "api", [add("Cube", "a"), call("mesh.select", node="a", rule="normal.y > 0.9")], last(
        lambda r: r["count"] > 0 and r["count"] < r["of"]), kind="edit")),
    ("mesh", T("mesh-export", "api", [add("Cube", "a"), call("mesh.export", node="a", path="$TMPDIR/api_job.glb")], last(
        lambda r: r["bytes"] > 500), kind="edit")),
    ("scene3d", T("scene-list", "api", SCENE + [call("scene.list", node="r")], last(
        lambda r: len(r["objects"]) == 1 and len(r["objects"][0]["size"]) == 3), kind="edit")),
    ("animation", T("key-and-read", "api", SCENE + [add("Transform", "mv"), con("a", "mv", 0), call("keys.set", node="mv", key="offsetX", at=0, value=0),
        call("keys.set", node="mv", key="offsetX", at=4, value=2), call("keys.value", node="mv", key="offsetX", at=2)], last(
        lambda r: abs(r["value"] - 1) < 0.3), kind="edit")),
    ("simulation", T("sim-read", "api", [add("Cube", "a"), add("Cloth", "c"), con("a", "c", 0),
        call("sim.read", node="c", at=1.0)], last(lambda r: r["points"] > 0 and r["max_speed"] > 0), kind="edit")),
    ("analysis", T("measure-sound", "api", [add("Oscillator", "o", frequency=440, volume=0.5), con("o", "aout"),
        call("measure.audio", node="o", seconds=1)], last(lambda r: abs(r["pitch_hz"] - 440) < 5), kind="edit", base=BASE_AUDIO)),
    ("curves", T("curve-read", "api", [add("Circle", "c"), add("LFO", "l"), call("mod", src="l", dst="c", key="sizeX"),
        call("curve.get", dst="c", key="sizeX")], last(lambda r: len(r["points"]) >= 2), kind="edit")),
    ("performance", T("perf-knob", "api", [add("Circle", "c"), call("perf", action="add", args=["knob"], fields={"name": "Size"}),
        call("perf", action="get")], last(lambda r: "Size" in json.dumps(r)), kind="edit")),
    ("session", T("session-launch", "api", [add("Analog", "an"), call("timeline", noun="track", action="add", args=["audio"]),
        call("session", action="record", args=["off"])], [("applied", lambda res, ref: True)], kind="edit")),
    ("files", T("find-sample", "api", [call("library.search", text="kick", kind="sample")], last(
        lambda r: len(r["items"]) > 0), kind="edit")),
    ("window", T("api-index", "api", [call("api")], last(lambda r: len(r["areas"]) >= 10), kind="edit")),
]


def broken():
    """(id, base, calls that build the broken patch, node asked about, node at fault, reason code)"""
    out, aout = BASE, BASE_AUDIO
    tone = [add("Oscillator", "o", frequency=440, volume=0.5)]
    scene = SCENE[:-1]
    return [
        ("no-input", out, [add("Circle", "c")], "out", "out", "not_connected"),
        ("bypassed-effect", out, [add("Noise", "n"), add("invert", "i"), con("n", "i"), con("i", "out"),
            call("bypass", node="i", on=True)], "out", "i", "bypassed"),
        ("zero-opacity", out, [add("Circle", "c", fillOpacity=0), con("c", "out")], "out", "c", "transparent"),
        ("tiny-shape", out, [add("Circle", "c", sizeX=0, sizeY=0), con("c", "out")], "out", "c", "zero_size"),
        ("off-canvas", out, [add("Circle", "c", posX=5), con("c", "out")], "out", "c", "outside_frame"),
        ("missing-image", out, [add("Image Source", "im", path="/nowhere/a.png"), con("im", "out")], "out", "im", "file_missing"),
        ("black-by-brightness", out, [add("Noise", "n"), add("color adjustments", "ca", uSlopeR=0, uSlopeG=0, uSlopeB=0), con("n", "ca"),
            con("ca", "out")], "out", "ca", "turns_black"),
        ("field-error", out, [add("Field Pixel", "f", code="vec3(uv.x, )"), con("f", "out")], "out", "f", "code_error"),
        ("no-light", out, [add("Cube", "a"), add("Render 3D", "r"), con("a", "r", 0), con("r", "out"),
            setp("r", "envIntensity", 0)], "out", "r", "no_light"),
        ("camera-away", out, scene + [con("r", "out"), add("Camera", "cam", targetX=50), con("cam", "r", 4)],
            "out", "cam", "nothing_in_view"),
        ("no-geometry", out, [add("Render 3D", "r"), con("r", "out")], "out", "r", "not_connected"),
        ("scale-zero", out, SCENE + [setp("a", "scaleX", 0), setp("a", "scaleY", 0), setp("a", "scaleZ", 0)], "out", "a", "zero_size"),
        ("light-off", out, SCENE + [setp("li", "intensity", 0), setp("r", "envIntensity", 0)], "out", "li", "no_light"),
        ("missing-model", out, [add("Model 3D", "m", path="/nowhere/a.glb"), add("Render 3D", "r"), con("m", "r", 0),
            con("r", "out")], "out", "m", "file_missing"),
        ("silent-volume", aout, [add("Oscillator", "o", frequency=440, volume=0), con("o", "aout")], "aout", "o", "silent"),
        ("gain-floor", aout, tone + [add("Gain", "g", gainDb=-96), con("o", "g"), con("g", "aout")], "aout", "g", "silent"),
        ("missing-sample", aout, [add("Sampler", "s", path="/nowhere/a.wav"), con("s", "aout")], "aout", "s", "file_missing"),
        ("synth-no-notes", aout, [add("Piano", "an"), con("an", "aout")], "aout", "an", "no_notes"),
        ("filter-closed", aout, tone + [add("Audio Filter", "f", type=2, freq=20), con("o", "f"), con("f", "aout")],
            "aout", "f", "turns_silent"),
        ("audio-unwired", aout, tone, "aout", "aout", "not_connected"),
    ]


def run_job(binp, work, t):
    t0 = time.time()
    calls = json.loads(json.dumps(t["calls"]).replace("$TMPDIR", str(work)))
    rc, j, m = build_and_measure(binp, work, t, calls, "main")
    if m is None:
        why = "; ".join(str(e.get("message")) for e in (j.get("errors") or [])[:1]) or f"exit {rc}"
        return False, why, time.time() - t0
    ref = build_and_measure(binp, work, t, t["ref"], "ref")[2] if t["ref"] is not None else None
    for name, fn in t["checks"]:
        try:
            good = fn(m, ref)
        except Exception as e:
            good, name = False, f"{name} ({type(e).__name__}: {e})"
        if not good:
            return False, "check: " + name, time.time() - t0
    return True, "", time.time() - t0


# The 3D jobs a second time, as an agent has to write them for Blender.
PRE = """import bpy, bmesh, math, mathutils
bpy.ops.wm.read_factory_settings(use_empty=True)
S = bpy.context.scene
def show(path):
    S.render.resolution_x = 640; S.render.resolution_y = 360; S.render.filepath = path
    if S.camera is None:
        c = bpy.data.objects.new('cam', bpy.data.cameras.new('cam')); S.collection.objects.link(c); c.location = (4, -5, 3)
        c.rotation_euler = (mathutils.Vector((0, 0, 0)) - c.location).to_track_quat('-Z', 'Y').to_euler(); S.camera = c
    bpy.ops.render.render(write_still=True)
    im = bpy.data.images.load(path); p = im.pixels[:]; print('LUMA', sum(p[0::4]) / (len(p) / 4)); assert max(p[0::4]) > 0.02
def light():
    l = bpy.data.objects.new('l', bpy.data.lights.new('l', 'SUN')); l.data.energy = 3; S.collection.objects.link(l)
"""
IN_BLENDER = {
    "3d-sphere-lit": "bpy.ops.mesh.primitive_uv_sphere_add()\nlight()\nshow(OUT)",
    "3d-place": "bpy.ops.mesh.primitive_cube_add(location=(-1.5,0,0))\nbpy.ops.mesh.primitive_cube_add(location=(1.5,0,0))\n"
                "light()\nshow(OUT)",
    "3d-ground-and-object": "bpy.ops.mesh.primitive_plane_add(size=10)\nbpy.ops.mesh.primitive_uv_sphere_add(location=(0,0,1))\n"
                            "light()\nshow(OUT)",
    "3d-material-red": "bpy.ops.mesh.primitive_uv_sphere_add()\nm = bpy.data.materials.new('m'); m.use_nodes = True\n"
                       "b = next(n for n in m.node_tree.nodes if n.type == 'BSDF_PRINCIPLED')\n"
                       "b.inputs['Base Color'].default_value = (1, .05, .05, 1); b.inputs['Roughness'].default_value = .5\n"
                       "bpy.context.object.data.materials.append(m)\nlight()\nshow(OUT)",
    "mesh-read": "bpy.ops.mesh.primitive_cube_add()\nb = bmesh.new(); b.from_mesh(bpy.context.object.data)\n"
                 "assert len(b.faces) == 6 and all(e.is_manifold for e in b.edges)",
    "mesh-select-up": "bpy.ops.mesh.primitive_cube_add()\nb = bmesh.new(); b.from_mesh(bpy.context.object.data)\n"
                      "assert sum(f.normal.z > .9 for f in b.faces) == 1",
    "mesh-export": "bpy.ops.mesh.primitive_cube_add()\nbpy.ops.export_scene.gltf(filepath=OUT + '.glb')\n"
                   "import os; assert os.path.getsize(OUT + '.glb') > 500",
    "scene-list": "bpy.ops.mesh.primitive_cube_add()\nassert [tuple(o.dimensions) for o in S.objects] == [(2, 2, 2)]",
    "key-and-read": "bpy.ops.mesh.primitive_cube_add()\no = bpy.context.object\no.location.x = 0; o.keyframe_insert('location', frame=1)\n"
                    "o.location.x = 2; o.keyframe_insert('location', frame=97)\nS.frame_set(49)\nassert abs(o.location.x - 1) < .3",
    "sim-read": "bpy.ops.mesh.primitive_grid_add(x_subdivisions=20, y_subdivisions=20)\no = bpy.context.object\n"
                "o.modifiers.new('c', 'CLOTH')\nfor f in range(1, 25): S.frame_set(f)\n"
                "e = o.evaluated_get(bpy.context.evaluated_depsgraph_get())\nassert min(v.co.z for v in e.data.vertices) < -.1",
}


def blender(work):
    out = {}
    for id, code in IN_BLENDER.items():
        f = work / (id + ".py")
        f.write_text(PRE + f"OUT = {str(work / (id + '.png'))!r}\n" + code + "\nprint('JOB OK')\n")
        t0 = time.time()
        p = subprocess.run([BLENDER, "-b", "--factory-startup", "--python", str(f)], capture_output=True, text=True, timeout=180)
        ok = "JOB OK" in p.stdout
        out[id] = dict(ok=ok, secs=round(time.time() - t0, 2), lines=code.count("\n") + 1)
        print(f"{'PASS' if ok else 'FAIL'} blender {id:<24} {out[id]['secs']} s", flush=True)
    return out


def warm(binp):
    """Start `serve`, then time an edit followed by a second look at the picture."""
    t0 = time.time()
    p = subprocess.Popen([binp, "--cli", "serve"], stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True)
    line = ""
    while not line.startswith('{"') and p.poll() is None:
        line = p.stdout.readline()
    if not line.startswith('{"'):
        return {"error": f"serve ended with {p.returncode}"}
    out = {"start": round(time.time() - t0, 2)}
    env = dict(os.environ, INFINITE_SESSION=str(json.loads(line)["session"]))

    def cli(*args):
        t = time.time()
        r = subprocess.run([binp, "--cli", *args], env=env, capture_output=True, text=True, timeout=120)
        if r.returncode:
            raise SystemExit(f"warm {args[0]}: {r.stdout}{r.stderr}")
        return time.time() - t, json.loads(r.stdout or "{}")
    try:
        cli("call", "batch", json.dumps({"calls": SCENE[:-1] + [add("Output", "out"), con("r", "out")]}))
        cli("measure.picture", "node=out")
        t1, _ = cli("call", "set", json.dumps({"node": "a", "key": "posX", "value": 0.5}))
        t2, look = cli("measure.picture", "node=out")
        out.update(edit=round(t1, 2), look=round(t2, 2), edit_and_look=round(t1 + t2, 2))
    finally:
        subprocess.run([binp, "--cli", "call", "quit"], env=env, capture_output=True, timeout=30)
        p.wait(timeout=30)
    return out


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--bin", default=str(ROOT / "build-bench/Infinite.app/Contents/MacOS/Infinite"))
    ap.add_argument("--only", default="")
    ap.add_argument("--blender", action="store_true")
    ap.add_argument("--write", action="store_true")
    a = ap.parse_args()
    stored = json.loads(BASELINE.read_text()) if BASELINE.exists() else {}
    with tempfile.TemporaryDirectory() as d:
        work = pathlib.Path(d)
        if a.blender:
            stored["blender"] = blender(work)
        else:
            only = set(filter(None, a.only.split(",")))
            by_id = {t["id"]: t for t in TASKS}
            jobs = [(dept, by_id[i]) for i, dept in REUSED.items()] + NEW
            res, found = {}, {}
            for dept, t in jobs:
                if only and t["id"] not in only:
                    continue
                ok, why, secs = run_job(a.bin, work, t)
                res[t["id"]] = dict(dept=dept, ok=ok, secs=round(secs, 2))
                print(f"{'PASS' if ok else 'FAIL'} {dept:<12} {t['id']:<22} {why[:110]}", flush=True)
            for id, base, calls, ask, fault, code in broken():
                if only and id not in only:
                    continue
                t = T(id, "why", calls + [call("why", node=ask)], last(
                    lambda r, fault=fault, code=code: r["causes"][0]["id"] == fault and r["causes"][0]["code"] == code),
                    kind="edit", base=base)
                ok, why, secs = run_job(a.bin, work, t)
                found[id] = ok
                print(f"{'PASS' if ok else 'FAIL'} {'why':<12} {id:<22} {why[:110]}", flush=True)
            # Every recipe an agent is shown has to work as written.
            shown = json.loads(subprocess.run([a.bin, "--cli", "api", "recipes"], capture_output=True, text=True).stdout or "{}")
            recipes = {}
            for r in shown.get("recipes", []):
                if only and "recipe-" + r["name"] not in only:
                    continue
                full = json.loads(subprocess.run([a.bin, "--cli", "api", "recipes", r["name"]], capture_output=True, text=True).stdout)
                ok, why, secs = run_job(a.bin, work, T("recipe-" + r["name"], "api", full["calls"], last(lambda _: True), kind="edit", base="# empty\n"))
                recipes[r["name"]] = ok
                print(f"{'PASS' if ok else 'FAIL'} {'recipe':<12} {r['name']:<22} {why[:110]}", flush=True)
            if recipes:
                print(f"# recipes {sum(recipes.values())} of {len(recipes)}")
            if not only:
                stored["recipes"] = recipes
                stored["warm"] = warm(a.bin)
                print("# warm session", stored["warm"])
            print(f"# jobs {sum(r['ok'] for r in res.values())} of {len(res)}, broken patches {sum(found.values())} of {len(found)}")
            stored["infinite"], stored["broken"] = res, found
        if a.write:
            BASELINE.write_text(json.dumps(stored, indent=1) + "\n")
    return 0


if __name__ == "__main__":
    sys.exit(main())
