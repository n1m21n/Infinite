#!/usr/bin/env python3
"""S3 check: would the push tier have caught the last N red CI runs?

  replay_ci.py [--n 30] [--workflow Build] [--refresh]
  replay_ci.py selftest

For each failed run: the failing self-tests ([FAIL]/[CRASH] NAME), the compiler
errors (file:line: error: ... [-Wflag]) and the other red jobs, plus the files
the commit changed. Then:
  test failure    -> caught if select_tests picks every failing test for push
  compile error   -> caught if the erroring file (or a header it names) is in the
                     diff and the commit tier's compile lane would build it
  other           -> listed as not covered by any local lane (design ratchet,
                     packaging, website), so the gap is visible
Logs are cached in build/hunt/ci-cache so a rerun costs nothing.
"""
import argparse
import json
import os
import re
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", ".."))
CACHE = os.path.join(ROOT, "build", "hunt", "ci-cache")
sys.path.insert(0, HERE)

TEST = re.compile(r"\[(FAIL|CRASH)\]\s+([A-Z0-9_@]+)")
CERR = re.compile(r"(?:/Infinite/Infinite/|^|\s)(src/\S+?\.(?:cpp|h|mm|hpp|c)):(\d+):\d+: (?:fatal )?error: (.*?)(?: \[(-W[\w=,-]+)\])?$")
JOB = re.compile(r"^([^\t]+)\t")


def gh(*args, timeout=120):
    p = subprocess.run(["gh"] + list(args), cwd=ROOT, capture_output=True, text=True, timeout=timeout)
    return p.stdout


def failed_runs(n, workflow):
    out = gh("run", "list", "--status", "failure", "-L", str(n * 3), "--json", "databaseId,headSha,headBranch,workflowName,createdAt")
    runs = [r for r in json.loads(out or "[]") if r["workflowName"] == workflow]
    return runs[:n]


def run_log(rid, refresh=False):
    os.makedirs(CACHE, exist_ok=True)
    p = os.path.join(CACHE, f"{rid}.log")
    if refresh or not os.path.exists(p):
        open(p, "w").write(gh("run", "view", str(rid), "--log-failed", timeout=300))
    return open(p, errors="replace").read()


def parse_log(text):
    tests, errors, jobs = set(), {}, set()
    for ln in text.splitlines():
        m = JOB.match(ln)
        job = m.group(1) if m else "?"
        jobs.add(job)
        for st, name in TEST.findall(ln):
            tests.add(name)
        body = ln.split("Z ", 1)[-1] if "Z " in ln[:80] else ln
        c = CERR.search(body)
        if c:
            f, line, msg, flag = c.groups()
            errors.setdefault((f, flag or msg.split("'")[0].strip()[:40]), set()).add(job)
    return tests, errors, jobs


def changed(sha):
    subprocess.run(["git", "fetch", "-q", "origin", sha], cwd=ROOT, capture_output=True, timeout=60)
    out = subprocess.run(["git", "diff", "--name-only", f"{sha}~1", sha], cwd=ROOT, capture_output=True, text=True).stdout
    return [f for f in out.splitlines() if f]


def main(argv):
    if len(argv) > 1 and argv[1] == "selftest":
        return selftest()
    ap = argparse.ArgumentParser()
    ap.add_argument("--n", type=int, default=30)
    ap.add_argument("--workflow", default="Build")
    ap.add_argument("--refresh", action="store_true")
    a = ap.parse_args(argv[1:])
    from select_tests import select
    from hunt import catalog
    cat = catalog()
    names = {s.split(":")[0] for _, s in cat}
    tot = {"test": [0, 0], "compile": [0, 0], "other": 0, "night": 0}
    # Oldest first, and each failure counted once, at the run that introduced it: a test that
    # stays red for ten pushes is one miss or one catch, judged on the commit that broke it.
    seen_t, seen_e = set(), set()
    for r in sorted(failed_runs(a.n, a.workflow), key=lambda r: r["createdAt"]):
        sha, rid = r["headSha"], r["databaseId"]
        tests, errors, jobs = parse_log(run_log(rid, a.refresh))
        carried = bool(tests or errors) and tests <= seen_t and set(errors) <= seen_e
        tests, errors = tests - seen_t, {k: v for k, v in errors.items() if k not in seen_e}
        seen_t |= tests
        seen_e |= set(errors)
        if carried:
            continue
        files = changed(sha)
        so = select(files=files, catalog=cat)
        full = set(so.tests_for("push"))
        # the push tier as it would really run: 420 s budget, no hint from CI history (that would be leakage)
        sel = set(so.budgeted("push", 420, hot=set())[0])
        line = [f"{rid} {sha[:8]} {r['createdAt'][:10]} files={len(files)}"]
        for t in sorted(tests):
            base = t.split("@")[0]
            ok = t in sel or base in sel
            later = not ok and (t in full or base in full)
            known = t in names or base in names
            tot["test"][0 if ok else 1] += 1
            tot["night"] += 1 if later else 0
            line.append(f"  test {t}: {'CAUGHT' if ok else 'NIGHT (over the push budget)' if later else 'MISSED'}"
                        f"{'' if known else ' (not in the driver catalog)'}")
        for (f, why), js in sorted(errors.items()):
            ok = f in files or any(os.path.basename(f) in x for x in files)
            tot["compile"][0 if ok else 1] += 1
            line.append(f"  compile {f} [{why}] in {len(js)} job(s): {'IN DIFF' if ok else 'NOT IN DIFF'}")
        if not tests and not errors:
            tot["other"] += 1
            line.append("  other: " + ", ".join(sorted(j for j in jobs if j != "?"))[:160])
        print("\n".join(line))
    t, c = tot["test"], tot["compile"]
    print(f"\nS3: tests caught at push {t[0]}/{t[0] + t[1]} ({tot['night']} more selected but over budget, caught that night), compile errors in the diff {c[0]}/{c[0] + c[1]}, runs with neither {tot['other']}")
    return 0 if t[1] == 0 else 1


def selftest():
    log = ("Linux (gcc)\tUNKNOWN STEP\t2026-11-29T02:38:09.1Z /home/runner/work/Infinite/Infinite/src/core/ml/AiSelect.cpp:72:19: "
           "error: unused function 'ModelDir' [-Werror,-Wunused-function]\n"
           "macOS (arm64)\tUNKNOWN STEP\t2026-11-29T02:38:09.1Z   [FAIL] MACROTEST (exit 1)\n"
           "Linux AppImage\tUNKNOWN STEP\t2026-11-29T02:38:20.5Z /home/runner/work/Infinite/Infinite/src/app/graph/NodeParams.h:2853:17: "
           "error: unknown type name 'size_t'; did you mean 'std::size_t'?\n")
    tests, errors, jobs = parse_log(log)
    assert tests == {"MACROTEST"}, tests
    assert ("src/core/ml/AiSelect.cpp", "-Werror,-Wunused-function") in errors, errors
    assert any(f == "src/app/graph/NodeParams.h" for f, _ in errors), errors
    print("replay_ci selftest OK")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
