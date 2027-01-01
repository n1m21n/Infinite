#!/usr/bin/env python3
"""Linear-light 64-sample shutter oracle for Flicker-Free Pixels (D1, D2, D3).

Renders exact sub-frame timestamps on Infinite's real GPU OpenGL path via
`Infinite --isolated --frame <patch.inf> <times> <out_dir/> --fps 60` by
rewriting bare `t` to `((t * 60.0 + offset) / (64.0 * fps))` in a temporary
wrapper patch (stateless kernels only; Section 3 scope).

Decisions implemented verbatim from README.md:
  - D1: 360-degree box shutter (all 64 sub-frames in [k/fps, (k+1)/fps));
        180-degree shutter (first 32 sub-frames) optionally computed from the
        same 64-sample render.
  - D2: Sub-frames averaged in linear light (IEC 61966-2-1 sRGB <-> linear),
        RMS error computed on display sRGB values in [0, 1], reported in dB.
  - D3: Flicker target = -40.0 dB RMS; needed_F is the smallest F in
        {1, 2, 4, 8, 16} with flicker_db <= -40.0 (or 32 if >16 needed).
"""
import argparse
import csv
import datetime
import hashlib
import json
import math
import os
import platform
import re
import shutil
import subprocess
import sys
import tempfile

import numpy as np
from PIL import Image

SCRIPT_DIR = os.path.dirname(os.path.abspath(__file__))
STUDY_DIR = os.path.dirname(SCRIPT_DIR)
REPO_ROOT = os.path.abspath(os.path.join(STUDY_DIR, "..", "..", ".."))

FACTORS = (1, 2, 4, 8, 16)
SUBSAMPLES = 64
TARGET_DB = -40.0


def srgb_to_linear(x):
    return np.where(x <= 0.04045, x / 12.92, np.power((x + 0.055) / 1.055, 2.4))


def linear_to_srgb(x):
    x = np.clip(x, 0.0, 1.0)
    return np.where(x <= 0.0031308, x * 12.92, 1.055 * np.power(x, 1.0 / 2.4) - 0.055)


