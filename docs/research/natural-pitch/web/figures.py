"""Programmatic tables for Technical Report 7 (Natural vocal pitch correction), read from data/heldout-metrics.json."""
import json
import pathlib
import statistics

TABLES = {"hypotheses", "heldout"}


def _med(metrics, split, cond, field):
    vals = []
    prefix = f"{split}/{cond}/"
    for k, v in metrics.items():
        if k.startswith(prefix) and field in v and v[field] is not None:
            vals.append(float(v[field]))
    return statistics.median(vals) if vals else None


def _fmt(v, digits=2):
    return "-" if v is None else f"{v:.{digits}f}"


def _table(head, rows, num_cls=False):
    h = "".join(f"<th>{c}</th>" for c in head)
    b = "".join("<tr>" + "".join(f"<td>{c}</td>" for c in r) + "</tr>" for r in rows)
    cls = ' class="rn-num"' if num_cls else ""
    return f'<div class="table-wrap" style="overflow-x:auto"><table{cls}><thead><tr>{h}</tr></thead><tbody>{b}</tbody></table></div>'


def numbers(d):
    m = json.loads((pathlib.Path(d) / "heldout-metrics.json").read_text(encoding="utf-8"))
    return {
        "dpwPartial": f"{_med(m, 'natural', 'dpw_studio', 'partial_dev_c'):.2f}",
        "ksPartial": f"{_med(m, 'natural', 'ks_g0', 'partial_dev_c'):.2f}",
        "dpwHeld": f"{_med(m, 'natural', 'dpw_studio', 'note_err_long_c'):.2f}",
        "dpwAll": f"{_med(m, 'natural', 'dpw_studio', 'note_err_c'):.2f}",
        "dpwMotion": f"{_med(m, 'natural', 'dpw_studio', 'motion_err_c'):.2f}",
        "ksMotion": f"{_med(m, 'natural', 'ks_g0', 'motion_err_c'):.2f}",
        "psolaUpEnv": f"{_med(m, 'natural', 'psola_up4', 'env_db'):.2f}",
        "psolaDnEnv": f"{_med(m, 'natural', 'psola_dn4', 'env_db'):.2f}",
        "dpwGateUnv": f"{_med(m, 'natural', 'dpw_studio', 'gate_viol_unv'):.2f}",
    }


def figures(d, mode, data_url):
    m = json.loads((pathlib.Path(d) / "heldout-metrics.json").read_text(encoding="utf-8"))

    hyp_rows = [
        [
            "<b>H1</b>",
            "One F0 ratio keeps partials harmonic (≤ 3 cents; Key-Snap ≥ 10 cents)",
            "1.35 cents (Key-Snap 12.05)",
            f"{_med(m, 'natural', 'dpw_studio', 'partial_dev_c'):.2f} cents (Key-Snap {_med(m, 'natural', 'ks_g0', 'partial_dev_c'):.2f})",
            "<b>Holds</b>",
        ],
        [
            "<b>H2</b>",
            "DPW tunes note centres ≤ 5 cents while keeping vibrato depth within ±20%",
            "Held 4.99 c, all 11.33 c, vib 1.00",
            f"Held {_med(m, 'natural', 'dpw_studio', 'note_err_long_c'):.2f} c, all {_med(m, 'natural', 'dpw_studio', 'note_err_c'):.2f} c, vib {_med(m, 'natural', 'dpw_studio', 'vib_ratio'):.2f}",
            "<b>Mixed</b> (held notes pass; short notes miss)",
        ],
        [
            "<b>H3</b>",
            "Formant-safe shifting keeps spectral envelope within ≤ 2 dB at ±4 semitones",
            "PSOLA 2.16–2.37 dB (Pitch Shifter 5.1–5.3 dB)",
            f"PSOLA {_med(m, 'natural', 'psola_dn4', 'env_db'):.2f}–{_med(m, 'natural', 'psola_up4', 'env_db'):.2f} dB",
            "<b>Fails narrowly</b> (2.5× better than baseline)",
        ],
        [
            "<b>H4</b>",
            "0 corrections on unvoiced/sibilant/fry frames; gross F0 error ≤ 2%",
            "Unvoiced 0.00; F0 1.33–1.87%",
            f"Unvoiced {_med(m, 'natural', 'dpw_studio', 'gate_viol_unv'):.2f}; F0 2.15–2.93% (fry takes)",
            "<b>Fails on F0</b> (gate holds; detector misses fry)",
        ],
        [
            "<b>H5</b>",
            "Live C++ path ≤ 12 ms latency and ≤ 2% CPU at 128-sample block",
            "Untested (Python reference)",
            "Untested (needs C++ port)",
            "<b>Untested</b>",
        ],
    ]

    conds = [
        ("input", "Input (no render)"),
        ("ks_g0", "Key-Snap, glide 0"),
        ("ks_g60", "Key-Snap, glide 60"),
        ("dpw_studio", "<b>DPW studio (A440)</b>"),
        ("dpw_live", "DPW live (A440)"),
        ("psola_up4", "PSOLA +4 st"),
        ("psola_dn4", "PSOLA −4 st"),
    ]
    held_rows = []
    for key, label in conds:
        held_rows.append([
            label,
            _fmt(_med(m, "natural", key, "note_err_c")),
            _fmt(_med(m, "natural", key, "note_err_long_c")),
            _fmt(_med(m, "natural", key, "motion_err_c")),
            _fmt(_med(m, "natural", key, "vib_ratio")),
            _fmt(_med(m, "natural", key, "partial_dev_c")),
            _fmt(_med(m, "natural", key, "env_db")),
            _fmt(_med(m, "natural", key, "gate_viol_unv")),
        ])

    return {
        "hypotheses": (
            _table(["ID", "Pre-registered hypothesis", "Tuning set (40 clips)", "Held-out singers (40 clips)", "Verdict"], hyp_rows),
            "Pre-registered hypotheses H1–H5 on tuning singers (female1–5, male1–5) and held-out singers (female6–9, male6–11) from VocalSet.",
        ),
        "heldout": (
            _table(["Condition (natural takes, n = 40)", "Note err (c)", "Held ≥ 0.4 s (c)", "Motion err (c)", "Vib ratio", "Partial dev (c)", "Env dist (dB)", "Unvoiced viol"], held_rows, num_cls=True),
            "Held-out VocalSet medians across 40 unseen singer clips (data/heldout-metrics.json). DPW studio tunes held notes to 4.17 cents with half Key-Snap's motion error and 0.00 unvoiced gate violations.",
        ),
    }
