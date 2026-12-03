#!/usr/bin/env python3
"""Bug benchmark (internal plan test-scale, section 6; S3 and S4): put old bugs back, see what finds them.

  bench.py try SHA [SHA ...]   would each fix's production hunks reverse-apply on HEAD?
  bench.py make [ID ...]       freeze tests/bench/<id>.patch from bench.tsv (scratch worktree, 3-way)
  bench.py check               every frozen patch still applies to HEAD (HUNT rows; exit 1 if not)
  bench.py apply ID            re-introduce one bug in the working tree (CI, throwaway checkout)
  bench.py select [ID ...]     S3: does impact selection pick the expected test for that bug's diff?
  bench.py matrix              JSON ids for a CI job matrix (bugs, plus one control per build)
  bench.py build ID            the build a job needs: plain or asan
  bench.py ci ID [OUT]         CI: run the expected test(s) for a bug or control, write OUT/hunt.tsv (never fails)
  bench.py score DIR           S4 table from downloaded CI artifacts (a catch needs a passing control)

An expect is TEST[:frames][@text]. With @text the verdict reads only the log lines that
hold text: a catch is one of them saying FAIL or FLAG, and none of them means the check
never ran. Without it the verdict is the test's exit code. A control is 'control' (plain
build) or 'control-asan'; it runs every expect of its build's rows on the unpatched tree.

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
        r = dict(zip(["id", "sha", "files", "kind", "expect", "build", "note"], f))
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


def test_of(spec):
    """The driver test (or headless_smoke) an expect runs: TEST of TEST[:frames][+KEY=VAL][@text]."""
    return spec.split("@")[0].split("+")[0].split(":")[0]


def run_of(spec):
    """What the driver is asked to run: TEST[:frames]."""
    return spec.split("@")[0].split("+")[0]


def env_of(spec):
    """+KEY=VAL sets INFINITE_KEY=VAL for the run (e.g. +MENUALIVE_MENU=3D View walks only those menus)."""
    _, _, kv = spec.split("@")[0].partition("+")
    k, _, v = kv.partition("=")
    return {"INFINITE_" + k: v} if k else {}


def key_of(spec):
    """A HUNT-safe name for an expect (no spaces)."""
    t, _, text = spec.partition("@")
    _, _, kv = t.partition("+")
    slug = lambda x: re.sub(r"[^A-Za-z0-9]+", "-", x).strip("-")
    return test_of(t) + ("+" + slug(kv) if kv else "") + ("@" + slug(text) if text else "")


def control_ids():
    return ["control"] + (["control-asan"] if any(r["build"] == "asan" for r in rows()) else [])


def build_of(rid):
    if rid.startswith("control"):
        return "asan" if rid == "control-asan" else "plain"
    return row(rid)["build"]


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
        exp = test_of(r["expect"])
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


def failed_in(text, spec):
    """(ran, failed) for one expect read from a CI log."""
    _, _, want = spec.partition("@")
    if want:
        lines = [ln for ln in text.splitlines() if want in ln]
        return bool(lines), any(re.search(r"\bFAIL\b|\bFLAG\b", ln) for ln in lines)
    ex = re.search(r"^exit=(\d+)$", text, re.M)  # the runner writes the test's exit code; grep only without one
    return True, (ex.group(1) != "0") if ex else (bool(FAIL_MARK.search(text)) or "HANG:" in text)


def verdict_row(rid, spec, text, secs):
    """One HUNT row. For a bug, PASS = the test caught it; for a control, PASS = the check passed."""
    ran, failed = failed_in(text, spec)
    hang = "HANG:" in text
    if rid.startswith("control"):
        status = "PASS" if ran and not failed else "FAIL"
        kind, repro = "invariant", "-"
    else:
        r = row(rid)
        # A check that never ran is no catch, even if the run died first: the bug has to fail its own check.
        caught = ran and failed
        status = "PASS" if caught else "FAIL"
        kind, repro = ("hang" if hang else r["kind"]), f"tests/bench/{rid}.patch"
    return (f"HUNT lane=bench status={status} sig=bench-{rid}-{key_of(spec)} kind={kind} repro={repro} seed=0 "
            f"secs={secs} who={rid} build={build_of(rid)} spec={key_of(spec)} ran={int(ran)}")


def cmd_ci(rid, out="bench-out"):
    """Run a job's expected tests (the build is already made) and write out/hunt.tsv. Exit 0: the score is the result."""
    import time
    os.makedirs(out, exist_ok=True)
    build = build_of(rid)
    specs = sorted({r["expect"] for r in rows() if r["build"] == build}) if rid.startswith("control") else [row(rid)["expect"]]
    binp = "build-san/Infinite" if build == "asan" else "build-linux/Infinite"
    env = dict(os.environ, BIN=binp)
    if build == "asan":
        env.setdefault("ASAN_OPTIONS", "detect_leaks=0:abort_on_error=0:halt_on_error=1")
        env.setdefault("UBSAN_OPTIONS", "print_stacktrace=1:halt_on_error=1")
    rows_out, done = [], {}
    for spec in specs:
        run = spec.split("@")[0]   # test, frames and env: two expects that differ only in @text share one run
        if run not in done:
            t = test_of(spec)
            cmd = (["xvfb-run", "-a", "scripts/headless_smoke.sh", binp] if t == "headless_smoke"
                   else ["tools/linux/xvfb-harness.sh", "--tests", run_of(spec)])
            # The harness spends minutes after the driver (shots): 1200 s cut a full-length walk off mid-way.
            limit = 3600 if t == "headless_smoke" else 2400
            log = os.path.join(out, f"{rid}-{t}.log")
            t0 = time.time()
            with open(log, "w") as f:
                try:
                    rc = subprocess.run(cmd, cwd=ROOT, env=dict(env, **env_of(spec)), stdout=f, stderr=subprocess.STDOUT, timeout=limit).returncode
                except subprocess.TimeoutExpired:
                    rc = 124
            secs = int(time.time() - t0)
            # The driver keeps a test's own output in its log, not on stdout: a @text verdict needs it.
            # Read where the driver writes it: the harness copies it to artifacts only at its very end, which a time
            # limit can cut off.
            own = f"/tmp/infinite_test_{t}.log"
            if not os.path.exists(own):
                own = os.path.join(ROOT, os.environ.get("ARTIFACTS_DIR", "artifacts-linux"), "test-logs", f"infinite_test_{t}.log")
            if t != "headless_smoke" and os.path.exists(own) and os.path.getmtime(own) < t0:
                own = ""   # a previous run's log, not this one's
            with open(log, "a") as f:
                if own and os.path.exists(own):
                    f.write(f"\n==> {own}\n" + open(own, errors="replace").read())
                f.write(f"\nexit={rc}\n")
                if rc == 124:
                    f.write(f"HANG: no verdict in {limit} s\n")
            done[run] = (open(log, errors="replace").read(), secs)
        text, secs = done[run]
        rows_out.append(verdict_row(rid, spec, text, secs))
        print(rows_out[-1], flush=True)
    with open(os.path.join(out, "hunt.tsv"), "a") as f:
        f.write("\n".join(rows_out) + "\n")
    return 0


