#!/usr/bin/env python3
"""Which driver tests a diff needs (test impact selection, Block 1).

Three layers, first match wins nothing - every layer adds:
  1. ownership  - a self-test whose INFINITE_<NAME> switch is read in a changed file
                  (other than the Startup.cpp gate list) is selected. Derived from
                  the source every run, so it cannot drift.
  2. rules      - impact.tsv: one regex per line -> sets (tier1, a driver group,
                  full, crawl, journeys). It replaces the three hand maps
                  (driver.sh --auto, crawl SOURCES, the pre-push V2D regex).
  3. fallback   - a changed src/ file no rule or owner covers selects the full
                  suite for push and tier1 for commit, so a miss costs time, never a bug.

Block 3 swaps layer 2 for a coverage map built in CI.
  select_tests.py [--base REF] [--files a,b] [--tier commit|push]
"""
import os
import re
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", ".."))
RULES = os.path.join(HERE, "impact.tsv")
GATE_FILES = {"src/app/Startup.cpp", "src/main.cpp"}
COMMIT_CAP = 25  # owned + rule tests kept in the commit tier, on top of tier1 (~60 s total)
ENV = re.compile(r'"INFINITE_([A-Z0-9_]+)"')


def git(*args):
    try:
        return subprocess.run(["git"] + list(args), cwd=ROOT, capture_output=True, text=True, timeout=20).stdout
    except Exception:
        return ""


def changed_files(base=""):
    if base:
        out = git("diff", "--name-only", f"{base}...HEAD") + git("diff", "--name-only", "HEAD")
    else:
        up = git("rev-parse", "--abbrev-ref", "--symbolic-full-name", "@{u}").strip()
        rng = f"{up}...HEAD" if up else "HEAD"
        out = git("diff", "--name-only", rng) + git("diff", "--name-only", "HEAD") + git("diff", "--name-only", "--cached")
    out += "\n".join(ln[3:] for ln in git("status", "--porcelain").splitlines() if ln.startswith("??"))
    return sorted({f.strip() for f in out.splitlines() if f.strip()})


def load_rules(path=RULES):
    rules = []
    for ln in open(path):
        if not ln.strip() or ln.startswith("#"):
            continue
        f = ln.rstrip("\n").split("\t")
        rules.append((re.compile(f[0]), [s.strip() for s in f[1].split(",") if s.strip()], f[2] if len(f) > 2 else ""))
    return rules


def ownership(catalog_names):
    """{file: {TESTNAME}} for every self-test switch read outside the gate files."""
    owners = {}
    for d, _, fs in os.walk(os.path.join(ROOT, "src")):
        for f in fs:
            if not f.endswith((".cpp", ".mm", ".h")):
                continue
            p = os.path.join(d, f)
            rel = os.path.relpath(p, ROOT)
            if rel in GATE_FILES:
                continue
            try:
                text = open(p, errors="replace").read()
            except OSError:
                continue
            hits = {m for m in ENV.findall(text) if m in catalog_names}
            if hits:
                owners[rel] = hits
    return owners


class Selection:
    def __init__(self, files, catalog, rules, owners):
        self.files, self.catalog = files, catalog
        self.sets = {}
        for s, spec in catalog:
            self.sets.setdefault(s, []).append(spec.split(":")[0])
        self.names = {spec.split(":")[0] for _, spec in catalog}
        self.owned, self.ruled, self.unmatched, self.why = set(), set(), [], []
        for f in files:
            hit = False
            for t in owners.get(f, ()):
                self.owned.add(t)
                hit = True
            if owners.get(f):
                self.why.append(f"{f}: owns {','.join(sorted(owners[f]))[:80]}")
            for rx, sets, src in rules:
                if rx.search(f):
                    self.ruled.update(sets)
                    self.why.append(f"{f}: rule {rx.pattern[:50]} -> {','.join(sets)}")
                    hit = True
            if not hit and f.startswith("src/"):
                self.unmatched.append(f)
        if self.unmatched:
            self.why.append(f"no owner or rule for {len(self.unmatched)} src file(s): {', '.join(self.unmatched[:4])} -> full fallback")

    def _from_sets(self, sets):
        out = []
        for s in sets:
            out += self.sets.get(s, [])
        return out

    def tests_for(self, tier):
        sets = set(self.ruled)
        if tier == "push" and ("full" in sets or self.unmatched):
            names = self.sets.get("full", [])
        else:
            named = sorted(s for s in sets if s in self.names)  # a rule may name tests directly
            group = [s for s in sets if s not in ("full", "crawl", "journeys") and s not in self.names]
            extra = sorted(self.owned) + named + self._from_sets(group)
            if tier == "commit":
                extra = sorted(self.owned) + named + [t for t in self._from_sets(group) if t not in self.owned]
                extra = extra[:COMMIT_CAP]
            names = self.sets.get("tier1", []) + extra
        seen, out = set(), []
        for n in names:
            if n not in seen:
                seen.add(n)
                out.append(n)
        return out

    def budgeted(self, tier, budget_s, times=None, hot=()):
        """-> (run, deferred). Order: owned, tests that failed before (hot), the rest cheapest
        first; cut where the summed median time passes budget_s. Deferred tests go to night."""
        times = times if times is not None else load_times()
        want = self.tests_for(tier)
        owned = set(self.owned)
        named = {s for s in self.ruled if s in self.names}  # a rule names the test itself: more specific than a group
        rank = lambda t: (0 if t in owned else 1 if t in named or t in hot or t.split("@")[0] in hot else 2,
                          times.get(t, DEFAULT_SECS))
        run, deferred, used = [], [], 0.0
        for t in sorted(want, key=rank):
            c = times.get(t, DEFAULT_SECS)
            if used + c <= budget_s or not run:
                run.append(t)
                used += c
            else:
                deferred.append(t)
        self.est = used
        return run, deferred

    def lanes(self):
        return sorted(s for s in self.ruled if s in ("crawl", "journeys"))

    def explain(self):
        lines = [f"# {len(self.files)} changed file(s)"] + ["#  " + w for w in self.why[:40]]
        if self.lanes():
            lines.append("# also run lanes: " + ",".join(self.lanes()))
        return "\n".join(lines)


