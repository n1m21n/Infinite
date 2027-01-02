#!/usr/bin/env python3
"""H2 1080p GPU cost benchmark and geometric-mean savings scorer for Flicker-Free Pixels.

Measures pure 1920x1080 GPU ms/pass on Infinite's real OpenGL path via differential
amplification (1x vs N_unroll unrolled sub-passes across 5 vs 1 frames), cancelling
startup, shader-compile, and PNG-write overhead:

    gpu_ms_per_pass = ((t5(N) - t1(N)) - (t5(1) - t1(1))) / (4 * (N - 1))

Then scores H2 (bar: >= 40% geometric-mean GPU time saving vs smallest fixed F
that meets the -40 dB target on every kernel in the set) on:
  - Corpus P (all 22 in-scope shipped Field Pixel presets at 1080p)
  - Corpus G (200 calibration kernels, locked predictor F_hat vs fixed F=16)
  - Blind set B (200 held-out kernels, locked predictor F_hat vs fixed F=16)
"""
import argparse
import csv
import datetime
import json
import math
import os
import re
import shutil
import subprocess
import sys
import tempfile

import numpy as np

SCRIPT_DIR = os.path.dirname(os.path.abspath(__file__))
STUDY_DIR = os.path.dirname(SCRIPT_DIR)
sys.path.insert(0, SCRIPT_DIR)
import oracle

FACTORS = (1, 2, 4, 8, 16)


def make_unrolled(code, total, fps=60.0):
    decls, body = [], []
    for line in code.splitlines():
        s = line.strip()
        if s.startswith("param ") or s.startswith("input "):
            decls.append(line)
        else:
            body.append(line.split("#", 1)[0])
    body_clean = "\n".join(l for l in body if l.strip())
    lines = decls + ["_acc = vec3(0.0);"]
    for s_i in range(total):
        t_expr = f"(t + {(s_i + 0.5) / (total * fps):.8f})"
        b = re.sub(r"(?<![A-Za-z0-9_.])t(?![A-Za-z0-9_])", t_expr, body_clean)
        lines.append(b)
        lines.append("_acc = _acc + col * col;")
    lines.append(f"col = sqrt(_acc / {float(total):.1f});")
    return "\n".join(lines)


def run_ms(bin_path, patch, times_arg, out_dir):
    os.makedirs(out_dir, exist_ok=True)
    r = subprocess.run(
        [bin_path, "--isolated", "--frame", patch, times_arg, out_dir, "--fps", "60"],
        capture_output=True,
        text=True,
        timeout=180,
    )
    jlines = [l for l in r.stdout.splitlines() if l.strip().startswith("{")]
    shutil.rmtree(out_dir, ignore_errors=True)
    if not jlines:
        raise RuntimeError(f"No JSON output from Infinite: {r.stderr or r.stdout}")
    d = json.loads(jlines[-1])
    if not d.get("ok"):
        raise RuntimeError(f"Infinite failed: {d.get('errors')}")
    return int(d["elapsed_ms"])


def measure_1080p_gpu(bin_path, items, unroll=16):
    tmp = tempfile.mkdtemp(prefix="ffp_h2_")
    t1_arg = "1.0"
    t5_arg = "1.0,1.016667,1.033333,1.05,1.066667"
    rows = []
    try:
        for idx, k in enumerate(items, 1):
            p1 = os.path.join(tmp, f"{k['id']}_1.inf")
            pn = os.path.join(tmp, f"{k['id']}_{unroll}.inf")
            oracle.write_patch(p1, make_unrolled(k["code"], 1), 1920, 1080)
            oracle.write_patch(pn, make_unrolled(k["code"], unroll), 1920, 1080)
            try:
                d1 = run_ms(bin_path, p1, t5_arg, os.path.join(tmp, f"o1_5_{idx}/")) - run_ms(
                    bin_path, p1, t1_arg, os.path.join(tmp, f"o1_1_{idx}/")
                )
                dn = run_ms(bin_path, pn, t5_arg, os.path.join(tmp, f"on_5_{idx}/")) - run_ms(
                    bin_path, pn, t1_arg, os.path.join(tmp, f"on_1_{idx}/")
                )
                gpu_ms = max(0.05, (dn - d1) / (4.0 * (unroll - 1)))
                status = "OK"
            except Exception as exc:
                d1 = dn = -1
                gpu_ms = -1.0
                status = f"ERR:{exc}"
            rows.append({
                "id": k["id"],
                "name": k.get("name", k["id"]),
                "unroll": unroll,
                "d1_4f_ms": d1,
                "dn_4f_ms": dn,
                "gpu_ms_F1": round(gpu_ms, 3),
                "gpu_ms_F2": round(gpu_ms * 2, 3) if gpu_ms > 0 else -1.0,
                "gpu_ms_F4": round(gpu_ms * 4, 3) if gpu_ms > 0 else -1.0,
                "gpu_ms_F8": round(gpu_ms * 8, 3) if gpu_ms > 0 else -1.0,
                "gpu_ms_F16": round(gpu_ms * 16, 3) if gpu_ms > 0 else -1.0,
                "status": status,
            })
            print(
                f"[{idx}/{len(items)}] {k['id']} ({k.get('name', k['id'])}): "
                f"d1={d1}ms d{unroll}={dn}ms -> {gpu_ms:.3f} ms/pass ({status})",
                flush=True,
            )
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    return rows


