#!/usr/bin/env python3
"""Bug benchmark (internal plan test-scale, section 6; S3 and S4): put old bugs back, see what finds them.

  bench.py try SHA [SHA ...]   would each fix's production hunks reverse-apply on HEAD?
  bench.py make [ID ...]       freeze tests/bench/<id>.patch from bench.tsv (scratch worktree, 3-way)
  bench.py check               every frozen patch still applies to HEAD (HUNT rows; exit 1 if not)
  bench.py apply ID            re-introduce one bug in the working tree (CI, throwaway checkout)
  bench.py select [ID ...]     S3: does impact selection pick the expected test for that bug's diff?
  bench.py matrix              JSON ids for a CI job matrix
  bench.py verdict ID LOG [T]  S4: HUNT row from a CI log (ID 'control' + test T: the unpatched tree)
  bench.py score DIR           S4 table from downloaded CI artifacts (a catch needs a passing control)

Bugs go back into today's main, not built at their old commit: the benchmark measures
today's test system. A patch is the reverse of the fix's production hunks (src/ minus
self-tests and fixtures), applied 3-way in a scratch worktree, refused if it conflicts,
and frozen. When main moves so far that `check` fails, remake that row (or replace it,
with the reason in bench.tsv).
"""
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", ".."))
BENCH = os.path.join(ROOT, "tests", "bench")
TSV = os.path.join(BENCH, "bench.tsv")
sys.path.insert(0, HERE)

GUARD_PREFIXES = ("src/app/selftest/", "src/app/frame/FrameTests", "src/app/frame/StageFrameTests", "tests/")
FAIL_MARK = re.compile(r"\bFAIL\b|\bCRASH\b|\bBUG\b|MISMATCH|SUSPECT|E_CRASH|Segmentation fault|Aborted|AddressSanitizer")


def git(*a, inp=None, cwd=ROOT):
    return subprocess.run(["git"] + list(a), cwd=cwd, input=inp, capture_output=True, text=True)


def prod_files(sha):
    out = git("show", "--format=", "--name-only", sha).stdout.split()
    return [f for f in out if f.startswith("src/") and not f.startswith(GUARD_PREFIXES)
            and f != "src/main.cpp" and not f.endswith((".mm", ".metal"))]


def rows():
    out = []
    for ln in open(TSV):
        if ln.startswith("#") or not ln.strip():
            continue
        f = ln.rstrip("\n").split("\t")
        r = dict(zip(["id", "sha", "files", "kind", "expect", "note"], f))
        r["hand"] = r["files"].startswith("hand:")
        spec = r["files"][5:] if r["hand"] else r["files"]
        r["files"] = prod_files(r["sha"]) if spec == "*" else spec.split(",")
        out.append(r)
    return out


def row(rid):
    for r in rows():
        if r["id"] == rid:
            return r
    raise SystemExit(f"no bench row {rid}")


def patch_path(rid):
    return os.path.join(BENCH, f"{rid}.patch")


def bug_diff(sha, files):
    """The fix undone: diff from the fixed file to the buggy one."""
    return git("diff", sha, f"{sha}^", "--", *files).stdout


def cmd_try(shas):
    for sha in shas:
        files = prod_files(sha)
        p = bug_diff(sha, files) if files else ""
        if not p:
            state = "no-prod"
        elif git("apply", "--check", "-", inp=p).returncode == 0:
            state = "clean"
        elif git("apply", "--check", "-3", "-", inp=p).returncode == 0:
            state = "3way"
        else:
            state = "FAIL"
        print(f"{sha}\t{state}\t{p.count(chr(10))} lines\t{','.join(files)}")
    return 0


def cmd_make(ids):
    tmp = tempfile.mkdtemp(prefix="bench-")
    wt = os.path.join(tmp, "wt")
    if git("worktree", "add", "--detach", wt, "HEAD").returncode:
        raise SystemExit("could not add a scratch worktree")
    bad = 0
    try:
        for r in rows():
            if (ids and r["id"] not in ids) or r["hand"]:
                continue  # hand rows are written by hand and only checked
            git("reset", "--hard", "-q", "HEAD", cwd=wt)
            p = bug_diff(r["sha"], r["files"])
            a = git("apply", "-3", "-", inp=p, cwd=wt)
            conflicted = git("diff", "--name-only", "--diff-filter=U", cwd=wt).stdout.split()
            if a.returncode or conflicted or not p:
                print(f"{r['id']}\tREFUSED\t{(a.stderr.strip() or 'conflict: ' + ','.join(conflicted))[:200]}")
                bad += 1
                continue
            fwd = git("diff", "HEAD", cwd=wt).stdout
            open(patch_path(r["id"]), "w").write(fwd)
            print(f"{r['id']}\t{fwd.count(chr(10))} lines\t{','.join(r['files'])}")
    finally:
        git("worktree", "remove", "--force", wt)
        shutil.rmtree(tmp, ignore_errors=True)
    return 1 if bad else 0


