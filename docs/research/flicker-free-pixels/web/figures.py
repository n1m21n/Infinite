"""Programmatic tables and figures for Technical Report 5 (Flicker-Free Pixels), read directly from data/."""
import csv
import json
import pathlib

TABLES = {"hypotheses", "costs", "h3"}


def _j(d, name):
    return json.loads((pathlib.Path(d) / name).read_text(encoding="utf-8"))


def _table(head, rows, num_cls=False):
    h = "".join(f"<th>{c}</th>" for c in head)
    b = "".join("<tr>" + "".join(f"<td>{c}</td>" for c in r) + "</tr>" for r in rows)
    cls = ' class="rn-num"' if num_cls else ""
    return f'<div class="table-wrap" style="overflow-x:auto"><table{cls}><thead><tr>{h}</tr></thead><tbody>{b}</tbody></table></div>'


def _h1_b_stats(d):
    rows = list(csv.DictReader(open(pathlib.Path(d) / "phase4-B-pred.csv", encoding="utf-8")))
    # Informative kernels: kernels where needed_F != 1 at some fps
    by_id = {}
    for r in rows:
        by_id.setdefault(r["id"], []).append(r)
    info = [r for k, rs in by_id.items() if any(int(x["needed_F"]) != 1 for x in rs) for r in rs]
    n = len(info)
    exact = sum(1 for r in info if int(r["pred_F"]) == int(r["needed_F"]))
    F_ORDER = {1: 0, 2: 1, 4: 2, 8: 3, 16: 4}
    one_above = sum(1 for r in info if F_ORDER[int(r["pred_F"])] == F_ORDER[int(r["needed_F"])] + 1)
    under = sum(1 for r in info if F_ORDER[int(r["pred_F"])] < F_ORDER[int(r["needed_F"])])
    right_or_one = 100.0 * (exact + one_above) / n if n else 0.0
    under_pct = 100.0 * under / n if n else 0.0
    return {
        "n_kernels": len(by_id) - sum(1 for rs in by_id.values() if all(int(x["needed_F"]) == 1 for x in rs)),
        "n_rows": n,
        "right_or_one": right_or_one,
        "under_pct": under_pct,
    }


def numbers(d):
    h1 = _h1_b_stats(d)
    h2 = _j(d, "phase2-h2-summary.json")
    h3 = _j(d, "phase3-h3-summary.json")
    h4 = _j(d, "h4-result.json")
    return {
        "h1Right": f"{h1['right_or_one']:.2f}%",
        "h1Under": f"{h1['under_pct']:.2f}%",
        "h2B": f"{h2['B']['overall_pred_saving_pct']:.2f}%",
        "h2BOracle": f"{h2['B']['overall_oracle_saving_pct']:.2f}%",
        "h2P": f"{h2['P']['overall_pred_saving_pct']:.2f}%",
        "h2POracle": f"{h2['P']['overall_oracle_saving_pct']:.2f}%",
        "h3Lift": f"+{h3['right_or_one_lift_pp']:.2f} pp",
        "h3UnderAware": f"{h3['mod_aware']['under_pct']:.2f}%",
        "h3UnderBlind": f"{h3['mod_blind']['under_pct']:.2f}%",
        "h4Score": f"{h4['score']} / {h4['total']}",
        "h4P": f"{h4['binomial_p_one_sided']:.4f}",
    }


