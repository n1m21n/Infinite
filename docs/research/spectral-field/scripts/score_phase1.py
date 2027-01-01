#!/usr/bin/env python3
"""Score Spectral Field Phase 1 (H1, H2, H3) from raw CSVs and write data/phase1-summary.json."""
import csv
import json
import math
import os
import statistics
import sys

STUDY_DIR = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
DATA_DIR = os.path.join(STUDY_DIR, "data")


def wilcoxon_exact_greater(diffs):
    """Exact one-sided Wilcoxon signed-rank test (H1: median > 0) for N <= 20."""
    nz = [d for d in diffs if abs(d) > 1e-15]
    n = len(nz)
    if n == 0:
        return 0.0, 1.0, 0
    order = sorted(range(n), key=lambda i: abs(nz[i]))
    ranks = [0.0] * n
    i = 0
    while i < n:
        j = i
        while j + 1 < n and abs(abs(nz[order[j + 1]]) - abs(nz[order[i]])) < 1e-15:
            j += 1
        avg_r = 0.5 * (i + j) + 1.0
        for k in range(i, j + 1):
            ranks[order[k]] = avg_r
        i = j + 1
    w_plus = sum(ranks[idx] for idx in range(n) if nz[idx] > 0.0)
    # Exact null distribution over all 2^n sign assignments
    total = 1 << n
    ge = 0
    for mask in range(total):
        s = 0.0
        for bit in range(n):
            if (mask >> bit) & 1:
                s += ranks[bit]
        if s >= w_plus - 1e-12:
            ge += 1
    return w_plus, ge / total, n


def main():
    # H1a: synthetic grid
    h1a = list(csv.DictReader(open(os.path.join(DATA_DIR, "h1-synthetic-grid.csv"), encoding="utf-8")))
    h1a_snrs = [float(r["snr_db"]) for r in h1a]
    h1a_pass = all(float(r["snr_db"]) >= 95.0 for r in h1a)

    # H1b: external dry stems
    h1b = list(csv.DictReader(open(os.path.join(DATA_DIR, "h1-external-stems.csv"), encoding="utf-8")))
    h1b_snrs = [float(r["snr_db"]) for r in h1b]
    h1b_pass = all(float(r["snr_db"]) >= 95.0 for r in h1b)
    h1b_stems = sorted({r["stem"] for r in h1b})

    # H2: zero-alloc + CPU
    h2 = list(csv.DictReader(open(os.path.join(DATA_DIR, "h2-heldout-cpu.csv"), encoding="utf-8")))
    h2_ship = [r for r in h2 if r["group"] == "shipped"]
    h2_held = [r for r in h2 if r["group"] == "heldout"]
    h2_max_alloc = max(int(r["allocs_200blk"]) for r in h2)
    h2_ship_pcts = [float(r["cpu_pct_budget"]) for r in h2_ship]
    h2_held_pcts = [float(r["cpu_pct_budget"]) for r in h2_held]
    h2_pass = (h2_max_alloc == 0) and all(float(r["cpu_pct_budget"]) < 25.0 for r in h2)

    # H3: phase-locking ablation
    h3 = list(csv.DictReader(open(os.path.join(DATA_DIR, "h3-phase-locking.csv"), encoding="utf-8")))
    diffs = [float(r["diff_locked_minus_raw"]) for r in h3]
    r_lock = [float(r["flux_r_locked"]) for r in h3]
    r_raw = [float(r["flux_r_raw"]) for r in h3]
    w_plus, p_val, n_nz = wilcoxon_exact_greater(diffs)
    med_diff = statistics.median(diffs)
    n_pos = sum(1 for d in diffs if d > 0.0)
    h3_pass = (med_diff > 0.0) and (p_val < 0.05)

    summary = {
        "H1": {
            "synthetic_rows": len(h1a),
            "synthetic_min_snr_db": round(min(h1a_snrs), 2),
            "synthetic_max_snr_db": round(max(h1a_snrs), 2),
            "synthetic_pass": h1a_pass,
            "external_stems": len(h1b_stems),
            "external_rows": len(h1b),
            "external_min_snr_db": round(min(h1b_snrs), 2),
            "external_max_snr_db": round(max(h1b_snrs), 2),
            "external_pass": h1b_pass,
            "verdict": "PASS" if (h1a_pass and h1b_pass) else "FAIL",
        },
        "H2": {
            "shipped_kernels": len({r["kernel"] for r in h2_ship}),
            "heldout_kernels": len({r["kernel"] for r in h2_held}),
            "max_allocs_200blk": h2_max_alloc,
            "shipped_cpu_pct_range": [round(min(h2_ship_pcts), 2), round(max(h2_ship_pcts), 2)],
            "heldout_cpu_pct_range": [round(min(h2_held_pcts), 2), round(max(h2_held_pcts), 2)],
            "verdict": "PASS" if h2_pass else "FAIL",
        },
        "H3": {
            "n_stems": len(h3),
            "n_positive": n_pos,
            "median_r_locked": round(statistics.median(r_lock), 4),
            "median_r_raw": round(statistics.median(r_raw), 4),
            "median_diff": round(med_diff, 4),
            "mean_diff": round(statistics.mean(diffs), 4),
            "wilcoxon_w_plus": round(w_plus, 1),
            "wilcoxon_p_one_sided": round(p_val, 6),
            "verdict": "PASS" if h3_pass else "FAIL",
        },
    }

    out_path = os.path.join(DATA_DIR, "phase1-summary.json")
    with open(out_path, "w", encoding="utf-8") as f:
        json.dump(summary, f, indent=2)
        f.write("\n")
    print(json.dumps(summary, indent=2))
    return 0


if __name__ == "__main__":
    sys.exit(main())
