#!/usr/bin/env python3
"""Memory gate for small laptops: does Infinite's memory keep growing while a patch runs?

    python3 scripts/bench/mem_gate.py --binary build-linux/Infinite [--minutes 3]

Two runs of the existing benches (docs/plans/perf/benchmark-suite.md), no new fixtures:
  * B5 empty (INFINITE_BENCH_B5EMPTY): the app with an empty patch. Reported only.
  * B7 soak (INFINITE_BENCH_B7, the B3 live scene for --minutes): process memory (RSS) every 10 s.
    Growth is the median of the samples after the warm-up against the median of the last ones.

Fails (exit 1) only when the soak's memory grows by more than --max-growth-mb AND more than
--max-growth-pct: a leak that would fill a 4 GB laptop over a long session. Absolute sizes are
printed and written to the job summary but never fail, because CI's software GL (llvmpipe) holds
memory a real GPU driver would not. A run that prints no row is reported and does not fail, so a
runner without audio or a display does not turn the build red for a reason that is not a leak.
"""
import argparse, json, os, statistics, subprocess, sys

WARMUP_S = 60.0
SPAN_S = 30.0


def run(binary, env_add, exitafter, timeout):
    env = dict(os.environ, INFINITE_EXITAFTER=str(exitafter), **env_add)
    try:
        p = subprocess.run([binary], env=env, capture_output=True, text=True, timeout=timeout)
    except subprocess.TimeoutExpired:
        return None, f"timed out after {timeout} s"
    rows = [l[len("BENCH_JSON "):] for l in p.stdout.splitlines() if l.startswith("BENCH_JSON ")]
    if not rows:
        return None, f"no BENCH_JSON row (exit {p.returncode})\n" + (p.stdout + p.stderr)[-2000:]
    return json.loads(rows[-1]), ""


def soak_growth(row):
    """(first MB, last MB, growth MB, growth %, peak MB) from the soak samples, or None if too few."""
    samples = (row.get("soak") or {}).get("samples") or []
    pts = [(s["t_s"], s["rss_mb"]) for s in samples if s.get("rss_mb") is not None]
    if len(pts) < 4:
        return None
    end = pts[-1][0]
    first = [r for t, r in pts if WARMUP_S <= t < WARMUP_S + SPAN_S]
    last = [r for t, r in pts if t > end - SPAN_S]
    if not first or not last:
        return None
    a, b = statistics.median(first), statistics.median(last)
    return a, b, b - a, (b - a) / a * 100.0 if a > 0 else 0.0, max(r for _, r in pts)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--binary", required=True)
    ap.add_argument("--minutes", type=float, default=3.0)
    ap.add_argument("--max-growth-mb", type=float, default=64.0)
    ap.add_argument("--max-growth-pct", type=float, default=10.0)
    a = ap.parse_args()
    if a.minutes * 60.0 < WARMUP_S + 2 * SPAN_S:
        print(f"mem gate: --minutes must cover {WARMUP_S + 2 * SPAN_S:.0f} s (warm-up and two windows)")
        return 2

    lines = ["### Memory on a small laptop (scripts/bench/mem_gate.py)", ""]
    fail = False

    empty, err = run(a.binary, {"INFINITE_BENCH_B5EMPTY": "1"}, 400, 300)
    if empty:
        lines.append(f"- Empty patch: {empty['mem']['rss_mb']:.0f} MB")
    else:
        lines.append(f"- Empty patch: no result ({err.splitlines()[0]})")
        print("mem gate: B5 empty:", err)

    secs = int(a.minutes * 60)
    soak, err = run(a.binary, {"INFINITE_BENCH_B7": "1", "INFINITE_BENCH_B7MINUTES": f"{a.minutes:g}",
                               "INFINITE_BENCH_VISIBLE": "1"}, secs * 250, secs + 300)
    g = soak_growth(soak) if soak else None
    if g:
        first, last, mb, pct, peak = g
        over = mb > a.max_growth_mb and pct > a.max_growth_pct
        fail = fail or over
        lines.append(f"- Live scene for {a.minutes:g} min: {first:.0f} MB after warm-up, {last:.0f} MB at the end "
                     f"({mb:+.0f} MB, {pct:+.1f}%), peak {peak:.0f} MB"
                     + (f". Over the limit of {a.max_growth_mb:.0f} MB and {a.max_growth_pct:.0f}%." if over else ""))
    else:
        lines.append("- Live scene: no result" + (f" ({err.splitlines()[0]})" if err else " (too few samples)"))
        if err:
            print("mem gate: B7 soak:", err)

    print("\n".join(lines))
    summary = os.environ.get("GITHUB_STEP_SUMMARY")
    if summary:
        with open(summary, "a") as f:
            f.write("\n".join(lines) + "\n")
    return 1 if fail else 0


if __name__ == "__main__":
    sys.exit(main())