def cmd_score(root):
    """S4 table from the downloaded CI artifacts: a bug counts only if its check passed on its build's control."""
    import glob
    control, bugs = {}, {}
    for f in glob.glob(os.path.join(root, "**", "hunt.tsv"), recursive=True):
        for ln in open(f):
            if not ln.startswith("HUNT lane=bench "):
                continue
            kv = dict(p.split("=", 1) for p in ln.split()[1:] if "=" in p)
            if kv.get("who", "").startswith("control"):
                control[(kv["build"], kv["spec"])] = kv["status"] == "PASS"
            elif "who" in kv:
                bugs[kv["who"]] = (kv["status"] == "PASS", kv["kind"], kv.get("ran") == "1")
    print("| bug | kind | build | check | control passes | caught |")
    print("|---|---|---|---|---|---|")
    caught = 0
    for r in rows():
        got = bugs.get(r["id"])
        spec = key_of(r["expect"])
        ok_ctl = control.get((r["build"], spec))
        hit = bool(got and got[0] and ok_ctl)
        caught += hit
        if not got:
            state = "no run"
        elif not got[0]:
            state = "NO" if got[2] else "NO (check never ran)"
        else:
            state = "yes" if ok_ctl else "no (control fails)" if ok_ctl is False else "no (no control)"
        print(f"| {r['id']} | {got[1] if got else r['kind']} | {r['build']} | {spec} | "
              f"{'no run' if ok_ctl is None else 'yes' if ok_ctl else 'NO'} | {state} |")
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
        "matrix": lambda: print(json.dumps(control_ids() + [r["id"] for r in rows()])) or 0,
        "build": lambda: print(build_of(rest[0])) or 0,
        "ci": lambda: cmd_ci(*rest[:2]),
        "score": lambda: cmd_score(rest[0] if rest else "rows"),
    }
    if c not in cmds:
        print(__doc__)
        return 2
    return cmds[c]()


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
