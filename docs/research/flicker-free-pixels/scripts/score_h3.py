#!/usr/bin/env python3
"""Score H3 (Modulation-aware vs Modulation-blind predictor on Set M).

H3 bars (locked in README.md Section 5):
  - Modulation-aware meets H1's bar on M:
      >= 90% right or one step above, <= 5% under, Spearman rho >= 0.80.
  - Modulation-aware beats modulation-blind (knobs assumed constant) by
      >= 20 percentage points of "right or one step above".
"""
import csv
import json
import os
import sys

SCRIPT_DIR = os.path.dirname(os.path.abspath(__file__))
STUDY_DIR = os.path.dirname(SCRIPT_DIR)
sys.path.insert(0, SCRIPT_DIR)
import predictor
import score_h1


def eval_mode(corpus_path, csv_path, model, use_modulators, out_csv):
    corpus, rows = score_h1.load_rows(corpus_path, csv_path)
    inf_ids = score_h1.informative_ids(rows)

    exact = one_above = too_high = under = 0
    pred_dbs, meas_dbs = [], []
    out_records = []
    for r in rows:
        k = corpus[r["id"]]
        fps = float(r["fps"])
        mods = k.get("modulators") if use_modulators else None
        p = predictor.predict(k["code"], fps, model=model, modulators=mods)
        nf = min(16, int(r["needed_F_360"]))
        pf = p["pred_F"]
        meas_db = float(r["db_360_F1"])
        is_inf = r["id"] in inf_ids
        out_records.append({
            "id": r["id"],
            "fps": int(fps),
            "informative": int(is_inf),
            "rate": p["rate"],
            "order": p["order"],
            "meas_db_F1": meas_db,
            "pred_db_F1": p["pred_db_F1"],
            "needed_F": nf,
            "pred_F": pf,
        })
        if not is_inf:
            continue
        pred_dbs.append(p["pred_db_F1"])
        meas_dbs.append(meas_db)
        di = score_h1.FACTOR_IDX[pf] - score_h1.FACTOR_IDX[nf]
        if di == 0:
            exact += 1
        elif di == 1:
            one_above += 1
        elif di > 1:
            too_high += 1
        else:
            under += 1

    with open(out_csv, "w", newline="", encoding="utf-8") as f:
        w = csv.DictWriter(f, fieldnames=list(out_records[0].keys()))
        w.writeheader()
        w.writerows(out_records)

    n = max(1, exact + one_above + too_high + under)
    r1 = round(100.0 * (exact + one_above) / n, 2)
    u = round(100.0 * under / n, 2)
    rho = round(score_h1.spearman_rho(pred_dbs, meas_dbs), 4)
    return {
        "total_kernels": len({r["id"] for r in rows}),
        "informative_kernels": len(inf_ids),
        "informative_rows": n,
        "exact": exact,
        "one_above": one_above,
        "too_high": too_high,
        "under": under,
        "right_or_one_pct": r1,
        "under_pct": u,
        "spearman_rho": rho,
        "h1_bar_met": (r1 >= 90.0) and (u <= 5.0) and (rho >= 0.80),
    }


def main():
    m_corpus = os.path.join(STUDY_DIR, "corpus", "M.json")
    m_csv = os.path.join(STUDY_DIR, "data", "phase3-M.csv")
    model = json.load(open(os.path.join(STUDY_DIR, "data", "model_cal.json"), encoding="utf-8"))

    aware = eval_mode(m_corpus, m_csv, model, True, os.path.join(STUDY_DIR, "data", "phase3-M-aware.csv"))
    blind = eval_mode(m_corpus, m_csv, model, False, os.path.join(STUDY_DIR, "data", "phase3-M-blind.csv"))
    lift_pp = round(aware["right_or_one_pct"] - blind["right_or_one_pct"], 2)
    summary = {
        "mod_aware": aware,
        "mod_blind": blind,
        "right_or_one_lift_pp": lift_pp,
        "h3_pass": bool(aware["h1_bar_met"] and lift_pp >= 20.0),
    }
    out_json = os.path.join(STUDY_DIR, "data", "phase3-h3-summary.json")
    with open(out_json, "w", encoding="utf-8") as f:
        json.dump(summary, f, indent=2)
        f.write("\n")
    print(json.dumps(summary, indent=2))
    return 0


if __name__ == "__main__":
    sys.exit(main())
