#!/usr/bin/env python3
"""Generate H4 blind viewing test (20 clip pairs from blind set B), contact sheet, and HTML judge page.

Routes all MP4 renders through the Infinite Render Engine (`ire patch ... --wait --json`)
so they run under Apple Silicon VideoToolbox + laptop_safe QoS (CLAUDE.md).

Outputs:
  - ~/Infinite/datasets/flicker-free-h4/clips/trial_XX_{left,right}.mp4 (40 clips, local only)
  - ~/Infinite/datasets/flicker-free-h4/index.html (self-contained blind judging page)
  - docs/research/flicker-free-pixels/data/h4-manifest.json (committed)
  - docs/research/flicker-free-pixels/results/contact-sheet.png (committed)
"""
import argparse
import csv
import json
import os
import random
import re
import shutil
import subprocess
import sys
import tempfile

import numpy as np
from PIL import Image, ImageDraw

SCRIPT_DIR = os.path.dirname(os.path.abspath(__file__))
STUDY_DIR = os.path.dirname(SCRIPT_DIR)
sys.path.insert(0, SCRIPT_DIR)
import oracle
import bench_h2

SEED_H4 = 20261125
DEFAULT_IRE = os.path.expanduser("~/Infinite/tools/render-engine/ire")
DEFAULT_OUT_DIR = os.path.expanduser("~/Infinite/datasets/flicker-free-h4")


def select_20_blind_kernels():
    """Select 20 informative blind-set B kernels stratified across needed_F in {2, 4, 8, 16} at 24 fps."""
    B = {k["id"]: k for k in json.load(open(os.path.join(STUDY_DIR, "corpus/B.json"), encoding="utf-8"))}
    rows = [
        r for r in csv.DictReader(open(os.path.join(STUDY_DIR, "data/phase4-B-pred.csv"), encoding="utf-8"))
        if int(r["fps"]) == 24 and int(r["informative"]) == 1 and int(r["pred_F"]) > 1
    ]
    buckets = {2: [], 4: [], 8: [], 16: []}
    for r in rows:
        nf = min(16, int(r["needed_F"]))
        if nf in buckets:
            buckets[nf].append(r)

    rng = random.Random(SEED_H4)
    chosen = []
    for nf in (2, 4, 8, 16):
        pool = list(buckets[nf])
        rng.shuffle(pool)
        chosen.extend(pool[:5])

    # Top up if any bucket had fewer than 5.
    chosen_ids = {r["id"] for r in chosen}
    if len(chosen) < 20:
        rest = [r for r in rows if r["id"] not in chosen_ids]
        rng.shuffle(rest)
        chosen.extend(rest[: 20 - len(chosen)])

    rng.shuffle(chosen)
    trials = []
    for i, r in enumerate(chosen[:20], 1):
        shutter_side = rng.choice(("left", "right"))
        trials.append({
            "trial": i,
            "id": r["id"],
            "fps": 24,
            "meas_db_F1": float(r["meas_db_F1"]),
            "needed_F": int(r["needed_F"]),
            "pred_F": int(r["pred_F"]),
            "shutter_side": shutter_side,
            "code": B[r["id"]]["code"],
        })
    return trials


def render_clip_ire(ire_bin, patch_path, out_mp4, fps=24, duration=2):
    os.makedirs(os.path.dirname(os.path.abspath(out_mp4)), exist_ok=True)
    cmd = [
        ire_bin, "patch", patch_path, out_mp4,
        "--fps", str(fps),
        "--duration", str(duration),
        "--wait", "--json",
    ]
    r = subprocess.run(cmd, capture_output=True, text=True, timeout=180)
    if r.returncode != 0:
        raise RuntimeError(f"ire patch failed ({r.returncode}): {r.stderr or r.stdout}")
    return out_mp4


