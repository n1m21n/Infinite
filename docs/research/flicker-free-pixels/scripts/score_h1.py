#!/usr/bin/env python3
"""Calibrate (on P+G only) and score H1 for Flicker-Free Pixels.

H1 bars (locked in README.md Section 5):
  - Informative kernels: kernels whose oracle needed_F (capped to {1,2,4,8,16})
    is not 1 at every frame rate.
  - Right or one step above (F_hat in {F_needed, 2*F_needed} in the factor ladder):
    >= 90% of informative (kernel, fps) rows.
  - Under-predicted (F_hat < F_needed): <= 5%.
  - Spearman rho between predicted F=1 flicker dB and measured F=1 flicker dB:
    >= 0.80.
"""
import argparse
import csv
import json
import math
import os
import sys

import numpy as np

SCRIPT_DIR = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, SCRIPT_DIR)
import predictor

FACTORS = (1, 2, 4, 8, 16)
FACTOR_IDX = {F: i for i, F in enumerate(FACTORS)}


def spearman_rho(x, y):
    x = np.asarray(x, dtype=np.float64)
    y = np.asarray(y, dtype=np.float64)
    if len(x) < 2:
        return 0.0
    def rank(a):
        order = np.argsort(a)
        r = np.empty_like(order, dtype=np.float64)
        i = 0
        n = len(a)
        while i < n:
            j = i
            while j + 1 < n and a[order[j + 1]] == a[order[i]]:
                j += 1
            avg = 0.5 * (i + j)
            for k in range(i, j + 1):
                r[order[k]] = avg
            i = j + 1
        return r
    rx, ry = rank(x), rank(y)
    rx -= rx.mean()
    ry -= ry.mean()
    denom = math.sqrt(float(np.sum(rx * rx) * np.sum(ry * ry)))
    return float(np.sum(rx * ry) / denom) if denom > 0 else 0.0


def load_rows(corpus_path, csv_path):
    corpus = {k["id"]: k for k in json.load(open(corpus_path, encoding="utf-8"))}
    rows = list(csv.DictReader(open(csv_path, encoding="utf-8")))
    return corpus, rows


def informative_ids(rows):
    by_id = {}
    for r in rows:
        # Cap oracle needed_F at 16 for the {1,2,4,8,16} shutter ladder.
        nf = min(16, int(r["needed_F_360"]))
        by_id.setdefault(r["id"], set()).add(nf)
    return {kid for kid, nfs in by_id.items() if any(nf > 1 for nf in nfs)}


def score(corpus_path, csv_path, model=None, out_csv=None):
    corpus, rows = load_rows(corpus_path, csv_path)
    inf_ids = informative_ids(rows)

    inf_rows = []
    exact = 0
    one_above = 0
    too_high = 0
    under = 0
    pred_dbs = []
    meas_dbs = []
    out_records = []

    for r in rows:
        k = corpus[r["id"]]
        fps = float(r["fps"])
        p = predictor.predict(k["code"], fps, model=model)
        nf = min(16, int(r["needed_F_360"]))
        pf = p["pred_F"]
        meas_db = float(r["db_360_F1"])
        is_inf = r["id"] in inf_ids

        rec = {
            "id": r["id"],
            "fps": int(fps),
            "informative": int(is_inf),
            "rate": p["rate"],
            "order": p["order"],
            "meas_db_F1": meas_db,
            "pred_db_F1": p["pred_db_F1"],
            "needed_F": nf,
            "pred_F": pf,
        }
        out_records.append(rec)

        if not is_inf:
            continue
        inf_rows.append(rec)
        pred_dbs.append(p["pred_db_F1"])
        meas_dbs.append(meas_db)
        di = FACTOR_IDX[pf] - FACTOR_IDX[nf]
        if di == 0:
            exact += 1
        elif di == 1:
            one_above += 1
        elif di > 1:
            too_high += 1
        else:
            under += 1

    if out_csv:
        os.makedirs(os.path.dirname(os.path.abspath(out_csv)), exist_ok=True)
        with open(out_csv, "w", newline="", encoding="utf-8") as f:
            w = csv.DictWriter(f, fieldnames=list(out_records[0].keys()))
            w.writeheader()
            w.writerows(out_records)

    n = len(inf_rows)
    right_or_one = 100.0 * (exact + one_above) / max(1, n)
    under_pct = 100.0 * under / max(1, n)
    rho = spearman_rho(pred_dbs, meas_dbs)
    passed = (right_or_one >= 90.0) and (under_pct <= 5.0) and (rho >= 0.80)
    return {
        "total_kernels": len({r["id"] for r in rows}),
        "informative_kernels": len(inf_ids),
        "informative_rows": n,
        "exact": exact,
        "one_above": one_above,
        "too_high": too_high,
        "under": under,
        "right_or_one_pct": round(right_or_one, 2),
        "under_pct": round(under_pct, 2),
        "spearman_rho": round(rho, 4),
        "h1_pass": passed,
    }


