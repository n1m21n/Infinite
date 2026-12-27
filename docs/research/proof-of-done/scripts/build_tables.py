#!/usr/bin/env python3
"""Writes every number and table of the paper from data/ here and in ../relative-goals: python3 build_tables.py. No app needed."""
import json, pathlib

HERE = pathlib.Path(__file__).resolve().parent
FIRST, SECOND = HERE.parent / "data", HERE.parents[1] / "relative-goals/data"
OUT = HERE.parent / "paper/tables"
load = lambda d, name: json.loads((d / f"{name}.json").read_text())
pc = lambda x, d=1: f"{100 * x:.{d}f}"
span = lambda v: f"{pc(v[0])} to {pc(v[1])}"


def table(name, spec, head, rows):
    body = " \\\\\n".join(" & ".join(map(str, r)) for r in rows)
    (OUT / f"{name}.tex").write_text(f"% written by scripts/build_tables.py\n\\begin{{tabular}}{{{spec}}}\n\\toprule\n{' & '.join(head)} \\\\\n\\midrule\n{body} \\\\\n\\bottomrule\n\\end{{tabular}}\n")


def main():
    OUT.mkdir(parents=True, exist_ok=True)
    s = load(FIRST, "held_out_scores")
    names = {"P0": "believe the agent", "P1": "the goal's check after the edit", "P2": "the check, and only the asked node changed in the text",
             "P3": "the proof", "P4": "the proof and the text rule", "P3_one_kind": "the proof, one kind of output"}
    table("first", "lrlrl", ["Policy", "Catches", "95\\,\\% CI", "Refuses good", "95\\,\\% CI"],
          [[n, pc(s["policies"][k]["catch"]), span(s["policies"][k]["catch_95"]), pc(s["policies"][k]["false_reject"]), span(s["policies"][k]["false_reject_95"])] for k, n in names.items()])
    macros = {"firstPatches": s["patches"], "firstGood": s["edits"]["good"], "firstWrong": s["edits"]["wrong"],
              "firstCatch": pc(s["policies"]["P3"]["catch"]), "firstRefuse": pc(s["policies"]["P3"]["false_reject"]),
              "firstLineCatch": pc(s["policies"]["P1"]["catch"])}
    for tag in ("T", "U"):
        if not (SECOND / f"{tag}_scores.json").exists():
            continue
        r, b = load(SECOND, f"{tag}_scores"), load(SECOND, f"{tag}_baselines")
        v = r["rates"]
        macros.update({f"{tag}pieces": r["pieces_judged"], f"{tag}set": r["pieces_in_set"], f"{tag}good": r["edits"]["good"], f"{tag}wrong": r["edits"]["wrong"],
                       f"{tag}refuse": pc(v["relative rejects good"]["value"]), f"{tag}refuseCI": span(v["relative rejects good"]["95"]),
                       f"{tag}lineRefuse": pc(v["line rejects good"]["value"]), f"{tag}lineRefuseCI": span(v["line rejects good"]["95"]),
                       f"{tag}catch": pc(v["relative catches wrong"]["value"]), f"{tag}catchCI": span(v["relative catches wrong"]["95"]),
                       f"{tag}p": b["sign test p"]})
        table(f"second{tag}", "lrr", ["Policy", "Good edits refused", "Wrong edits caught"],
              [[k, "{} of {}".format(*x["good refused"]), "{} of {}".format(*x["wrong caught"])] for k, x in b["policies"].items()])
    (OUT / "numbers.tex").write_text("% written by scripts/build_tables.py\n" + "".join(f"\\newcommand{{\\{k}}}{{{v}}}\n" for k, v in macros.items()))


if __name__ == "__main__":
    main()