def build_contact_sheet(bin_path, trials, out_png):
    """Render 1 frame of F=1 vs F_hat + 3x amplified |diff| for P-38 + 5 blind kernels."""
    P = {k["id"]: k for k in json.load(open(os.path.join(STUDY_DIR, "corpus/P.json"), encoding="utf-8"))}
    samples = [
        {"label": "P-38 Retro Synthwave (F=1 vs F=8 @ 24fps)", "code": P["P-38"]["code"], "F": 8},
    ]
    # Pick 5 diverse trials across F_hat.
    seen_f = set()
    for t in trials:
        if t["pred_F"] not in seen_f or len(samples) < 6:
            seen_f.add(t["pred_F"])
            samples.append({
                "label": f"{t['id']} (F=1 vs F={t['pred_F']} @ 24fps, F1={t['meas_db_F1']:.1f} dB)",
                "code": t["code"],
                "F": t["pred_F"],
            })
        if len(samples) >= 6:
            break

    w, h = 320, 180
    pad, header = 8, 22
    sheet_w = w * 3 + pad * 4
    sheet_h = (h + header + pad) * len(samples) + pad + 26
    sheet = Image.new("RGB", (sheet_w, sheet_h), (18, 18, 22))
    draw = ImageDraw.Draw(sheet)
    draw.text((pad, 6), "Point-sampled (F=1)", fill=(220, 220, 230))
    draw.text((pad * 2 + w, 6), "Predicted Shutter (F_hat, linear light)", fill=(160, 240, 160))
    draw.text((pad * 3 + w * 2, 6), "3x Amplified |Diff|", fill=(255, 180, 120))

    tmp = tempfile.mkdtemp(prefix="ffp_sheet_")
    try:
        for row_i, s in enumerate(samples):
            y0 = 26 + pad + row_i * (h + header + pad)
            draw.text((pad, y0), s["label"], fill=(210, 210, 220))
            p1 = os.path.join(tmp, f"r{row_i}_1.inf")
            pf = os.path.join(tmp, f"r{row_i}_f.inf")
            o1 = os.path.join(tmp, f"r{row_i}_1.png")
            of = os.path.join(tmp, f"r{row_i}_f.png")
            oracle.write_patch(p1, bench_h2.make_unrolled(s["code"], 1, fps=24.0), w, h)
            oracle.write_patch(pf, bench_h2.make_unrolled(s["code"], s["F"], fps=24.0), w, h)
            for pp, oo in ((p1, o1), (pf, of)):
                r = subprocess.run([bin_path, "--isolated", "--frame", pp, "1.0", oo], capture_output=True, text=True, timeout=60)
                if r.returncode != 0:
                    raise RuntimeError(r.stderr or r.stdout)
            im1 = Image.open(o1).convert("RGB")
            imf = Image.open(of).convert("RGB")
            a1 = np.asarray(im1, dtype=np.float32)
            af = np.asarray(imf, dtype=np.float32)
            diff = np.clip(np.abs(a1 - af) * 3.0, 0, 255).astype(np.uint8)
            imd = Image.fromarray(diff, mode="RGB")

            sheet.paste(im1, (pad, y0 + header))
            sheet.paste(imf, (pad * 2 + w, y0 + header))
            sheet.paste(imd, (pad * 3 + w * 2, y0 + header))
    finally:
        shutil.rmtree(tmp, ignore_errors=True)

    os.makedirs(os.path.dirname(os.path.abspath(out_png)), exist_ok=True)
    sheet.save(out_png, optimize=True)
    print(f"Wrote contact sheet -> {out_png}")


