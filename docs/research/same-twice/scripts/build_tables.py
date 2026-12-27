#!/usr/bin/env python3
"""Writes the numbers and tables of the paper from data/: python3 build_tables.py. No app needed."""
import json, pathlib

HERE = pathlib.Path(__file__).resolve().parent
DATA, OUT = HERE.parent / "data", HERE.parent / "paper/tables"
RUNS = {"calibration before": "calibration_before", "held out before": "held_out_before", "held out after": "held_out_after"}
CONDITIONS = ("again", "used", "busy", "other path")
pc = lambda x: f"{100 * x:.1f}"


def main():
    OUT.mkdir(parents=True, exist_ok=True)
    corpus = json.loads((DATA / "corpus.json").read_text())
    macros = {"scalibration": len(corpus["calibration"]), "sheld": len(corpus["held_out"])}
    rows = []
    for name, stem in RUNS.items():
        path = DATA / f"{stem}_scores.json"
        if not path.exists():
            continue
        s = json.loads(path.read_text())
        cell = lambda c: "{} of {}".format(s["conditions"][c]["same"], sum(s["conditions"][c][k] for k in ("same", "close", "different", "error")))
        m = s["missed_by_the_usual_test"]
        rows.append([name, s["patches"], *map(cell, CONDITIONS), f"{m['missed']} of {m['passed']}", pc(s["same_in_all_three"][0])])
    head = ["Run", "Pieces", "Again", "Used", "Busy", "Other path", "Missed by the usual test", "Same in all three (\\%)"]
    body = " \\\\\n".join(" & ".join(map(str, r)) for r in rows)
    (OUT / "conditions.tex").write_text("% written by scripts/build_tables.py\n\\begin{tabular}{lrrrrrrr}\n\\toprule\n"
                                       f"{' & '.join(head)} \\\\\n\\midrule\n{body}{' ' + chr(92) * 2 if rows else ''}\n\\bottomrule\n\\end{{tabular}}\n")
    (OUT / "numbers.tex").write_text("% written by scripts/build_tables.py\n" + "".join(f"\\newcommand{{\\{k}}}{{{v}}}\n" for k, v in macros.items()))


if __name__ == "__main__":
    main()
