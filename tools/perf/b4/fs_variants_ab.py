#!/usr/bin/env python3
"""C6: the r_fs feature variants must draw what the one big shader draws.

Renders blender-ab cases on the Metal engine twice from one binary: as built (variants picked per frame) and with
INFINITE_ENGINE_FSALL=1 (every feature compiled in), then compares the PNGs. Blender runs once per case at 1 sample,
only for the meshes it exports (obj_<i>.glb); a flat render (no geometry) fails the case.
usage: fs_variants_ab.py OUT [--bin APP] [--features 16] [cases...]
"""
import argparse, json, os, subprocess, sys
import numpy as np
from PIL import Image
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "..", "blender-ab"))
import harness  # noqa: E402

CASES = ["materials", "mat_sheen", "suede_dir", "mat_coat", "mat_subsurface", "mat_translucent", "mat_thinfilm",
         "tex_maps", "tex_breakup", "tex_detail", "shade_bump", "shade_mapping", "mat_alpha", "hair_long", "bed_fur_close", "light_area"]

def render(app, patch, outdir, size, env):
    r = subprocess.run([app, "--frame", patch, "0", outdir + "/", "--size", "%dx%d" % size], capture_output=True, text=True, timeout=600, env=env)
    log = r.stdout + r.stderr
    last = r.stdout.strip().splitlines()[-1] if r.stdout.strip() else ""
    if not last.startswith("{") or not json.loads(last).get("ok") or "MTLLibraryErrorDomain" in log:
        raise RuntimeError(log[-2000:])
    return np.asarray(Image.open(os.path.join(outdir, "frame_00000.png")).convert("RGB"), np.float32) / 255.0

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("out"); ap.add_argument("cases", nargs="*")
    ap.add_argument("--bin", default="build-bench/Infinite.app/Contents/MacOS/Infinite")
    ap.add_argument("--features", default="16", help="INFINITE_LIVE_ENGINE (16 = raster only, deterministic)")
    a = ap.parse_args()
    bad = 0
    for name in a.cases or CASES:
        if name not in harness.CASES: print("skip %s: no such case" % name); continue
        scene = dict(harness.CASES[name]); d = os.path.join(os.path.abspath(a.out), name)
        if any(o["shape"] in ("model", "file") and not os.path.exists(harness.asset_file(o)) for o in scene["objects"]):
            print("skip %s: model file missing" % name); continue
        os.makedirs(d, exist_ok=True)
        if any(o.get("region") for o in scene["objects"]): scene["regions"] = harness.REGIONS
        for o in scene["objects"]:
            for t in o.get("material", {}).get("maps", {}).values(): harness.make_texture(d, t)
            ly = o.get("material", {}).get("layer")
            while ly:
                if ly.get("mask"): harness.make_texture(d, ly["mask"])
                ly = ly.get("layer")
            if o.get("material", {}).get("shade", {}).get("tex") == "image": harness.make_texture(d, o["material"]["shade"].get("image", "blotches"))
        if not os.path.exists(os.path.join(d, "obj_0.glb")):
            open(os.path.join(d, "scene.json"), "w").write(json.dumps(dict(scene, samples=1), sort_keys=True, indent=1))
            r = subprocess.run([harness.BLENDER, "-b", "--factory-startup", "--python", os.path.join(HERE, "..", "..", "blender-ab", "blender_scene.py"), "--", d],
                               capture_output=True, text=True, timeout=900)
            if "SCENEDONE" not in r.stdout + r.stderr:
                print("FAIL %-16s blender: %s" % (name, (r.stdout + r.stderr)[-400:])); bad += 1; continue
        frames = scene.get("frames")
        patch = os.path.join(d, "ab.inf")
        open(patch, "w").write(harness.to_patch(scene, d, frames[0] if frames else None, "live", 64, 4))
        size = tuple(scene.get("size", (512, 512)))
        env = dict(os.environ, INFINITE_LIVE_ENGINE=a.features); env.pop("INFINITE_ENGINE_FSALL", None)
        try:
            v = render(a.bin, patch, os.path.join(d, "var"), size, env)
            b = render(a.bin, patch, os.path.join(d, "all"), size, dict(env, INFINITE_ENGINE_FSALL="1"))
        except Exception as e:
            print("FAIL %-16s %s" % (name, str(e)[-400:])); bad += 1; continue
        if float(v.std()) < 0.01:
            print("FAIL %-16s flat render (no geometry drawn)" % name); bad += 1; continue
        diff = np.abs(v - b); mx, mean = float(diff.max()), float(diff.mean())
        ok = mean < 0.002 and float((diff > 4 / 255).mean()) < 0.001
        bad += 0 if ok else 1
        print("%s %-16s mean %.5f max %.3f px>4/255 %.4f%%" % ("ok  " if ok else "DIFF", name, mean, mx, 100 * float((diff > 4 / 255).mean())))
    return 1 if bad else 0

if __name__ == "__main__":
    sys.exit(main())