def write_blind_html(trials, out_dir):
    # Encode the answer key in base64 only inside JS so it's hidden until all 20 picks are submitted.
    import base64
    key_json = json.dumps([t["shutter_side"] for t in trials])
    key_b64 = base64.b64encode(key_json.encode()).decode()

    cards = []
    for t in trials:
        n = t["trial"]
        cards.append(f"""
        <div class="trial" data-trial="{n}">
          <div class="hdr">Trial {n} / 20</div>
          <div class="pair">
            <div class="side">
              <video src="clips/trial_{n:02d}_left.mp4" autoplay loop muted playsinline></video>
              <button onclick="pick({n}, 'left', this)">Left is less flickery</button>
            </div>
            <div class="side">
              <video src="clips/trial_{n:02d}_right.mp4" autoplay loop muted playsinline></video>
              <button onclick="pick({n}, 'right', this)">Right is less flickery</button>
            </div>
          </div>
        </div>""")

    html = f"""<!doctype html>
<html lang="en">
<head>
<meta charset="utf-8">
<title>Flicker-Free Pixels — H4 Blind Viewing Check (20 Pairs)</title>
<style>
  body {{ font-family: -apple-system, system-ui, sans-serif; background: #111; color: #eee; max-width: 960px; margin: 0 auto; padding: 24px; }}
  h1 {{ font-size: 22px; margin-bottom: 6px; }}
  p.sub {{ color: #aaa; margin-top: 0; }}
  .trial {{ background: #1a1a1f; border: 1px solid #2c2c34; border-radius: 10px; padding: 14px; margin-bottom: 18px; }}
  .hdr {{ font-weight: 600; margin-bottom: 10px; color: #ddd; }}
  .pair {{ display: grid; grid-template-columns: 1fr 1fr; gap: 12px; }}
  video {{ width: 100%; border-radius: 6px; background: #000; display: block; }}
  button {{ width: 100%; margin-top: 8px; padding: 10px; border: 1px solid #444; background: #26262e; color: #eee; border-radius: 6px; cursor: pointer; font-size: 14px; }}
  button.chosen {{ background: #2b00f3; border-color: #cdfa3e; color: #fff; font-weight: 600; }}
  #result {{ position: sticky; bottom: 12px; background: #181820; border: 1px solid #444; border-radius: 10px; padding: 14px; display: flex; justify-content: space-between; align-items: center; }}
  #scoreBtn {{ width: auto; padding: 10px 20px; background: #cdfa3e; color: #111; font-weight: 700; border: none; }}
</style>
</head>
<body>
<h1>Flicker-Free Pixels — H4 Blind Viewing Check</h1>
<p class="sub">Pick which clip looks <b>less flickery / smoother</b> on all 20 pairs (randomized sides, 24 fps). Pass bar: &ge; 15 / 20 (binomial p = 0.021).</p>
{''.join(cards)}
<div id="result">
  <span id="status">0 / 20 picked</span>
  <button id="scoreBtn" onclick="reveal()" disabled>Reveal H4 Score</button>
</div>
<script>
const picks = {{}};
function pick(trial, side, btn) {{
  picks[trial] = side;
  const card = btn.closest('.trial');
  card.querySelectorAll('button').forEach(b => b.classList.remove('chosen'));
  btn.classList.add('chosen');
  const n = Object.keys(picks).length;
  document.getElementById('status').textContent = n + ' / 20 picked';
  document.getElementById('scoreBtn').disabled = (n < 20);
}}
function reveal() {{
  const key = JSON.parse(atob("{key_b64}"));
  let hits = 0;
  for (let i = 1; i <= 20; i++) if (picks[i] === key[i - 1]) hits++;
  const pass = hits >= 15 ? 'PASS (H4 confirmed)' : 'FAIL (< 15/20)';
  document.getElementById('status').innerHTML = '<b>Result: ' + hits + ' / 20 — ' + pass + '</b>';
}}
</script>
</body>
</html>
"""
    out_html = os.path.join(out_dir, "index.html")
    with open(out_html, "w", encoding="utf-8") as f:
        f.write(html)
    print(f"Wrote blind viewing page -> {out_html}")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--ire", default=DEFAULT_IRE)
    ap.add_argument("--out-dir", default=DEFAULT_OUT_DIR)
    ap.add_argument("--skip-clips", action="store_true")
    args = ap.parse_args()

    bin_path = oracle.find_infinite_bin()
    trials = select_20_blind_kernels()

    os.makedirs(os.path.join(args.out_dir, "clips"), exist_ok=True)
    tmp = tempfile.mkdtemp(prefix="ffp_h4_")
    try:
        if not args.skip_clips:
            for t in trials:
                n = t["trial"]
                p_raw = os.path.join(tmp, f"t{n:02d}_raw.inf")
                p_sht = os.path.join(tmp, f"t{n:02d}_sht.inf")
                oracle.write_patch(p_raw, bench_h2.make_unrolled(t["code"], 1, fps=24.0), 640, 360)
                oracle.write_patch(p_sht, bench_h2.make_unrolled(t["code"], t["pred_F"], fps=24.0), 640, 360)

                left_p = p_sht if t["shutter_side"] == "left" else p_raw
                right_p = p_raw if t["shutter_side"] == "left" else p_sht
                left_mp4 = os.path.join(args.out_dir, "clips", f"trial_{n:02d}_left.mp4")
                right_mp4 = os.path.join(args.out_dir, "clips", f"trial_{n:02d}_right.mp4")

                render_clip_ire(args.ire, left_p, left_mp4, fps=24, duration=2)
                render_clip_ire(args.ire, right_p, right_mp4, fps=24, duration=2)
                print(f"[{n}/20] {t['id']} (F_hat={t['pred_F']}): rendered left & right via ire", flush=True)
    finally:
        shutil.rmtree(tmp, ignore_errors=True)

    build_contact_sheet(bin_path, trials, os.path.join(STUDY_DIR, "results", "contact-sheet.png"))
    write_blind_html(trials, args.out_dir)

    manifest = [
        {k: v for k, v in t.items() if k != "code"}
        for t in trials
    ]
    manifest_path = os.path.join(STUDY_DIR, "data", "h4-manifest.json")
    with open(manifest_path, "w", encoding="utf-8") as f:
        json.dump({"seed": SEED_H4, "fps": 24, "duration_s": 2, "trials": manifest}, f, indent=2)
        f.write("\n")
    print(f"Wrote manifest -> {manifest_path}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
