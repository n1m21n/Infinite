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
    # Load 1 trial (2 <video> elements) at a time so browsers never hit macOS's ~16 hardware decoder cap.
    import base64
    key_json = json.dumps([t["shutter_side"] for t in trials])
    key_b64 = base64.b64encode(key_json.encode()).decode()

    html = f"""<!doctype html>
<html lang="en">
<head>
<meta charset="utf-8">
<title>Flicker-Free Pixels — H4 Blind Viewing Check (20 Pairs)</title>
<style>
  * {{ box-sizing: border-box; }}
  body {{ font-family: -apple-system, system-ui, sans-serif; background: #111116; color: #eee; max-width: 1080px; margin: 0 auto; padding: 24px; }}
  h1 {{ font-size: 22px; margin: 0 0 6px; }}
  p.sub {{ color: #9ea0ad; margin: 0 0 18px; font-size: 14px; }}
  .bar {{ display: flex; justify-content: space-between; align-items: center; margin-bottom: 14px; background: #1a1a22; padding: 12px 16px; border-radius: 10px; border: 1px solid #2b2b36; }}
  .pair {{ display: grid; grid-template-columns: 1fr 1fr; gap: 16px; }}
  .side {{ background: #181820; border: 1px solid #2c2c38; border-radius: 12px; padding: 12px; }}
  video {{ width: 100%; aspect-ratio: 16/9; border-radius: 8px; background: #000; display: block; }}
  button {{ padding: 11px 16px; border: 1px solid #3c3c4c; background: #262632; color: #eee; border-radius: 8px; cursor: pointer; font-size: 14px; font-weight: 500; }}
  button:hover {{ background: #323244; }}
  .pick {{ width: 100%; margin-top: 10px; font-size: 15px; }}
  .pick.chosen {{ background: #2b00f3; border-color: #cdfa3e; color: #fff; font-weight: 700; }}
  .nav {{ display: flex; gap: 10px; align-items: center; }}
  #revealBtn {{ background: #cdfa3e; color: #111; border: none; font-weight: 700; }}
  #revealBtn:disabled {{ opacity: 0.35; cursor: not-allowed; }}
  #summary {{ margin-top: 18px; padding: 18px; background: #181822; border: 1px solid #333; border-radius: 12px; display: none; }}
</style>
</head>
<body>
<h1>Flicker-Free Pixels — H4 Blind Viewing Check</h1>
<p class="sub">Pick which clip looks <b>less flickery / smoother</b> (24 fps, randomized sides). Pass bar: &ge; 15 / 20. Keys: <b>&larr;</b> Left, <b>&rarr;</b> Right.</p>

<div class="bar">
  <div id="trialLabel" style="font-weight:700;font-size:16px;">Trial 1 / 20</div>
  <div class="nav">
    <button onclick="go(-1)">&larr; Prev</button>
    <span id="pickedCount" style="color:#9ea0ad;font-size:14px;">0 / 20 picked</span>
    <button onclick="go(1)">Next &rarr;</button>
    <button id="revealBtn" onclick="reveal()" disabled>Reveal H4 Score</button>
  </div>
</div>

<div class="pair">
  <div class="side">
    <video id="vLeft" autoplay loop muted playsinline controls></video>
    <button id="btnLeft" class="pick" onclick="pick('left')">Left is less flickery (&larr;)</button>
  </div>
  <div class="side">
    <video id="vRight" autoplay loop muted playsinline controls></video>
    <button id="btnRight" class="pick" onclick="pick('right')">Right is less flickery (&rarr;)</button>
  </div>
</div>

<div id="summary"></div>

<script>
const TOTAL = {len(trials)};
let cur = 1;
const picks = {{}};
const vL = document.getElementById('vLeft');
const vR = document.getElementById('vRight');

function pad2(n) {{ return String(n).padStart(2, '0'); }}

function renderTrial() {{
  document.getElementById('trialLabel').textContent = `Trial ${{cur}} / ${{TOTAL}}`;
  vL.src = `clips/trial_${{pad2(cur)}}_left.mp4`;
  vR.src = `clips/trial_${{pad2(cur)}}_right.mp4`;
  vL.load(); vR.load();
  vL.play().catch(()=>{{}});
  vR.play().catch(()=>{{}});
  document.getElementById('btnLeft').classList.toggle('chosen', picks[cur] === 'left');
  document.getElementById('btnRight').classList.toggle('chosen', picks[cur] === 'right');
  const n = Object.keys(picks).length;
  document.getElementById('pickedCount').textContent = `${{n}} / ${{TOTAL}} picked`;
  document.getElementById('revealBtn').disabled = (n < TOTAL);
}}

function pick(side) {{
  picks[cur] = side;
  if (cur < TOTAL) cur++;
  renderTrial();
}}

function go(delta) {{
  cur = Math.max(1, Math.min(TOTAL, cur + delta));
  renderTrial();
}}

document.addEventListener('keydown', (e) => {{
  if (e.key === 'ArrowLeft') pick('left');
  if (e.key === 'ArrowRight') pick('right');
}});

function reveal() {{
  const key = JSON.parse(atob("{key_b64}"));
  let hits = 0;
  for (let i = 1; i <= TOTAL; i++) if (picks[i] === key[i - 1]) hits++;
  const pass = hits >= 15 ? 'PASS — H4 CONFIRMED' : 'FAIL (< 15/20)';
  const box = document.getElementById('summary');
  box.style.display = 'block';
  box.innerHTML = `<h2 style="margin:0 0 8px;">H4 Result: ${{hits}} / ${{TOTAL}} — ${{pass}}</h2><p style="margin:0;color:#aaa;">Pass bar: &ge; 15 / 20 (binomial p = 0.021). Tell your agent this score to lock the final H4 verdict in README.md.</p>`;
}}

renderTrial();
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