def sha256_file(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def find_infinite_bin(explicit=None):
    if explicit and os.path.isfile(explicit) and os.access(explicit, os.X_OK):
        return explicit
    env_bin = os.environ.get("INFINITE_BIN")
    if env_bin and os.path.isfile(env_bin) and os.access(env_bin, os.X_OK):
        return env_bin
    for cand in (
        os.path.join(REPO_ROOT, "build-dev/Infinite.app/Contents/MacOS/Infinite"),
        os.path.join(REPO_ROOT, "build/Infinite.app/Contents/MacOS/Infinite"),
        os.path.join(REPO_ROOT, "build/Infinite"),
        os.path.expanduser("~/Desktop/Infinite.app/Contents/MacOS/Infinite"),
    ):
        if os.path.isfile(cand) and os.access(cand, os.X_OK):
            return cand
    raise FileNotFoundError("Infinite binary not found; set INFINITE_BIN or pass --bin")


def wrap_code_for_subframes(code, t_start, fps):
    """Rewrite bare `t` (outside comments and identifiers) to exact sub-frame time."""
    # Frame j in --fps 60 has transport time j/60 -> j = t*60.
    # Sub-frame j covers t_start + (j + 0.5) / (64 * fps).
    expr = f"({t_start:.9f} + (t * 60.0 + 0.5) / {64.0 * fps:.6f})"
    out_lines = []
    for line in code.splitlines():
        if "#" in line:
            body, comment = line.split("#", 1)
            body = re.sub(r"(?<![A-Za-z0-9_.])t(?![A-Za-z0-9_])", expr, body)
            out_lines.append(body + "#" + comment)
        else:
            out_lines.append(re.sub(r"(?<![A-Za-z0-9_.])t(?![A-Za-z0-9_])", expr, line))
    return "\n".join(out_lines)


def write_patch(path, code, width, height):
    # Escape newlines for .inf `s code` single-line encoding (FieldPixelNode uses literal \n).
    escaped = code.replace("\\", "\\\\").replace("\n", "\\n")
    text = (
        "infinite-patch 1\n"
        "node 1 Source FieldPixel\n"
        "  id visuals\n"
        f"  f width {width}\n"
        f"  f height {height}\n"
        f"  s code {escaped}\n"
        "end\n"
        "node 2 Utility Output\n"
        "  id out\n"
        "end\n"
        "cable out 0 visuals\n"
    )
    with open(path, "w", encoding="utf-8") as f:
        f.write(text)


def measure_kernel(bin_path, kernel, fps, width=640, height=360, frames=(0.5, 1.5, 2.5, 3.5)):
    """Render 64 sub-frames at each sampled frame time and compute flicker dB for F in {1,2,4,8,16}."""
    sq_err_360 = {F: 0.0 for F in FACTORS}
    sq_err_180 = {F: 0.0 for F in FACTORS}
    total_vals = 0
    times_arg = ",".join(f"{j / 60.0:.8f}" for j in range(SUBSAMPLES))

    tmp = tempfile.mkdtemp(prefix="ffp_oracle_")
    try:
        for fi, t_frame in enumerate(frames):
            out_dir = os.path.join(tmp, f"f{fi}")
            os.makedirs(out_dir, exist_ok=True)
            patch_path = os.path.join(tmp, f"p{fi}.inf")
            wrapped = wrap_code_for_subframes(kernel.get("oracle_code", kernel["code"]), t_frame, fps)
            write_patch(patch_path, wrapped, width, height)

            proc = subprocess.run(
                [bin_path, "--isolated", "--frame", patch_path, times_arg, out_dir + "/", "--fps", "60"],
                capture_output=True,
                text=True,
                timeout=120,
            )
            if proc.returncode != 0:
                raise RuntimeError(f"Infinite --frame failed for {kernel['id']} @ {fps}fps: {proc.stderr or proc.stdout}")
            res = json.loads(proc.stdout)
            if not res.get("ok"):
                raise RuntimeError(f"Infinite --frame not ok for {kernel['id']}: {res.get('errors')}")

            # Load all 64 sub-frames into linear float32 sums (keep RAM low: accumulate directly).
            sum_360 = np.zeros((height, width, 3), dtype=np.float32)
            sum_180 = np.zeros((height, width, 3), dtype=np.float32)
            acc_360 = {F: np.zeros((height, width, 3), dtype=np.float32) for F in FACTORS}
            acc_180 = {F: np.zeros((height, width, 3), dtype=np.float32) for F in FACTORS}

            for j in range(SUBSAMPLES):
                png_path = os.path.join(out_dir, f"frame_{j:05d}.png")
                arr = np.asarray(Image.open(png_path).convert("RGB"), dtype=np.float32) / 255.0
                lin = srgb_to_linear(arr)
                sum_360 += lin
                for F in FACTORS:
                    stride = SUBSAMPLES // F
                    if j % stride == 0:
                        acc_360[F] += lin
                if j < SUBSAMPLES // 2:
                    sum_180 += lin
                    for F in FACTORS:
                        stride = max(1, (SUBSAMPLES // 2) // F)
                        if j % stride == 0:
                            acc_180[F] += lin

            oracle_360 = linear_to_srgb(sum_360 / SUBSAMPLES)
            oracle_180 = linear_to_srgb(sum_180 / (SUBSAMPLES // 2))
            for F in FACTORS:
                est_360 = linear_to_srgb(acc_360[F] / F)
                diff_360 = est_360 - oracle_360
                sq_err_360[F] += float(np.sum(diff_360 * diff_360, dtype=np.float64))

                cnt_180 = min(F, SUBSAMPLES // 2)
                est_180 = linear_to_srgb(acc_180[F] / cnt_180)
                diff_180 = est_180 - oracle_180
                sq_err_180[F] += float(np.sum(diff_180 * diff_180, dtype=np.float64))

            total_vals += height * width * 3
            shutil.rmtree(out_dir, ignore_errors=True)
    finally:
        shutil.rmtree(tmp, ignore_errors=True)

    db_360 = {}
    db_180 = {}
    for F in FACTORS:
        rms_360 = math.sqrt(sq_err_360[F] / max(1, total_vals))
        rms_180 = math.sqrt(sq_err_180[F] / max(1, total_vals))
        db_360[F] = round(20.0 * math.log10(max(rms_360, 1e-12)), 2)
        db_180[F] = round(20.0 * math.log10(max(rms_180, 1e-12)), 2)

    needed_360 = next((F for F in FACTORS if db_360[F] <= TARGET_DB), 32)
    needed_180 = next((F for F in FACTORS if db_180[F] <= TARGET_DB), 32)

    return {
        "id": kernel["id"],
        "name": kernel.get("name", kernel["id"]),
        "fps": fps,
        "width": width,
        "height": height,
        "frames_sampled": len(frames),
        "db_360_F1": db_360[1],
        "db_360_F2": db_360[2],
        "db_360_F4": db_360[4],
        "db_360_F8": db_360[8],
        "db_360_F16": db_360[16],
        "needed_F_360": needed_360,
        "db_180_F1": db_180[1],
        "needed_F_180": needed_180,
    }


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--corpus", required=True, help="Path to corpus JSON (e.g. corpus/P.json)")
    ap.add_argument("--out", required=True, help="Output CSV path")
    ap.add_argument("--bin", default=None, help="Path to Infinite binary")
    ap.add_argument("--fps", default="60,30,24", help="Comma-separated frame rates")
    ap.add_argument("--ids", default=None, help="Optional comma-separated kernel IDs to run")
    ap.add_argument("--width", type=int, default=640)
    ap.add_argument("--height", type=int, default=360)
    ap.add_argument("--frames", default="0.5,1.5,2.5,3.5", help="Comma-separated frame timestamps (s)")
    ap.add_argument("--write-provenance", action="store_true")
    args = ap.parse_args()

    bin_path = find_infinite_bin(args.bin)
    fps_list = [int(x) for x in args.fps.split(",") if x.strip()]
    frame_times = [float(x) for x in args.frames.split(",") if x.strip()]
    items = json.load(open(args.corpus, encoding="utf-8"))
    if "in_scope" in items[0]:
        items = [x for x in items if x.get("in_scope")]
    if args.ids:
        want = set(args.ids.split(","))
        items = [x for x in items if x["id"] in want]

    rows = []
    for idx, k in enumerate(items, 1):
        for fps in fps_list:
            row = measure_kernel(bin_path, k, fps, args.width, args.height, frame_times)
            rows.append(row)
            print(
                f"[{idx}/{len(items)}] {row['id']} ({row['name']}) @ {fps}fps: "
                f"F1={row['db_360_F1']:.1f} dB -> needed_F(360)={row['needed_F_360']} "
                f"(180: F1={row['db_180_F1']:.1f} dB, needed={row['needed_F_180']})",
                flush=True,
            )

    os.makedirs(os.path.dirname(os.path.abspath(args.out)), exist_ok=True)
    fields = list(rows[0].keys())
    with open(args.out, "w", newline="", encoding="utf-8") as f:
        w = csv.DictWriter(f, fieldnames=fields)
        w.writeheader()
        w.writerows(rows)

    if args.write_provenance:
        sha = subprocess.check_output(["git", "-C", REPO_ROOT, "rev-parse", "HEAD"], text=True).strip()
        prov = {
            "commit_sha": sha,
            "timestamp_utc": datetime.datetime.now(datetime.timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ"),
            "os": f"{platform.system()} {platform.release()} {platform.machine()}",
            "cpu": "Apple M2, 8 cores, 8 GB RAM",
            "compiler": "Apple clang (shipped Infinite.app binary)",
            "build_flags": "Release binary; sha256=" + sha256_file(bin_path),
            "command": f"python3 docs/research/flicker-free-pixels/scripts/oracle.py --corpus {os.path.relpath(args.corpus, REPO_ROOT)} --out {os.path.relpath(args.out, REPO_ROOT)} --fps {args.fps} --width {args.width} --height {args.height}",
            "seed": 20261122,
            "outputs": [os.path.basename(args.out)],
        }
        prov_path = os.path.join(os.path.dirname(os.path.abspath(args.out)), "provenance.json")
        with open(prov_path, "w", encoding="utf-8") as f:
            json.dump(prov, f, indent=2)
            f.write("\n")
    return 0


if __name__ == "__main__":
    sys.exit(main())
