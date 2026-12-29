#!/usr/bin/env python3
"""Writes every number and table of the paper from data/: python3 build_tables.py. No app needed."""
import json, pathlib

import lines

OUT = lines.HERE.parent / "paper" / "tables"
load = lambda name: json.loads((lines.DATA / f"{name}.json").read_text())
pc = lambda x, d=1: f"{100 * x:.{d}f}"
span = lambda v: f"{pc(v[0])} to {pc(v[1])}"


def table(name, spec, head, rows):
    body = " \\\\\n".join(" & ".join(map(str, r)) for r in rows)
    (OUT / f"{name}.tex").write_text(f"% written by scripts/build_tables.py\n\\begin{{tabular}}{{{spec}}}\n\\toprule\n{' & '.join(head)} \\\\\n\\midrule\n{body} \\\\\n\\bottomrule\n\\end{{tabular}}\n")


if __name__ == "__main__":
    OUT.mkdir(parents=True, exist_ok=True)
    b, a = load("held_out_before_scores"), load("held_out_after_scores")
    ob, oa = load("others_held_out_before_scores"), load("others_held_out_after_scores")
    five = load("held_out_five_scores")["written"]
    sets = [("Random", b["random"], a["random"]), ("Shipped kernels", b["written"], a["written"])]
    sets += [(n, ob[k], oa[k]) for n, k in (("MilkDrop (music)", "music"), ("Shadertoy (picture)", "picture"), ("Faust (sound)", "sound"), ("All outside lines", "others"))]
    # drawing again says nothing when every line agrees: then the exact lower end for n lines
    ci = lambda x: f"{pc(0.025 ** (1 / x['agrees']['n']))} to 100" if x["agrees"]["value"] == 1 else span(x["agrees"].get("95 by source", x["agrees"]["95"]))
    table("agree", "lrrlrl", ["Set", "$n$", "Before", "95\\,\\% CI", "After", "95\\,\\% CI"],
          [[n, f"{x['agrees']['n']:,}", pc(x["agrees"]["value"]), ci(x), pc(y["agrees"]["value"], 2), ci(y)] for n, x, y in sets])
    causes = load("held_out_before_causes"), load("others_held_out_before_causes")
    names = {"a function is missing in sound": "function missing in sound", "a function is missing in number": "function missing as a number", "divided by zero": "$x/0$", "remainder of zero": "remainder by 0",
             "power without an answer": "power without a real answer", "log at or under zero": "$\\log x$, $x\\le 0$", "too big for single precision": "too large for single precision",
             "limits the wrong way round": "clamp, low $>$ high", "root of a negative": "$\\sqrt{x}$, $x<0$", "angle of nothing": "atan2 on an axis"}
    table("causes", "lrr", ["Met by a line that disagrees", "Random+shipped", "Outside"], [[n] + [c["met"].get(k, 0) for c in causes] for k, n in names.items()] + [["\\midrule lines that disagree"] + [c["lines that do not agree"] for c in causes]])
    cost = load("shipped_scores")
    table("cost", "lrrl", ["Kernels", "$n$", "Same output", "Cost, after/before"],
          [[n, cost[k]["n"], pc(cost[k]["same as before"], 0) + "\\,\\%", f"{cost[k]['median cost, after over before']:.3f} ({cost[k]['95'][0]:.3f} to {cost[k]['95'][1]:.3f})"] for n, k in (("Pixel", "pixel"), ("Shape", "element"), ("Synth", "synth"), ("Audio effect", "effect"))])
    hb, ha = load("home_held_out_before_scores"), load("home_held_out_after_scores")
    n = hb["lines"] - hb["not read"]
    soft = {}
    for k, f in (("softWritten", "held_out_softpipe_scores"), ("softOthers", "others_held_out_softpipe_scores")):
        if (lines.DATA / f"{f}.json").exists():
            v = load(f)["written" if k == "softWritten" else "others"]["agrees"]
            soft[k] = f"{round(v['value'] * v['n']):,} of {v['n']:,}"
    macros = {"homeLines": n, "homeKernels": hb["kernels"], "homeBad": pc(hb["do not agree"]), "homeCI": span(hb["95 by kernel"]), "homeMissing": hb["not accepted"], "homeNumbers": hb["other numbers"],
              "homeAfter": pc(ha["do not agree"]), "writtenBad": pc(1 - b["written"]["agrees"]["value"]), "othersBad": pc(1 - ob["others"]["agrees"]["value"]),
              "othersCI": f"{pc(1 - ob['others']['agrees']['95 by source'][1])} to {pc(1 - ob['others']['agrees']['95 by source'][0])}", "othersFiles": ob["others"]["agrees"]["sources"],
              "fiveWritten": f"{round(five['agrees']['value'] * five['agrees']['n']):,} of {five['agrees']['n']:,}", "fiveOthers": f"{round(oa['others']['agrees']['value'] * oa['others']['agrees']['n']):,} of {oa['others']['agrees']['n']:,}",
              "softWritten": "\\textbf{pending}", "softOthers": "\\textbf{pending}", **soft}
    (OUT / "numbers.tex").write_text("% written by scripts/build_tables.py\n" + "".join(f"\\newcommand{{\\{k}}}{{{v}}}\n" for k, v in macros.items()))
    rows = [[json.loads(l) for l in open(lines.DATA / "lines3_held_out_after3_lines.jsonl")]][0]
    third = []
    for label, kind in (("Vectors", "vector"), ("Noise over space", "noise")):
        k = [r for r in rows if r["kind"] == kind]
        third.append([label, len(k), sum(r["agrees"] for r in k), sum("sound" in r["not_accepted"] for r in k), sum("number" in r["not_accepted"] for r in k), sum(not r["apart"] for r in k)])
    table("third", "lrrrrr", ["Lines", "$n$", "Agree", "Refused by sound", "Refused by number", "Same where accepted"], third)
    bars = lambda i: " ".join(f"({x[i]['agrees']['value'] * 100:.2f},{{{x[0]}}})" for x in sets[:5])
    (OUT / "bars.tex").write_text(f"% written by scripts/build_tables.py\n\\addplot coordinates {{{bars(1)}}};\n\\addplot coordinates {{{bars(2)}}};\n")
