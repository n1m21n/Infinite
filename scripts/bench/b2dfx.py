#!/usr/bin/env python3
"""B2DFX: frame time of a layer's effect stack, with and without the effect cache.

The bench (src/app/selftest/View2DBench.cpp, INFINITE_VIEW2DFXBENCH) puts 1, 3, 5 and 8 effects on a
1080p layer over a background layer and times one recook (median ms) for four changes: a layer under the
stack changing (playback, an animated layer), dragging the last effect's control, dragging the first, and
moving the effects layer. It also checks the cached picture matches one drawn without the cache.
Timings are informational on CI (software GL); the picture check fails the step.
"""
import argparse, json, os, subprocess, sys

ap = argparse.ArgumentParser()
ap.add_argument("--binary", required=True)
ap.add_argument("--spec", default="1920x1080")
a = ap.parse_args()
env = dict(os.environ, INFINITE_VIEW2DFXBENCH=a.spec)
try:
    p = subprocess.run([a.binary], env=env, capture_output=True, text=True, timeout=900)
except subprocess.TimeoutExpired:
    print("B2DFX: timed out")
    sys.exit(1)
row = None
for line in (p.stdout + p.stderr).splitlines():
    if line.startswith("B2DFX"):
        print(line)
    if line.startswith("BENCH_JSON"):
        try:
            j = json.loads(line.split(" ", 1)[1])
        except ValueError:
            continue
        if j.get("bench") == "B2DFX":
            row = j
if row is None:
    print(p.stdout[-4000:])
    print(p.stderr[-4000:])
    print("B2DFX: no result (exit %d)" % p.returncode)
    sys.exit(1)
summary = os.environ.get("GITHUB_STEP_SUMMARY")
names = [("other", "layer under it changing"), ("drag_last", "dragging the last effect"),
         ("drag_first", "dragging the first effect"), ("move", "moving the layer")]
lines = ["### Effect stack frame time (ms per recook, median, %s)" % a.spec, "",
         "| effects | change | cache off | cache on |", "|---|---|---|---|"]
counts = row.get("counts", {})
for n in sorted(counts, key=int):
    c = counts[n]
    for key, label in names:
        lines.append("| %s | %s | %.1f | %.1f |" % (n, label, c["cache_off"][key], c["cache_on"][key]))
    lines.append("| %s | effects run (all changes) | %d | %d |" % (n, c["cache_off"]["effects_run"], c["cache_on"]["effects_run"]))
lines.append("")
lines.append("picture difference cache on vs off: %.4f" % row.get("max_diff", -1))
print("\n".join(lines))
if summary:
    with open(summary, "a") as f:
        f.write("\n".join(lines) + "\n")
sys.exit(0 if row.get("ok") else 1)
