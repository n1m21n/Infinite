#!/usr/bin/env python3
"""Turn metrics.json into the baseline tables (medians over clips) as Markdown.

    summarize.py METRICS.json [OUT.md]
"""
import json
import sys
from collections import defaultdict

import numpy as np

COLS = ["note_err_c", "note_err_long_c", "motion_err_c", "vib_ratio", "partial_dev_c", "env_db", "gate_viol", "gate_viol_unv"]
ORDER = ["input", "pass", "ks_g0", "ks_g60", "ks_g200", "td_up4", "td_dn4", "sp_up4", "sp_dn4",
         "dpw_studio", "dpw_studio_take", "dpw_live", "psola_up4", "psola_dn4"]
NAMES = {"input": "input (no render)", "pass": "passthrough render", "ks_g0": "Key-Snap, glide 0",
         "ks_g60": "Key-Snap, glide 60", "ks_g200": "Key-Snap, glide 200",
         "td_up4": "Pitch Shifter TD +4", "td_dn4": "Pitch Shifter TD -4",
         "sp_up4": "Pitch Shifter spectral +4", "sp_dn4": "Pitch Shifter spectral -4",
         "dpw_studio": "DPW studio (A440)", "dpw_studio_take": "DPW studio (take tuning)",
         "dpw_live": "DPW live (A440)", "psola_up4": "PSOLA shifter +4", "psola_dn4": "PSOLA shifter -4"}


def kind(clip):
    for k in ("vocal_fry", "vibrato", "straight"):
        if k in clip:
            return k
    return "other"


def table(rows, title):
    out = [f"### {title}", "", "| Condition | n | " + " | ".join(COLS) + " |",
           "|---" * (len(COLS) + 2) + "|"]
    for cond in ORDER:
        vals = rows.get(cond)
        if not vals:
            continue
        cells = []
        for c in COLS:
            v = [r[c] for r in vals if r.get(c) is not None]
            cells.append(f"{np.median(v):.2f}" if v else "-")
        out.append(f"| {NAMES[cond]} | {len(vals)} | " + " | ".join(cells) + " |")
    return out + [""]


def main():
    d = json.load(open(sys.argv[1]))
    groups = defaultdict(lambda: defaultdict(list))
    for key, r in d.items():
        version, cond, clip = key.split("/")
        groups[(version, "all")][cond].append(r)
        groups[(version, kind(clip))][cond].append(r)
    lines = []
    for version in ("natural", "synthetic"):
        for k in ("all", "straight", "vibrato", "vocal_fry"):
            if (version, k) in groups:
                lines += table(groups[(version, k)], f"{version}, {k} clips")
    text = "\n".join(lines)
    if len(sys.argv) > 2:
        open(sys.argv[2], "w").write(text + "\n")
    print(text)
    return 0


if __name__ == "__main__":
    sys.exit(main())
