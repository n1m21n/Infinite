#!/usr/bin/env python3
"""B2D gate: run the 2D heavy-document bench and hold it to scripts/bench/b2d_budget.json.

    python3 scripts/bench/b2d_gate.py --binary build/Infinite.app/Contents/MacOS/Infinite [--spec 4096x4096,20]

The bench (src/app/selftest/View2DBench.cpp, INFINITE_VIEW2DBENCH) builds one Scene 2D
document of many pixel layers and prints one BENCH_JSON row. This gate fails when:
  * the bench reports ok=false or prints no row,
  * GPU memory after the first composite (gpu_cooked_mb) is over budget,
  * process memory growth from start to first composite is over budget,
  * off CI only: a timing is over budget (CI's software GL makes wall clock meaningless).
Budgets apply to the budget file's spec; with another --spec only ok and the row are checked.
"""
import argparse, json, os, pathlib, subprocess, sys

HERE = pathlib.Path(__file__).resolve().parent


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--binary", required=True)
    ap.add_argument("--spec")
    ap.add_argument("--budget", default=str(HERE / "b2d_budget.json"))
    ap.add_argument("--out", help="append the row to this .jsonl")
    a = ap.parse_args()
    budget = json.loads(pathlib.Path(a.budget).read_text())
    spec = a.spec or budget["spec"]
    env = dict(os.environ, INFINITE_VIEW2DBENCH=spec)
    try:
        p = subprocess.run([a.binary], env=env, capture_output=True, text=True, timeout=600)
    except subprocess.TimeoutExpired:
        print("B2D FAIL: timed out after 600 s")
        return 1
    rows = [l[len("BENCH_JSON "):] for l in p.stdout.splitlines() if l.startswith("BENCH_JSON ")]
    if not rows:
        print(f"B2D FAIL: no BENCH_JSON row (exit {p.returncode})")
        print((p.stdout + p.stderr)[-3000:])
        return 1
    row = json.loads(rows[-1])
    if a.out:
        with open(a.out, "a") as f:
            f.write(json.dumps(row) + "\n")
    m, t = row["mem"], row["timings_ms"]
    growth = m["footprint_cooked_mb"] - m["footprint_start_mb"]
    print(f"B2D {row['variant']}: gpu {m['gpu_cooked_mb']:.0f} MB, growth {growth:.0f} MB, "
          + ", ".join(f"{k} {v:.1f} ms" for k, v in t.items()))
    fails = []
    if not row.get("ok"):
        fails.append("bench sanity check failed (ok=false)")
    if spec == budget["spec"]:
        if m["gpu_cooked_mb"] > budget["gpu_cooked_mb"]:
            fails.append(f"gpu {m['gpu_cooked_mb']:.0f} MB > {budget['gpu_cooked_mb']} MB")
        if growth > budget["footprint_growth_mb"]:
            fails.append(f"memory growth {growth:.0f} MB > {budget['footprint_growth_mb']} MB")
        if not os.environ.get("CI"):
            for k, lim in budget["timings_ms"].items():
                if t.get(k, 0) > lim:
                    fails.append(f"{k} {t[k]:.1f} ms > {lim} ms")
    for f in fails:
        print("B2D FAIL:", f)
    if not fails:
        print("B2D OK")
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
