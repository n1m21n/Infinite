"""Programmatic tables for Technical Report 6 (Spectral Field), read directly from data/."""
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


def numbers(d):
    s = _j(d, "phase1-summary.json")
    return {
        "h1SynthRange": f"{s['H1']['synthetic_min_snr_db']:.1f}–{s['H1']['synthetic_max_snr_db']:.1f} dB",
        "h1ExtRange": f"{s['H1']['external_min_snr_db']:.1f}–{s['H1']['external_max_snr_db']:.1f} dB",
        "h1ExtStems": str(s["H1"]["external_stems"]),
        "h2ShipRange": f"{s['H2']['shipped_cpu_pct_range'][0]:.2f}%–{s['H2']['shipped_cpu_pct_range'][1]:.2f}%",
        "h2HeldRange": f"{s['H2']['heldout_cpu_pct_range'][0]:.2f}%–{s['H2']['heldout_cpu_pct_range'][1]:.2f}%",
        "h3Lock": f"{s['H3']['median_r_locked']:.4f}",
        "h3Raw": f"{s['H3']['median_r_raw']:.4f}",
        "h3Diff": f"{s['H3']['median_diff']:.4f}",
        "h3Pos": f"{s['H3']['n_positive']} / {s['H3']['n_stems']}",
        "h3P": f"{s['H3']['wilcoxon_p_one_sided']:.4f}",
    }


def figures(d, mode, data_url):
    s = _j(d, "phase1-summary.json")
    hyp_rows = [
        [
            "<b>H1</b>",
            "Automatic vocoder mode preserves exact reconstruction for mag-only / identity kernels",
            "≥ 95 dB SNR at all 5 FFT sizes (512–8192) × 3 signals × 2 modes + ≥ 10 external dry stems",
            f"Synthetic (30/30): {s['H1']['synthetic_min_snr_db']:.2f}–{s['H1']['synthetic_max_snr_db']:.2f} dB; External EBU SQAM (160/160): {s['H1']['external_min_snr_db']:.2f}–{s['H1']['external_max_snr_db']:.2f} dB",
            "<b>Confirmed (PASS)</b>",
        ],
        [
            "<b>H2</b>",
            "Per-bin register VM meets real-time budget with zero audio-thread heap allocations",
            "0 allocs in ProcessBlock; stereo CPU < 25% of 10.67 ms at N = 2048, 8192 on shipped + ≥ 10 held-out kernels",
            f"0 allocs on all 20 kernels; shipped {s['H2']['shipped_cpu_pct_range'][0]:.2f}%–{s['H2']['shipped_cpu_pct_range'][1]:.2f}%, held-out {s['H2']['heldout_cpu_pct_range'][0]:.2f}%–{s['H2']['heldout_cpu_pct_range'][1]:.2f}%",
            "<b>Confirmed (PASS)</b>",
        ],
        [
            "<b>H3</b>",
            "Identity phase-locking reduces transient smearing vs. raw phase-advance on octave-up stems",
            "Spectral-flux correlation paired diff (locked − raw): median > 0, Wilcoxon p < 0.05 on ≥ 10 external stems",
            f"Locked median r = {s['H3']['median_r_locked']:.4f} vs. raw {s['H3']['median_r_raw']:.4f}; diff {s['H3']['median_diff']:.4f} ({s['H3']['n_positive']}/{s['H3']['n_stems']} positive, p = {s['H3']['wilcoxon_p_one_sided']:.4f})",
            "<b>Failed (bug caught)</b>",
        ],
    ]

    # H2 table: summarize by kernel (2048 and 8192 side by side)
    h2_raw = list(csv.DictReader(open(pathlib.Path(d) / "h2-heldout-cpu.csv", encoding="utf-8")))
    by_k = {}
    order_k = []
    for r in h2_raw:
        key = (r["group"], r["kernel"])
        if key not in by_k:
            order_k.append(key)
            by_k[key] = {}
        by_k[key][int(r["fft_size"])] = r
    cost_rows = []
    for grp, name in order_k:
        r2 = by_k[(grp, name)][2048]
        r8 = by_k[(grp, name)][8192]
        allocs = int(r2["allocs_200blk"]) + int(r8["allocs_200blk"])
        cost_rows.append([
            "Shipped" if grp == "shipped" else "Held-out",
            name,
            str(allocs),
            f"{float(r2['median_us_per_512blk']):.1f} µs ({float(r2['cpu_pct_budget']):.2f}%)",
            f"{float(r8['median_us_per_512blk']):.1f} µs ({float(r8['cpu_pct_budget']):.2f}%)",
        ])

    # H3 table: all 16 EBU SQAM stems
    h3_raw = list(csv.DictReader(open(pathlib.Path(d) / "h3-phase-locking.csv", encoding="utf-8")))
    h3_rows = []
    for r in h3_raw:
        h3_rows.append([
            r["stem"].replace("_", " "),
            f"{float(r['flux_r_locked']):.4f}",
            f"{float(r['flux_r_raw']):.4f}",
            f"{float(r['diff_locked_minus_raw']):+.4f}",
        ])
    h3_rows.append([
        "<b>Median (16 stems)</b>",
        f"<b>{s['H3']['median_r_locked']:.4f}</b>",
        f"<b>{s['H3']['median_r_raw']:.4f}</b>",
        f"<b>{s['H3']['median_diff']:+.4f}</b>",
    ])

    return {
        "hypotheses": (
            _table(["ID", "Hypothesis", "Pre-registered bar", "Measured result", "Verdict"], hyp_rows),
            "Pre-registered hypotheses H1–H3 and measured verdicts on production SpectralFieldEngine (Apple M2 8 GB, 48 kHz).",
        ),
        "costs": (
            _table(["Group", "Kernel", "Allocs (400 blk)", "N = 2048 stereo / 512 blk", "N = 8192 stereo / 512 blk"], cost_rows, num_cls=True),
            "Zero-allocation and stereo CPU cost across all 8 shipped presets and 12 held-out spectral Field kernels (10.67 ms budget; data/h2-heldout-cpu.csv).",
        ),
        "h3": (
            _table(["EBU SQAM stem (tracks 25–40)", "Locked flux r", "Raw phase-advance flux r", "Diff (locked − raw)"], h3_rows, num_cls=True),
            "Octave-up transient spectral-flux correlation on 16 consecutive EBU SQAM plucked/percussion/keyboard stems at N = 2048 (data/h3-phase-locking.csv). Flat-phase locking degraded all 16 stems.",
        ),
    }