def geom_mean_saving(ratios, seed=20261122):
    """Return (saving_pct, ci95_lo_pct, ci95_hi_pct) where saving = (1 - geomean(F_used / F_fixed)) * 100."""
    arr = np.asarray(ratios, dtype=np.float64)
    gm = float(np.exp(np.mean(np.log(arr))))
    rng = np.random.default_rng(seed)
    boots = []
    n = len(arr)
    for _ in range(2000):
        s = rng.choice(arr, size=n, replace=True)
        boots.append((1.0 - float(np.exp(np.mean(np.log(s))))) * 100.0)
    lo, hi = np.percentile(boots, [2.5, 97.5])
    return round((1.0 - gm) * 100.0, 2), round(float(lo), 2), round(float(hi), 2)


def summarize_savings(pred_csv, label):
    rows = list(csv.DictReader(open(pred_csv, encoding="utf-8")))
    by_fps = {}
    for r in rows:
        by_fps.setdefault(int(r["fps"]), []).append(r)

    summary = {"corpus": label, "by_fps": {}}
    all_ratios_pred = []
    all_ratios_oracle = []
    for fps, frows in sorted(by_fps.items()):
        f_fixed = max(min(16, int(r["needed_F"])) for r in frows)
        r_pred = [int(r["pred_F"]) / float(f_fixed) for r in frows]
        r_orac = [min(16, int(r["needed_F"])) / float(f_fixed) for r in frows]
        all_ratios_pred.extend(r_pred)
        all_ratios_oracle.extend(r_orac)
        s_p, lo_p, hi_p = geom_mean_saving(r_pred)
        s_o, lo_o, hi_o = geom_mean_saving(r_orac)
        summary["by_fps"][str(fps)] = {
            "n_kernels": len(frows),
            "fixed_F": f_fixed,
            "pred_saving_pct": s_p,
            "pred_ci95": [lo_p, hi_p],
            "oracle_saving_pct": s_o,
            "oracle_ci95": [lo_o, hi_o],
        }
    s_all_p, lo_ap, hi_ap = geom_mean_saving(all_ratios_pred)
    s_all_o, lo_ao, hi_ao = geom_mean_saving(all_ratios_oracle)
    summary["overall_pred_saving_pct"] = s_all_p
    summary["overall_pred_ci95"] = [lo_ap, hi_ap]
    summary["overall_oracle_saving_pct"] = s_all_o
    summary["overall_oracle_ci95"] = [lo_ao, hi_ao]
    summary["h2_pass_pred"] = s_all_p >= 40.0
    summary["h2_pass_oracle"] = s_all_o >= 40.0
    return summary


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--unroll", type=int, default=16)
    ap.add_argument("--skip-gpu", action="store_true")
    args = ap.parse_args()

    data_dir = os.path.join(STUDY_DIR, "data")
    if not args.skip_gpu:
        bin_path = oracle.find_infinite_bin()
        P = [x for x in json.load(open(os.path.join(STUDY_DIR, "corpus/P.json"), encoding="utf-8")) if x.get("in_scope")]
        rows = measure_1080p_gpu(bin_path, P, unroll=args.unroll)
        out_csv = os.path.join(data_dir, "phase2-cost-P.csv")
        with open(out_csv, "w", newline="", encoding="utf-8") as f:
            w = csv.DictWriter(f, fieldnames=list(rows[0].keys()))
            w.writeheader()
            w.writerows(rows)

    res = {
        "P": summarize_savings(os.path.join(data_dir, "phase1-P-pred.csv"), "P"),
        "G": summarize_savings(os.path.join(data_dir, "phase1-G-pred.csv"), "G"),
        "B": summarize_savings(os.path.join(data_dir, "phase4-B-pred.csv"), "B"),
    }
    out_json = os.path.join(data_dir, "phase2-h2-summary.json")
    with open(out_json, "w", encoding="utf-8") as f:
        json.dump(res, f, indent=2)
        f.write("\n")
    print(json.dumps(res, indent=2))
    return 0


if __name__ == "__main__":
    sys.exit(main())
