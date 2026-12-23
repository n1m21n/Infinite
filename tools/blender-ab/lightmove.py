#!/usr/bin/env python3
"""The moving-light ruler (plan 3d-goals, B0). Runs INFINITE_LIGHTMOVETEST, scores its pictures, prints one table.

  lightmove.py run     [cases] [--truth] [--width 640]   live pictures; --truth adds the path traced ones (slow)
  lightmove.py blender [cases]                            the same rooms at rest and halfway, in Cycles and EEVEE
  lightmove.py table   [cases]                            FLIP against Cycles, or our own path tracer without it
  lightmove.py sheet   [cases]                            one picture: off / on / reference, halfway and after 1 s

settle = frames until within 5 % of the resting look; lag = distance from the finished picture halfway through the move,
as a share of the whole change; flicker = how much a still pixel moves at rest.
"""
import argparse
import json
import os
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(os.path.dirname(HERE))
OUT = os.path.expanduser("~/.cache/infinite-sweep/lightmove")
BIN = os.environ.get("INFINITE_BIN", os.path.join(REPO, "build-bench/Infinite.app/Contents/MacOS/Infinite"))
BLENDER = os.environ.get("BLENDER", "/Applications/Blender.app/Contents/MacOS/Blender")
CASES = ["still", "lamp_off", "door_open", "wall_moves", "ball_rolls", "camera_turns"]
RESULTS = os.path.join(OUT, "results.json")


def path(name):
    return os.path.join(OUT, name + ".ppm")


def run(a):
    env = dict(os.environ, INFINITE_LIGHTMOVETEST=OUT, INFINITE_LIGHTMOVE_ONLY=",".join(a.cases), INFINITE_LIGHTMOVE_WIDTH=str(a.width))
    if a.truth:
        env["INFINITE_LIGHTMOVE_TRUTH"] = "1"
    r = subprocess.run([BIN], env=env, capture_output=True, text=True, timeout=3000)
    rows = [json.loads(l[10:]) for l in r.stdout.splitlines() if l.startswith("LIGHTMOVE ")]
    if "LIGHTMOVETEST PASS" not in r.stdout:
        print((r.stdout + r.stderr)[-2500:])
    old = json.load(open(RESULTS)) if os.path.exists(RESULTS) else {}
    old.update({"%s_%d" % (x["case"], x["follow"]): x for x in rows})
    json.dump(old, open(RESULTS, "w"), indent=1)


def flip(ref, img):
    import flip_evaluator as F
    import numpy as np
    from PIL import Image
    if not (os.path.exists(ref) and os.path.exists(img)):
        return None
    # A reference made at another width is brought to the picture's size.
    test = Image.open(img).convert("RGB")
    good = Image.open(ref).convert("RGB")
    if good.size != test.size:
        good = good.resize(test.size, Image.BOX if good.width > test.width else Image.BICUBIC)
    load = lambda i: np.asarray(i, dtype=np.float32) / 255.0  # noqa: E731
    return float(F.evaluate(load(good), load(test), "LDR")[1])


def truth(case, half):
    names = ["%s_cycles%s" % (case, "_mid" if half else ""), "%s_truth%s" % (case, "_mid" if half else "")]
    return next((path(n) for n in names if os.path.exists(path(n))), path(names[1]))


def table(a):
    res = json.load(open(RESULTS))
    show = lambda v: "    -" if v is None else "%.3f" % v  # noqa: E731
    print("%-13s %-6s %6s %6s %8s %6s | %s" % ("case", "follow", "settle", "lag", "flicker", "ms", "FLIP middle, at the end, 0.25 s, 1 s, at rest"))
    for c in a.cases:
        for f in (0, 1):
            x = res.get("%s_%d" % (c, f))
            if not x:
                continue
            t = "%s_%s" % (c, "on" if f else "off")
            flips = [flip(truth(c, True), path(t + "_mid"))] + [flip(truth(c, False), path(t + s)) for s in ("_f0", "_f15", "_f60", "_rest")]
            print("%-13s %-6s %6s %6.3f %8.5f %6.2f | %s" % (c, "on" if f else "off", x["settle"], x["lag"], x["flicker"], x["ms"], "  ".join(map(show, flips))))
        extra = [("our path tracer", "truth"), ("EEVEE", "eevee")]
        for label, tag in extra:
            e = [flip(path("%s_cycles_mid" % c), path("%s_%s_mid" % (c, tag))), flip(path("%s_cycles" % c), path("%s_%s" % (c, tag)))]
            if e[1] is not None:
                print("%-13s   %s against Cycles: middle %s, end %s" % ("", label, show(e[0]), show(e[1])))


