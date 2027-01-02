"""Programmatic tables for Technical Report 8 (AI Engine), read directly from data/."""
import json
import pathlib

TABLES = {"hypotheses", "runs", "swarm"}


def _j(d, name):
    return json.loads((pathlib.Path(d) / name).read_text(encoding="utf-8"))


def _table(head, rows, num_cls=False):
    h = "".join(f"<th>{c}</th>" for c in head)
    b = "".join("<tr>" + "".join(f"<td>{c}</td>" for c in r) + "</tr>" for r in rows)
    cls = ' class="rn-num"' if num_cls else ""
    return f'<div class="table-wrap" style="overflow-x:auto"><table{cls}><thead><tr>{h}</tr></thead><tbody>{b}</tbody></table></div>'


def numbers(d):
    hb = _j(d, "c1-haiku-dev-c4base.json")
    hc = _j(d, "c1-haiku-dev-c4.json")
    gb = _j(d, "c1-hydrogen-test-c4base.json")
    gc = _j(d, "c1-hydrogen-test-c4.json")
    sw = _j(d, "c5-swarm-hydrogen-ab.json")
    return {
        "haikuBase": f"{hb['pass']}/{hb['n']} ({hb['pass_rate']*100:.1f}%)",
        "haikuC4": f"{hc['pass']}/{hc['n']} ({hc['pass_rate']*100:.1f}%)",
        "haikuLift": f"+{(hc['pass_rate']-hb['pass_rate'])*100:.1f} pp",
        "hydBase": f"{gb['pass']}/{gb['n']} ({gb['pass_rate']*100:.1f}%)",
        "hydC4": f"{gc['pass']}/{gc['n']} ({gc['pass_rate']*100:.1f}%)",
        "hydLift": f"+{(gc['pass_rate']-gb['pass_rate'])*100:.1f} pp",
        "hydCompBase": f"{gb['compiled_rate']*100:.1f}%",
        "hydCompC4": f"{gc['compiled_rate']*100:.1f}%",
        "hydCloseBase": f"{gb['close_mean']:.3f}",
        "hydCloseC4": f"{gc['close_mean']:.3f}",
        "swSingle": f"{sw['single_pass']}/{sw['n']}",
        "swSwarm": f"{sw['swarm_pass']}/{sw['n']}",
        "swLatRatio": f"{sw['latency_ratio']:.2f}×",
    }


def figures(d, mode, data_url):
    hb = _j(d, "c1-haiku-dev-c4base.json")
    hc = _j(d, "c1-haiku-dev-c4.json")
    gb = _j(d, "c1-hydrogen-test-c4base.json")
    gc = _j(d, "c1-hydrogen-test-c4.json")
    ref = _j(d, "c1-reference-dev.json")
    h1 = _j(d, "c1-haiku-dev.json")
    sw = _j(d, "c5-swarm-hydrogen-ab.json")

    hyp_rows = [
        [
            "<b>H1 (C4 context)</b>",
            "Structured task context (--context) raises pass rate by ≥ 15 pp on dev (39 tasks) and holds on held-out test (81 tasks)",
            f"Haiku dev: {hb['pass']}/{hb['n']} ({hb['pass_rate']*100:.1f}%) → {hc['pass']}/{hc['n']} ({hc['pass_rate']*100:.1f}%, +{(hc['pass_rate']-hb['pass_rate'])*100:.1f} pp); Hydrogen Medium held-out test: {gb['pass']}/{gb['n']} ({gb['pass_rate']*100:.1f}%) → {gc['pass']}/{gc['n']} ({gc['pass_rate']*100:.1f}%, +{(gc['pass_rate']-gb['pass_rate'])*100:.1f} pp; compile {gb['compiled_rate']*100:.1f}% → {gc['compiled_rate']*100:.1f}%)",
            "<b>Confirmed (PASS)</b>",
        ],
        [
            "<b>H2 (C5 swarm)</b>",
            "Splitting multi-domain A/V briefs across parallel domain specialists beats a single agent on pass rate without > 3× latency",
            f"Hydrogen Medium 10-task A/V suite: single {sw['single_pass']}/{sw['n']} ({sw['single_mean_ms']} ms) vs. swarm {sw['swarm_pass']}/{sw['n']} ({sw['swarm_mean_ms']} ms, {sw['latency_ratio']:.2f}× latency); Haiku pilot: 1/2 single vs. 0/2 swarm",
            "<b>Killed (FAIL)</b>",
        ],
    ]

    run_rows = []
    for label, split, rec in [
        ("Reference oracle", "dev", ref),
        ("Haiku 5.5 one-shot (c1_bench)", "dev", h1),
        ("Haiku 5.5, no C4 context", "dev", hb),
        ("<b>Haiku 5.5 + C4 context</b>", "dev", hc),
        ("Gemini Hydrogen (Medium), no C4 context", "held-out test", gb),
        ("<b>Gemini Hydrogen (Medium) + C4 context</b>", "held-out test", gc),
    ]:
        run_rows.append([
            label,
            split,
            str(rec["n"]),
            f"{rec['pass']} / {rec['n']} ({rec['pass_rate']*100:.1f}%)",
            f"{rec['compiled_rate']*100:.1f}%",
            f"{rec['close_mean']:.4f}",
        ])

    sw_rows = []
    for r in sw["rows"]:
        err = (r["swarm"]["errors"][0] if r["swarm"]["errors"] else "")[:64]
        sw_rows.append([
            r["id"],
            "PASS" if r["single"]["ok"] else "FAIL",
            f"{r['single']['ms']} ms",
            "PASS" if r["swarm"]["ok"] else "FAIL",
            f"{r['swarm']['ms']} ms ({r['swarm']['n_slices']} sl)",
            err or "—",
        ])

    return {
        "hypotheses": (
            _table(["ID", "Pre-registered hypothesis", "Measured result", "Verdict"], hyp_rows),
            "Pre-registered hypotheses H1 (C4 context) and H2 (C5 swarm) on bench_v3@c111a8fc and the 10-task multi-domain A/V suite.",
        ),
        "runs": (
            _table(["Condition", "Split", "n", "Pass", "Compiled", "Closeness"], run_rows, num_cls=True),
            "Full bench_v3@c111a8fc results across dev (n = 39, Haiku 5.5) and held-out test (n = 81, Gemini Hydrogen Medium).",
        ),
        "swarm": (
            _table(["Task", "Single", "Single ms", "C5 Swarm", "Swarm ms", "Shared failure cause"], sw_rows, num_cls=True),
            "H2 C5 Swarm vs. Single-Call A/B on 10 multi-domain audio-visual tasks (Gemini Hydrogen Medium, graded via headless Infinite --edit + --frame + --audio-summary; data/c5-swarm-hydrogen-ab.json).",
        ),
    }