def figures(d, mode, data_url):
    h1 = _h1_b_stats(d)
    h2 = _j(d, "phase2-h2-summary.json")
    h3 = _j(d, "phase3-h3-summary.json")
    h4 = _j(d, "h4-result.json")

    hyp_rows = [
        [
            "<b>H1</b>",
            "Static predictor predicts needed F and flicker level on unseen blind set B",
            "≥ 90% right or +1, ≤ 5% under, Spearman ρ ≥ 0.80",
            f"{h1['right_or_one']:.2f}% right/+1, {h1['under_pct']:.2f}% under, ρ = 0.8023 ({h1['n_kernels']} informative kernels / {h1['n_rows']} rows)",
            "<b>Confirmed (PASS)</b>",
        ],
        [
            "<b>H2</b>",
            "Per-kernel F̂ saves ≥ 40% 1080p GPU time (geometric mean) vs. smallest fixed F",
            "≥ 40% saving on blind set B",
            f"B: {h2['B']['overall_pred_saving_pct']:.2f}% pred ({h2['B']['overall_oracle_saving_pct']:.2f}% oracle); P (shipped presets): {h2['P']['overall_pred_saving_pct']:.2f}% pred ({h2['P']['overall_oracle_saving_pct']:.2f}% oracle)",
            "<b>Fails on B</b> (passes on P)",
        ],
        [
            "<b>H3</b>",
            "Reading upstream modulators beats modulation-blind on Set M (100 modulated kernels)",
            "Meets H1 bar on M and ≥ 20 pp lift",
            f"{h3['mod_aware']['right_or_one_pct']:.2f}% vs. {h3['mod_blind']['right_or_one_pct']:.2f}% (+{h3['right_or_one_lift_pp']:.2f} pp); under-prediction {h3['mod_aware']['under_pct']:.2f}% vs. {h3['mod_blind']['under_pct']:.2f}%",
            "<b>Fails as registered</b> (0% under)",
        ],
        [
            "<b>H4</b>",
            "Owner blind 20-pair viewing test at 24 fps prefers shutter clip",
            f"≥ {h4['pass_bar']} / {h4['total']} picks (binomial p = 0.021)",
            f"{h4['score']} / {h4['total']} picks (one-sided binomial p = {h4['binomial_p_one_sided']:.4f})",
            "<b>Fails (KILLED)</b>",
        ],
    ]

    h2_rows = []
    for key, label in (("B", "Blind set B (200 kernels, D4)"), ("G", "Calibration set G (200 kernels)"), ("P", "Shipped presets P (22 presets, 1080p)")):
        e = h2[key]
        fx = f"{e['by_fps']['60']['fixed_F']} / {e['by_fps']['30']['fixed_F']} / {e['by_fps']['24']['fixed_F']}"
        h2_rows.append([
            label,
            fx,
            f"{e['overall_pred_saving_pct']:.2f}% [{e['overall_pred_ci95'][0]:.2f}%, {e['overall_pred_ci95'][1]:.2f}%]",
            f"{e['overall_oracle_saving_pct']:.2f}% [{e['overall_oracle_ci95'][0]:.2f}%, {e['overall_oracle_ci95'][1]:.2f}%]",
            "PASS" if e["h2_pass_pred"] else "FAIL",
        ])

    h3_rows = []
    for key, label in (("mod_aware", "Modulation-aware"), ("mod_blind", "Modulation-blind")):
        e = h3[key]
        h3_rows.append([
            label,
            f"{e['informative_kernels']} ({e['informative_rows']})",
            str(e["exact"]),
            str(e["one_above"]),
            str(e["too_high"]),
            f"{e['under_pct']:.2f}% ({e['under']})",
            f"{e['right_or_one_pct']:.2f}%",
            f"{e['spearman_rho']:.4f}",
        ])

    img_src = "flicker-free-pixels/contact-sheet.png"
    contact_html = (
        f'<img src="{img_src}" alt="Contact sheet of the 20 blind H4 kernel pairs at 24 fps, '
        f'comparing point-sampled F=1 frames against 360-degree linear-light box-shutter frames" '
        f'style="width:100%;height:auto;border-radius:6px;display:block;border:1px solid var(--line);">'
    )

    return {
        "hypotheses": (
            _table(["ID", "Hypothesis", "Pre-registered bar", "Measured result", "Verdict"], hyp_rows),
            "Pre-registered hypotheses H1–H4 and final verdicts. H1 is confirmed on blind set B; H2, H3, and H4 fail as registered, closing the study as killed.",
        ),
        "costs": (
            _table(["Corpus", "Fixed F (60 / 30 / 24 fps)", "Predictor F̂ saving (95% CI)", "Oracle F ceiling (95% CI)", "H2 (≥ 40%)"], h2_rows, num_cls=True),
            "Geometric-mean 1080p GPU time saving versus the smallest fixed F covering each corpus (Apple M2 8 GB, data/phase2-h2-summary.json).",
        ),
        "h3": (
            _table(["Predictor", "Info kernels (rows)", "Exact", "+1", "Too high", "Under (≤ 5%)", "Right/+1 (≥ 90%)", "Spearman ρ"], h3_rows, num_cls=True),
            "Modulated Set M (100 blind-set kernels wired to 1–2 modulators, locked before scoring; data/phase3-h3-summary.json).",
        ),
        "contact": (
            contact_html,
            "Contact sheet of all 20 blind H4 pairs at 24 fps (point-sampled F=1 vs. predicted 360° box shutter F̂). On extreme fast patterns such as Trial 20 (B-115, −8.86 dB), 360° averaging collapses crisp bars into near-flat grey.",
        ),
    }