def cmd_check():
    bad = 0
    for r in rows():
        ok = os.path.exists(patch_path(r["id"])) and git("apply", "--check", patch_path(r["id"])).returncode == 0
        print(f"HUNT lane=bench status={'PASS' if ok else 'FAIL'} sig=bench-apply-{r['id']} kind=invariant "
              f"repro=tests/bench/{r['id']}.patch seed=0 secs=0")
        bad += not ok
    return 1 if bad else 0


def cmd_apply(rid):
    p = git("apply", patch_path(rid))
    if p.returncode:
        print(p.stderr, file=sys.stderr)
    return p.returncode


def cmd_select(ids):
    """S3 without a build: the files a bug touches, through today's selection."""
    from select_tests import select, hot_tests
    hit = total = 0
    print("id\texpect\tcommit\tpush\tpush deferred\tverdict")
    for r in rows():
        if ids and r["id"] not in ids:
            continue
        sel = select(files=r["files"])
        commit, _ = sel.budgeted("commit", 60, hot=hot_tests())
        push, later = sel.budgeted("push", 420, hot=hot_tests())
        exp = r["expect"].split(":")[0]
        if exp == "headless_smoke":
            v = "CI push (scripts/headless_smoke.sh in Build on every push)"
        elif exp == "MENUALIVETEST":
            v = "night (menuwalk lane --all; push walks only menus whose popup id is in the diff)"
        elif exp not in sel.names:
            v = "MISS: not in the driver catalog"
        elif exp in commit:
            v = "commit"
        elif exp in push:
            v = "push"
        elif exp in later:
            v = "night (selected, over the push budget)"
        else:
            v = "MISS: not selected"
        total += 1
        hit += v in ("commit", "push")
        print(f"{r['id']}\t{exp}\t{exp in commit}\t{exp in push}\t{exp in later}\t{v}")
    print(f"# S3: {hit}/{total} caught by commit or push selection")
    return 0


def cmd_verdict(rid, log, test=None):
    """One HUNT row from a CI log. For a bug, PASS = the test caught it; for the control, PASS = the test passed."""
    text = open(log, errors="replace").read() if os.path.exists(log) else ""
    ex = re.search(r"^exit=(\d+)$", text, re.M)  # the CI step writes the test's exit code; grep only without one
    failed = (ex.group(1) != "0") if ex else (bool(FAIL_MARK.search(text)) or "HANG:" in text)
    if rid == "control":
        print(f"HUNT lane=bench status={'FAIL' if failed else 'PASS'} sig=bench-control-{test} kind=invariant "
              f"repro=- seed=0 secs=0 test={test}")
        return 0
    r = row(rid)
    kind = "hang" if "HANG:" in text else r["kind"]
    print(f"HUNT lane=bench status={'PASS' if failed else 'FAIL'} sig=bench-{rid}-{r['expect'].split(':')[0]} kind={kind} "
          f"repro=tests/bench/{rid}.patch seed=0 secs=0 test={r['expect'].split(':')[0]}")
    return 0


def cmd_score(root):
    """S4 table from the downloaded CI artifacts: a bug counts only if its test passed on the control."""
    import glob
    hunt = re.compile(r"^HUNT lane=bench status=(\w+) sig=bench-(\S+?)-(\S+) kind=(\S+).*test=(\S+)")
    control, bugs = {}, {}
    for f in glob.glob(os.path.join(root, "**", "hunt.tsv"), recursive=True):
        for ln in open(f):
            m = hunt.match(ln.strip())
            if not m:
                continue
            status, who, _, kind, test = m.groups()
            if who == "control":
                control[test] = status == "PASS"
            else:
                bugs[who] = (status == "PASS", kind, test)
    print("| bug | kind | test | control passes | caught |")
    print("|---|---|---|---|---|")
    caught = 0
    for r in rows():
        got = bugs.get(r["id"])
        test = r["expect"].split(":")[0]
        ok_ctl = control.get(test)
        hit = bool(got and got[0] and ok_ctl)
        caught += hit
        print(f"| {r['id']} | {got[1] if got else r['kind']} | {test} | {ok_ctl if ok_ctl is not None else 'no run'} | "
              f"{'yes' if hit else 'no run' if not got else 'no (control fails)' if got[0] else 'NO'} |")
    print(f"\n**S4: {caught} / {len(rows())} caught** (target 8)")
    return 0


def main(argv):
    if not argv:
        print(__doc__)
        return 2
    c, rest = argv[0], argv[1:]
    cmds = {
        "try": lambda: cmd_try(rest),
        "make": lambda: cmd_make(rest),
        "check": cmd_check,
        "apply": lambda: cmd_apply(rest[0]),
        "select": lambda: cmd_select(rest),
        "matrix": lambda: print(json.dumps([r["id"] for r in rows()])) or 0,
        "verdict": lambda: cmd_verdict(*rest[:3]),
        "score": lambda: cmd_score(rest[0] if rest else "rows"),
    }
    if c not in cmds:
        print(__doc__)
        return 2
    return cmds[c]()


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
