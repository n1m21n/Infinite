"""Tables of the report, read from data/. figures(data_dir, mode, data_url) returns {name: (body_html, caption_html)}."""
import json, pathlib

TABLES = {"marks", "agree", "causes", "cost", "third"}


def _j(d, name):
    return json.loads((pathlib.Path(d) / f"{name}.json").read_text(encoding="utf-8"))


def _rows(d, name):
    return [json.loads(l) for l in open(pathlib.Path(d) / f"{name}.jsonl", encoding="utf-8")]


def _table(head, rows):
    h = "".join(f"<th>{c}</th>" for c in head)
    b = "".join("<tr>" + "".join(f"<td>{c}</td>" for c in r) + "</tr>" for r in rows)
    return f'<div class="table-wrap" style="overflow-x:auto"><table><thead><tr>{h}</tr></thead><tbody>{b}</tbody></table></div>'


def _sets(d):
    b, a = _j(d, "held_out_before_scores"), _j(d, "held_out_after_scores")
    ob, oa = _j(d, "others_held_out_before_scores"), _j(d, "others_held_out_after_scores")
    out = [("Random", b["random"], a["random"]), ("Shipped kernels", b["written"], a["written"])]
    return out + [(n, ob[k], oa[k]) for n, k in (("MilkDrop (music)", "music"), ("Shadertoy (picture)", "picture"), ("Faust (sound)", "sound"), ("All outside lines", "others"))]


def numbers(d):
    b, ob = _j(d, "held_out_before_scores"), _j(d, "others_held_out_before_scores")
    hb = _j(d, "home_held_out_before_scores")
    return {"writtenBad": f"{100 * (1 - b['written']['agrees']['value']):.1f}", "othersBad": f"{100 * (1 - ob['others']['agrees']['value']):.1f}",
            "homeLines": str(hb["lines"] - hb["not read"]), "homeKernels": str(hb["kernels"]), "homeBad": f"{100 * hb['do not agree']:.1f}",
            "homeMissing": str(hb["not accepted"]), "homeNumbers": str(hb["other numbers"])}


def figures(d, mode, data_url):
    def ci(x):
        v = x["agrees"]
        if v["value"] == 1:
            return f"{100 * 0.025 ** (1 / v['n']):.1f} to 100"
        lo, hi = v.get("95 by source", v["95"])
        return f"{100 * lo:.1f} to {100 * hi:.1f}"

    agree = _table(["Set", "Lines", "Before", "95 % interval", "After", "95 % interval"],
                   [[n, f"{x['agrees']['n']:,}", f"{100 * x['agrees']['value']:.1f}", ci(x), f"{100 * y['agrees']['value']:.2f}", ci(y)] for n, x, y in _sets(d)])
    causes = _j(d, "held_out_before_causes"), _j(d, "others_held_out_before_causes")
    names = {"a function is missing in sound": "function missing in sound", "a function is missing in number": "function missing as a number", "divided by zero": "x / 0",
             "remainder of zero": "remainder by 0", "power without an answer": "power without a real answer", "log at or under zero": "log x, x ≤ 0",
             "too big for single precision": "too large for single precision", "limits the wrong way round": "clamp, low &gt; high", "root of a negative": "√x, x &lt; 0",
             "angle of nothing": "atan2 on an axis"}
    crows = [[n] + [c["met"].get(k, 0) for c in causes] for k, n in names.items()]
    crows.append(["<b>lines that disagree</b>"] + [f"<b>{c['lines that do not agree']}</b>" for c in causes])
    cost = _j(d, "shipped_scores")
    costrows = [[n, cost[k]["n"], f"{100 * cost[k]['same as before']:.0f} %", f"{cost[k]['median cost, after over before']:.3f} ({cost[k]['95'][0]:.3f} to {cost[k]['95'][1]:.3f})"]
                for n, k in (("Pixel", "pixel"), ("Shape", "element"), ("Synth", "synth"), ("Audio effect", "effect"))]
    rows = _rows(d, "lines3_held_out_after3_lines")
    third = []
    for label, kind in (("Vectors", "vector"), ("Noise over space", "noise")):
        k = [r for r in rows if r["kind"] == kind]
        third.append([label, len(k), sum(r["agrees"] for r in k), sum("sound" in r["not_accepted"] for r in k), sum("number" in r["not_accepted"] for r in k), sum(not r["apart"] for r in k)])
    agreed = lambda i: {n: s[i]["agrees"]["value"] for n, *s in _sets(d)}
    after = agreed(1)
    marks = [["H1", "at least 5 % of shipped lines disagree before", "met"],
             ["H2", "10 causes or fewer explain 90 % of practice lines that disagree", "met"],
             ["H3", "after: 99 % of random and of shipped lines agree", f"<b>missed</b>: random {100 * after['Random']:.1f} %"],
             ["H4", "picture and sound kernels at most 3 % slower", "<b>missed</b>: 3.6 %"],
             ["H5", "95 % of shipped kernels give the same output", "met: all"],
             ["R1", "at least 5 % of outside lines disagree before", "met"],
             ["R2", "after: 99 % of outside lines agree", "met"],
             ["R3", "after: 99 % agree in all five places", "met"],
             ["R4", "the same with a second driver", "met"],
             ["R5", "at home values, at least 2 % disagree before", "met, mostly by missing functions"],
             ["R6", "99 % of vector lines agree in five places", f"<b>missed</b>: {third[0][2]} of {third[0][1]}"],
             ["R7", "99 % of noise lines agree in five places", f"<b>missed</b>: {third[1][2]} of {third[1][1]}"]]
    link = lambda f: f'<a href="{data_url}/{f}">{f}</a>'
    return {
        "marks": (_table(["Mark", "Registered before the run", "Result"], marks), "The twelve pass marks. Four were missed."),
        "agree": (agree, "Held-out lines that agree in number, sound, point and pixel, in per cent. For outside lines &ldquo;after&rdquo; also includes graphics points."),
        "causes": (_table(["Met by a line that disagrees", "Random and shipped", "Outside"], crows), "What a disagreeing line meets at a place where it differs, held-out sets before the repair. A line can meet several."),
        "cost": (_table(["Kernels", "Number", "Same output", "Cost, after / before"], costrows), "Shipped kernels before and after the repair: output compared at 400 to 1,000 places each; cost is the median ratio of the best of nine runs, taken in turns."),
        "third": (_table(["Lines", "Number", "Agree", "Refused by sound", "Refused by number", "Same where accepted"], third), f"Third round, held-out lines, five places. Rows: {link('lines3_held_out_after3_lines.jsonl')}."),
    }