DEFAULT_SECS = 9.0  # measured 2026-11-29: 26 driver tests in 240 s on the M2


def times_path():
    from hunt import ledger_path
    return os.path.join(os.path.dirname(ledger_path()), "test-times.tsv")


def load_times(path=None):
    """{test: median seconds} from driver.sh HUNT_TIMES lines."""
    path = path or times_path()
    seen = {}
    if os.path.exists(path):
        for ln in open(path):
            f = ln.rstrip("\n").split("\t")
            if len(f) >= 2:
                try:
                    seen.setdefault(f[0], []).append(float(f[1]))
                except ValueError:
                    pass
    return {k: sorted(v)[len(v) // 2] for k, v in seen.items()}


def hot_tests():
    """Tests that failed in a cached CI log (replay_ci.py) or are in the ledger: run them first."""
    out = set()
    cache = os.path.join(ROOT, "build", "hunt", "ci-cache")
    if os.path.isdir(cache):
        for f in os.listdir(cache):
            out.update(n for _, n in re.findall(r"\[(FAIL|CRASH)\]\s+([A-Z0-9_@]+)", open(os.path.join(cache, f), errors="replace").read()))
    try:
        from hunt import load_ledger, ledger_path
        for v in load_ledger(ledger_path()).values():
            m = re.search(r"@ driver @ (\S+)", v[7])
            if m:
                out.add(m.group(1))
    except Exception:
        pass
    return out


def select(base="", files=None, catalog=None):
    if catalog is None:
        from hunt import catalog as cat
        catalog = cat()
    names = {spec.split(":")[0] for _, spec in catalog}
    return Selection(files if files is not None else changed_files(base), catalog, load_rules(), ownership(names))


def selftest():
    cat = [("tier1", "SMOKETEST:1"), ("audio", "AUDIOTEST:60"), ("full", "SMOKETEST:1"), ("full", "AUDIOTEST:60"),
           ("full", "MACROTEST:30"), ("full", "UITEST:30"), ("ui", "UITEST:30")]
    rules = [(re.compile(r"^src/audio/"), ["audio"], "t"), (re.compile(r"^src/core/Patch\.cpp$"), ["full"], "t")]
    owners = {"src/app/frame/FrameTests1.cpp": {"MACROTEST"}}
    s = Selection(["src/audio/Mixer.cpp"], cat, rules, owners)
    assert s.tests_for("push") == ["SMOKETEST", "AUDIOTEST"], s.tests_for("push")
    s = Selection(["src/app/frame/FrameTests1.cpp"], cat, rules, owners)
    assert s.tests_for("commit") == ["SMOKETEST", "MACROTEST"], s.tests_for("commit")
    s = Selection(["src/core/Patch.cpp"], cat, rules, owners)
    assert set(s.tests_for("push")) == {"SMOKETEST", "AUDIOTEST", "MACROTEST", "UITEST"}
    s = Selection(["src/weird/New.cpp"], cat, rules, owners)
    assert s.unmatched and len(s.tests_for("push")) == 4 and s.tests_for("commit") == ["SMOKETEST"]
    s = Selection(["docs/readme.md"], cat, rules, owners)
    assert s.tests_for("push") == ["SMOKETEST"]
    # budget: owned first, then hot, then cheapest; the rest deferred
    s = Selection(["src/core/Patch.cpp", "src/app/frame/FrameTests1.cpp"], cat, rules, owners)
    run, later = s.budgeted("push", 20, times={"SMOKETEST": 2, "AUDIOTEST": 15, "MACROTEST": 10, "UITEST": 5}, hot={"UITEST"})
    assert run == ["MACROTEST", "UITEST", "SMOKETEST"] and later == ["AUDIOTEST"], (run, later)
    # the shipped rules table parses and every set it names exists in the driver or is a lane
    real = {"tier1", "audio", "3d", "ui", "modulation", "video", "media", "compositing", "full", "crawl", "journeys"}
    try:
        from hunt import catalog as live
        real |= {spec.split(":")[0] for _, spec in live()}
    except Exception:
        pass
    for rx, sets, _ in load_rules():
        assert set(sets) <= real, (rx.pattern, set(sets) - real)
    s = Selection(["src/nodes/X.cpp"], cat, [(re.compile(r"^src/nodes/"), ["UITEST"], "t")], {})
    assert s.tests_for("push") == ["SMOKETEST", "UITEST"], s.tests_for("push")
    print("select_tests selftest OK")


if __name__ == "__main__":
    import argparse
    ap = argparse.ArgumentParser()
    ap.add_argument("--base", default="")
    ap.add_argument("--files", default="")
    ap.add_argument("--tier", default="push")
    ap.add_argument("selftest", nargs="?")
    a = ap.parse_args()
    if a.selftest == "selftest":
        selftest()
        sys.exit(0)
    sys.path.insert(0, HERE)
    sel = select(a.base, [f for f in a.files.split(",") if f] or None)
    print(sel.explain())
    print(",".join(sel.tests_for(a.tier)))