def sheet(a):
    from PIL import Image
    for c in a.cases:
        cols = [("mid", True), ("f0", False), ("f15", False), ("f60", False)]
        rows = [[path("%s_off_%s" % (c, n)) for n, _ in cols], [path("%s_on_%s" % (c, n)) for n, _ in cols], [truth(c, h) for _, h in cols]]
        first = next((Image.open(p) for r in rows for p in r if os.path.exists(p)), None)
        if first is None:
            continue
        w, h = first.size
        im = Image.new("RGB", (w * len(cols), h * 3))
        for y, r in enumerate(rows):
            for x, p in enumerate(r):
                if os.path.exists(p):
                    im.paste(Image.open(p).convert("RGB").resize((w, h)), (x * w, y * h))
        out = os.path.join(OUT, "sheet_%s.jpg" % c)
        im.resize((im.width // 2, im.height // 2)).save(out, quality=90)
        print(out)


def blender(a):
    """Runs this file again inside Blender; the pictures come back as png and are kept as ppm like the others."""
    from PIL import Image
    r = subprocess.run([BLENDER, "-b", "--factory-startup", "--python", os.path.abspath(__file__), "--", OUT, str(a.width)] + a.cases,
                       capture_output=True, text=True, timeout=3000)
    done = [l.split()[1] for l in r.stdout.splitlines() if l.startswith("ROOMDONE")]
    if not done:
        sys.exit((r.stdout + r.stderr)[-2500:])
    for p in done:
        Image.open(p).convert("RGB").save(p[:-4] + ".ppm")
        os.remove(p)
    print("\n".join(l for l in r.stdout.splitlines() if l.startswith("ROOMTIME")))


def inside_blender():
    """The rooms of LightMoveTest.cpp: its y up and -z ahead are Blender's z and y."""
    import math
    import time
    import bpy
    from mathutils import Matrix, Vector
    out, width = sys.argv[sys.argv.index("--") + 1], int(sys.argv[sys.argv.index("--") + 2])
    cases = sys.argv[sys.argv.index("--") + 3:]
    lin = lambda c: tuple(x / 12.92 if x <= 0.04045 else ((x + 0.055) / 1.055) ** 2.4 for x in c)  # noqa: E731
    b = lambda x, y, z: Vector((x, -z, y))  # noqa: E731

    def material(name, col, rough):
        m = bpy.data.materials.new(name)
        m.use_nodes = True
        p = next(n for n in m.node_tree.nodes if n.type == "BSDF_PRINCIPLED")
        p.inputs["Base Color"].default_value = lin(col) + (1,)
        p.inputs["Roughness"].default_value = rough
        return m

    def box(lo, hi, m):
        bpy.ops.mesh.primitive_cube_add(size=1)
        o = bpy.context.object
        p, q = b(*lo), b(*hi)
        o.location = (p + q) / 2
        o.scale = [abs(q[i] - p[i]) for i in range(3)]
        o.data.materials.append(m)
        return o

    for c in cases:
        for half in ((True, False) if c not in ("still", "lamp_off") else (False,)):
            t = 0.5 if half else 1.0
            on = lambda n: t if c == n else 0.0  # noqa: E731
            bpy.ops.wm.read_factory_settings(use_empty=True)
            sc = bpy.context.scene
            shell, red = material("shell", (0.78, 0.77, 0.74), 0.8), material("red", (0.70, 0.13, 0.09), 0.8)
            blue, ballm = material("blue", (0.16, 0.32, 0.72), 0.5), material("ball", (0.85, 0.82, 0.78), 0.35)
            for lo, hi in [((-2.1, -0.1, -2.1), (5.1, 0, 2.1)), ((-2.1, 2.6, -2.1), (5.1, 2.7, 2.1)), ((-2.1, 0, -2.1), (5.1, 2.6, -2)),
                           ((-2.1, 0, 2), (5.1, 2.6, 2.1)), ((5, 0, -2), (5.1, 2.6, 2)), ((2, 0, -2), (2.1, 2.6, -0.9)),
                           ((2, 0, 0.1), (2.1, 2.6, 2)), ((2, 2.1, -0.9), (2.1, 2.6, 0.1)), ((-1.3, 0, -1.5), (-0.7, 0.7, -0.9))]:
                box(lo, hi, shell)
            box((-2.1, 0, -2), (-2, 2.6, 2), red)
            wall = c == "wall_moves"
            door = 1.0 if c == "lamp_off" else on("door_open")
            if wall:
                x = -1.0 + 1.8 * t
                box((x - 0.05, 0, -1.0), (x + 0.05, 1.7, 0.2), blue)
            else:
                x, z = (0.11 if door > 0 else -0.0005), -1.05 * door
                box((2 + x, 0, -0.9 + z), (2.1 + x, 2.1, 0.1 + z), blue)
            bx = 0.3 if wall else -0.3 + 1.1 * on("ball_rolls")
            bpy.ops.mesh.primitive_uv_sphere_add(segments=96, ring_count=48, radius=0.3, location=b(bx, 0.3, 0.9 if wall else -0.2))
            bpy.ops.object.shade_smooth()
            bpy.context.object.data.materials.append(ballm)
            lamp_a = 0.0 if c in ("lamp_off", "door_open") else 3.0
            for at, col, inten in [((-0.6, 2.25, -0.6), (1, 0.9, 0.75), lamp_a), ((3.6, 2.25, -0.4), (0.8, 0.9, 1.0), 5.0)]:
                if inten == 0:
                    continue
                ld = bpy.data.lights.new("lamp", "POINT")
                # falloff -1 here is intensity / d^2 (the Light node's hard falloff is four times that: harness.light_lines)
                ld.energy, ld.color, ld.shadow_soft_size = inten * 4 * math.pi, lin(col), 0.0
                lo = bpy.data.objects.new("lamp", ld)
                lo.location = b(*at)
                sc.collection.objects.link(lo)
            cam = bpy.data.cameras.new("cam")
            cam.sensor_fit, cam.angle_y, cam.clip_start = "VERTICAL", math.radians(62), 0.05
            co = bpy.data.objects.new("cam", cam)
            sc.collection.objects.link(co)
            sc.camera = co
            ang = 0.35 * on("camera_turns") + 0.12
            eye, tgt = b(-0.4, 1.45, 1.85), b(-0.4 + 3 * math.sin(ang), 1.0, 1.85 - 3 * math.cos(ang))
            co.matrix_world = Matrix.Translation(eye) @ (tgt - eye).to_track_quat("-Z", "Y").to_matrix().to_4x4()
            sc.render.resolution_x, sc.render.resolution_y = width, width * 9 // 16
            sc.view_settings.view_transform = "Standard"
            sc.render.image_settings.file_format = "PNG"
            for eng, tag in (("CYCLES", "cycles"), ("BLENDER_EEVEE", "eevee")):
                try:
                    sc.render.engine = eng
                except TypeError:
                    sc.render.engine = "BLENDER_EEVEE_NEXT"
                if tag == "cycles":
                    prefs = bpy.context.preferences.addons["cycles"].preferences
                    prefs.compute_device_type = "METAL"
                    prefs.get_devices()
                    for d in prefs.devices:
                        d.use = True
                    sc.cycles.device, sc.cycles.samples, sc.cycles.use_denoising = "GPU", 384, True
                    sc.cycles.max_bounces = sc.cycles.diffuse_bounces = 12
                else:
                    sc.eevee.use_raytracing = True
                sc.render.filepath = os.path.join(out, "%s_%s%s.png" % (c, tag, "_mid" if half else ""))
                t0 = time.time()
                bpy.ops.render.render(write_still=True)
                print("ROOMTIME %s %s %.2f s" % (c, tag, time.time() - t0))
                print("ROOMDONE", sc.render.filepath, flush=True)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("what", choices=["run", "blender", "table", "sheet"])
    ap.add_argument("cases", nargs="*")
    ap.add_argument("--truth", action="store_true")
    ap.add_argument("--width", type=int, default=640)
    a = ap.parse_args()
    a.cases = a.cases or CASES
    os.makedirs(OUT, exist_ok=True)
    {"run": run, "blender": blender, "table": table, "sheet": sheet}[a.what](a)


if "bpy" in sys.modules or "--factory-startup" in sys.argv:
    inside_blender()
elif __name__ == "__main__":
    main()
