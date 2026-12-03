#!/usr/bin/env python3
"""Bug benchmark candidates (plan section 6): fix commits that ship their own guard.

  bench_pick.py [--since 2026-06-01] [--limit 60]

A candidate is a non-merge commit on main that
  - says it fixes something (fix / crash / NaN / hang / leak / race / stuck / lost ...),
  - changes production code (src/, not src/app/selftest/), Linux-buildable (no .mm/.metal only),
  - and in the same commit adds or changes a guard: a self-test file or tests/corpus/.
The guard is what the benchmark expects to catch the bug once the production hunks are
reverted, so a fix without one cannot be scored and is skipped.

Prints TSV: sha, kind, src files, guard files, subject. kind is a keyword guess
(crash, nan, hang, race, data-loss, ui, invariant); bench.tsv freezes the chosen 10.
"""
import argparse
import re
import subprocess

FIX = re.compile(r"\b(fix|fixes|fixed|crash|nan|inf\b|hang|freeze|deadlock|leak|race|stuck|lost|loses|corrupt|wrong|broke|regress)", re.I)
KINDS = [
    ("crash", r"crash|segv|abort|null|use-after|out of bounds|overflow"),
    ("nan", r"\bnan\b|\binf\b|denormal|silence|blow"),
    ("hang", r"hang|freeze|deadlock|spin|stall|timeout"),
    ("race", r"race|thread|atomic|lock"),
    ("data-loss", r"save|load|reload|lost|loses|undo|redo|corrupt|round.?trip|uid"),
    ("ui", r"click|drag|menu|button|panel|window|scroll|hover|focus|ui\b"),
]


def git(*a):
    return subprocess.run(["git"] + list(a), capture_output=True, text=True).stdout


def kind_of(subject):
    for k, rx in KINDS:
        if re.search(rx, subject, re.I):
            return k
    return "invariant"


def is_guard(f):
    return f.startswith("src/app/selftest/") or f.startswith("tests/")


def is_prod(f):
    return f.startswith("src/") and not f.startswith("src/app/selftest/") and f.endswith((".cpp", ".h", ".hpp", ".c"))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--since", default="2026-06-01")
    ap.add_argument("--limit", type=int, default=60)
    ap.add_argument("--ref", default="main")
    a = ap.parse_args()
    log = git("log", a.ref, "--no-merges", f"--since={a.since}", "--format=%h\t%s")
    n = 0
    for ln in log.splitlines():
        sha, _, subj = ln.partition("\t")
        if not FIX.search(subj):
            continue
        files = [f for f in git("show", "--format=", "--name-only", sha).splitlines() if f]
        prod = [f for f in files if is_prod(f)]
        guard = [f for f in files if is_guard(f)]
        if not prod or not guard or len(prod) > 6:
            continue  # nothing to revert, nothing to catch it, or too broad to revert cleanly
        print("\t".join([sha, kind_of(subj), ",".join(prod), ",".join(guard), subj[:110]]))
        n += 1
        if n >= a.limit:
            break


if __name__ == "__main__":
    main()