def calibrate(pairs):
    """Fit 3 physical constants (c_smooth, c_jump, db_margin) on calibration (P+G) pairs."""
    items = []
    for corpus_path, csv_path in pairs:
        corpus, rows = load_rows(corpus_path, csv_path)
        inf_ids = informative_ids(rows)
        for r in rows:
            if r["id"] not in inf_ids:
                continue
            k = corpus[r["id"]]
            fps = float(r["fps"])
            info = predictor.analyze_kernel(k["code"])
            meas_db = float(r["db_360_F1"])
            if (info["rate"] <= 1e-9 and info["jump_rate"] <= 1e-9) or meas_db <= -100.0:
                continue
            items.append((info, k["code"], fps, min(16, int(r["needed_F_360"])), meas_db))

    # Coarse-to-fine grid search over (c_smooth, c_jump) minimizing MAE on F=1 dB.
    best_fit = None
    for cs in (0.04, 0.06, 0.08, 0.12, 0.16, 0.22, 0.289, 0.40):
        for cj in (0.05, 0.08, 0.12, 0.18, 0.25, 0.35, 0.50):
            errs = []
            for info, _, fps, _, meas_db in items:
                dt = 1.0 / fps
                rms_s = cs * min(0.35, info["rate"] * dt)
                rms_j = cj * min(1.0, info["jump_amp"]) * math.sqrt(min(1.0, info["jump_rate"] * dt))
                pdb = min(-2.0, 20.0 * math.log10(max(math.hypot(rms_s, rms_j), 1e-6)))
                errs.append(abs(pdb - meas_db))
            mae = float(np.mean(errs))
            if best_fit is None or mae < best_fit[0]:
                best_fit = (mae, cs, cj)

    _, cs_best, cj_best = best_fit
    base_model = {"c_smooth": cs_best, "c_jump": cj_best, "amp_cap": 0.35, "db_margin": 0.0}

    # Choose db_margin in [-6, +12] dB maximizing right_or_one subject to under <= 4.5%.
    best_m = None
    for m_step in range(-12, 25):
        margin = m_step * 0.5
        cand = dict(base_model, db_margin=margin)
        exact = one_above = under = 0
        for _, code, fps, nf, _ in items:
            pf = predictor.predict(code, fps, model=cand)["pred_F"]
            di = FACTOR_IDX[pf] - FACTOR_IDX[nf]
            if di == 0:
                exact += 1
            elif di == 1:
                one_above += 1
            elif di < 0:
                under += 1
        n = max(1, len(items))
        under_pct = 100.0 * under / n
        r1 = 100.0 * (exact + one_above) / n
        key = (under_pct <= 4.5, r1, -under_pct)
        if best_m is None or key > best_m[0]:
            best_m = (key, margin)

    base_model["db_margin"] = best_m[1]
    return base_model


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--calibrate", nargs="+", help="Pairs of corpus.json:oracle.csv to fit calibration model")
    ap.add_argument("--model", default=None, help="Path to locked model JSON")
    ap.add_argument("--save-model", default=None, help="Write calibrated model JSON here")
    ap.add_argument("--corpus", default=None)
    ap.add_argument("--csv", default=None)
    ap.add_argument("--out-csv", default=None)
    args = ap.parse_args()

    model = None
    if args.calibrate:
        pairs = [tuple(x.split(":", 1)) for x in args.calibrate]
        model = calibrate(pairs)
        print("Calibrated model:", json.dumps(model, indent=2))
        if args.save_model:
            with open(args.save_model, "w", encoding="utf-8") as f:
                json.dump(model, f, indent=2)
                f.write("\n")
    elif args.model:
        model = json.load(open(args.model, encoding="utf-8"))

    if args.corpus and args.csv:
        res = score(args.corpus, args.csv, model=model, out_csv=args.out_csv)
        print(json.dumps(res, indent=2))
    return 0


if __name__ == "__main__":
    sys.exit(main())
