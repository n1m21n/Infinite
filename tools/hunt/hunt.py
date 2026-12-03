#!/usr/bin/env python3
"""One front door for every bug-finding lane (internal/plans/test-scale).

  hunt.py run LANE [--seed N] [--budget MIN] [--only X] [--out DIR] [--bin PATH]
  hunt.py commit | push | night | release   [--dry] [--base REF] [--bin PATH]
  hunt.py select [--base REF] [--files a,b]  which driver tests a diff needs
  hunt.py ledger [--new]                     known signatures, newest first
  hunt.py corpus add FILE --lane L --kind audio|frame
  hunt.py wrap LANE KIND -- CMD...           run CMD, turn a sanitizer report or failure into a HUNT row (CI adapter)
  hunt.py pull [--run ID | --from DIR]       merge the nightly CI run's HUNT rows into the ledger
  hunt.py selftest

Every lane prints the same row, one per finding (and one PASS row per lane run):

  HUNT lane=<lane> status=FAIL|PASS|SKIP sig=<hash> kind=<kind> repro=<path> seed=<N> secs=<f>

kind is one of crash nan hot hang oom race rt diff invariant. sig is a 12-hex hash
of the sanitizer kind plus our top 2 src/ frames (the triage.py key), or of
kind + lane + the failing test / node type when there is no stack. Rows go to
stdout and OUT/hunt.tsv; each FAIL signature is merged into the ledger
(../bughunt-state/hunt-seen.tsv, or $HUNT_LEDGER) so a bug found twice is one
line with a count, and a row whose sig is already there is printed as known.

Lanes: driver (self-test suite), corpus (replay tests/corpus), chain (chain_fuzz),
param (param_fuzz), frame (frame_fuzz), relations (paired runs that must agree:
save/load, bypass, sample rate, determinism), libfuzz (the in-process fuzz targets in
tools/bughunt/fuzz, built on demand), opfuzz (INFINITE_OPFUZZ seeded graph edits, one launch
per seed), preflight (static CI mirror). Guards run first: no other heavy job,
swap and free memory in bounds, Mac muted, and for night the owner idle.
"""
import argparse
import hashlib
import json
import os
import re
import shlex
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", ".."))
sys.path.insert(0, os.path.join(ROOT, "tools", "bughunt"))
sys.path.insert(0, HERE)

DRIVER = os.path.join(ROOT, ".claude", "skills", "run-infinite-hygiene", "driver.sh")
KINDS = ("crash", "nan", "hot", "hang", "oom", "race", "rt", "diff", "invariant")
CORPUS = os.path.join(ROOT, "tests", "corpus")


def default_bin():
    for b in ("build-dev/Infinite.app/Contents/MacOS/Infinite", "build/Infinite.app/Contents/MacOS/Infinite", "build/Infinite"):
        p = os.path.join(ROOT, b)
        if os.path.exists(p):
            return p
    return os.path.join(ROOT, "build/Infinite.app/Contents/MacOS/Infinite")


def ledger_path():
    if os.environ.get("HUNT_LEDGER"):
        return os.environ["HUNT_LEDGER"]
    # The repo lives at <home>/repo or <home>/worktrees/<name>; bughunt-state sits in <home>.
    home = ROOT
    for _ in range(3):
        cand = os.path.join(home, "bughunt-state")
        if os.path.isdir(cand):
            return os.path.join(cand, "hunt-seen.tsv")
        home = os.path.dirname(home)
    return os.path.join(ROOT, "build", "hunt", "hunt-seen.tsv")


# ---------------------------------------------------------------- rows and signatures

ROW = re.compile(r"^HUNT((?: \w+=\S*)+)\s*$")


class Row(dict):
    FIELDS = ("lane", "status", "sig", "kind", "repro", "seed", "secs")

    def line(self):
        return "HUNT " + " ".join(f"{k}={self.get(k, '-') or '-'}" for k in self.FIELDS) + \
            "".join(f" {k}={v}" for k, v in self.items() if k not in self.FIELDS and k != "note")

    @staticmethod
    def parse(text):
        m = ROW.match(text.strip())
        if not m:
            return None
        return Row(kv.split("=", 1) for kv in m.group(1).split())


def sig_of(kind, lane, where, stack_text=""):
    """12-hex signature. A sanitizer report keys by its kind + top 2 src/ frames (triage.py),
    so the same bug reached from two lanes is one signature; otherwise kind + lane + where."""
    key = None
    if stack_text:
        try:
            from triage import signature
            s = signature(stack_text)
            key = s[0] if s else None
        except Exception:
            key = None
    if key is None:
        where = re.sub(r"0x[0-9a-f]+|\d+(\.\d+)?", "N", where or "")
        key = f"{kind} @ {lane} @ {where}"
    return hashlib.sha1(key.encode()).hexdigest()[:12], key


def fail_row(lane, kind, where, repro="-", seed="-", secs=0.0, stack="", **extra):
    assert kind in KINDS, kind
    sig, key = sig_of(kind, lane, where, stack)
    r = Row(lane=lane, status="FAIL", sig=sig, kind=kind, repro=repro, seed=seed, secs=f"{secs:.1f}")
    r.update({k: v for k, v in extra.items() if v not in (None, "")})
    r["note"] = key
    return r


def pass_row(lane, seed="-", secs=0.0, status="PASS", **extra):
    r = Row(lane=lane, status=status, sig="-", kind="-", repro="-", seed=seed, secs=f"{secs:.1f}")
    r.update(extra)
    return r


# ---------------------------------------------------------------- ledger

LEDGER_HEAD = "sig\tfirst\tlast\tcount\tlane\tkind\trepro\tkey\n"


def load_ledger(path):
    out = {}
    if os.path.exists(path):
        for ln in open(path):
            f = ln.rstrip("\n").split("\t")
            if len(f) >= 8 and f[0] != "sig":
                out[f[0]] = f
    return out


def merge_ledger(path, rows):
    """Add FAIL rows to the ledger; return the set of signatures that were new."""
    led, new = load_ledger(path), set()
    today = time.strftime("%Y-%m-%d")
    for r in rows:
        if r.get("status") != "FAIL":
            continue
        s = r["sig"]
        if s in led:
            led[s][2] = today
            led[s][3] = str(int(led[s][3]) + 1)
        else:
            new.add(s)
            led[s] = [s, today, today, "1", r["lane"], r["kind"], r.get("repro", "-"), r.get("note", "")[:300]]
    os.makedirs(os.path.dirname(path), exist_ok=True)
    tmp = path + ".tmp"
    with open(tmp, "w") as f:
        f.write(LEDGER_HEAD)
        for v in sorted(led.values(), key=lambda v: (v[2], v[1]), reverse=True):
            f.write("\t".join(v) + "\n")
    os.replace(tmp, path)
    return new


# ---------------------------------------------------------------- guards

def sh(cmd, timeout=20):
    try:
        return subprocess.run(cmd, shell=isinstance(cmd, str), capture_output=True, text=True, timeout=timeout).stdout
    except Exception:
        return ""


HEAVY = re.compile(r"run_all\.sh|/ab\.sh|ibuild\.py (build|test)|cmake --build|ninja -C|param_fuzz\.py|frame_fuzz\.py|chain_fuzz\.py|driver\.sh")


def heavy_jobs(me=None):
    me = me or os.getpid()
    out = []
    for ln in sh(["ps", "-axo", "pid=,ppid=,command="]).splitlines():
        parts = ln.strip().split(None, 2)
        if len(parts) < 3:
            continue
        pid, ppid, cmd = int(parts[0]), int(parts[1]), parts[2]
        if pid == me or ppid == me or "hunt.py" in cmd:
            continue
        if HEAVY.search(cmd):
            out.append(f"{pid} {cmd[:90]}")
    return out


def swap_gb():
    m = re.search(r"used = ([\d.]+)M", sh(["sysctl", "vm.swapusage"]))
    return float(m.group(1)) / 1024 if m else 0.0


def free_gb():
    vm = sh(["vm_stat"])
    page = int((re.search(r"page size of (\d+)", vm) or [0, 16384])[1])
    pages = sum(int((re.search(rf"{k}:\s+(\d+)", vm) or [0, 0])[1]) for k in ("Pages free", "Pages inactive", "Pages speculative", "Pages purgeable"))
    return pages * page / 1e9


def idle_secs():
    m = re.search(r'"HIDIdleTime" = (\d+)', sh(["ioreg", "-c", "IOHIDSystem"]))
    return int(m.group(1)) / 1e9 if m else 0.0


def mute():
    if sys.platform == "darwin":
        sh(["osascript", "-e", "set volume with output muted"])


def guard(tier, dry=False):
    """-> list of reasons not to run (empty = go). Night also needs the owner away."""
    why = []
    jobs = heavy_jobs()
    if jobs:
        why.append("another heavy job is running: " + "; ".join(jobs[:3]))
    if sys.platform == "darwin":
        if swap_gb() > 4.0:
            why.append(f"swap {swap_gb():.1f} GB > 4 GB")
        if free_gb() < 1.0:
            why.append(f"free memory {free_gb():.1f} GB < 1 GB")
        if tier == "night" and idle_secs() < 600:
            why.append(f"owner active ({idle_secs():.0f} s since last input, need 600)")
    if not dry and not why:
        mute()
    return why


# ---------------------------------------------------------------- lane adapters

DRV_LINE = re.compile(r"^\s*\[(pass|FAIL|CRASH|xfail|stale-baseline)\]\s+(\S+)(.*)$")


def parse_driver(text, seed="-"):
    rows = []
    for ln in text.splitlines():
        m = DRV_LINE.match(ln)
        if not m:
            continue
        st, name, rest = m.groups()
        if st == "FAIL":
            rows.append(fail_row("driver", "invariant", name, repro=f"driver.sh --tests {name}", seed=seed, test=name))
        elif st == "CRASH":
            rows.append(fail_row("driver", "crash", name, repro=f"driver.sh --tests {name}", seed=seed, test=name))
    return rows


def lane_driver(a):
    tests = a.only or ""
    args = ["bash", DRIVER, "--skip-build"] + (["--tests", tests] if tests else ["--fast"])
    from select_tests import times_path
    env = dict(os.environ, INFINITE_BIN=a.bin, HUNT_TIMES=times_path())
    t0 = time.time()
    try:
        p = subprocess.run(args, capture_output=True, text=True, env=env, timeout=a.budget * 60 + 60, cwd=ROOT)
        text, rc = p.stdout + p.stderr, p.returncode
    except subprocess.TimeoutExpired as e:
        text, rc = (e.stdout or b"").decode(errors="replace") if isinstance(e.stdout, bytes) else (e.stdout or ""), "timeout"
    open(os.path.join(a.out, "driver.log"), "w").write(text)
    rows = parse_driver(text, a.seed)
    secs = time.time() - t0
    if rc == "timeout":
        rows.append(fail_row("driver", "hang", "driver budget", repro=os.path.relpath(os.path.join(a.out, "driver.log"), ROOT), secs=secs))
    elif rc != 0 and not rows:
        rows.append(fail_row("driver", "invariant", "driver exit %s" % rc, repro=os.path.join(a.out, "driver.log"), secs=secs))
    return rows, secs, sum(1 for ln in text.splitlines() if DRV_LINE.match(ln))


def classify(detail):
    d = detail.lower()
    if "timeout" in d:
        return "hang"
    if "signal" in d or "crash" in d:
        return "crash"
    if "nan" in d or "non-finite" in d:
        return "nan"
    if "peak" in d:
        return "hot"
    if "nondeterministic" in d:
        return "diff"
    return "invariant"


def corpus_files(lane=None):
    out = []
    if not os.path.isdir(CORPUS):
        return out
    for d in sorted(os.listdir(CORPUS)):
        if lane and d != lane:
            continue
        for f in sorted(os.listdir(os.path.join(CORPUS, d))):
            if f.endswith(".inf"):
                out.append(os.path.join(CORPUS, d, f))
    return out


def corpus_kind(path):
    # name.audio.inf / name.frame.inf; anything else is a picture patch
    return "audio" if path.endswith(".audio.inf") else "frame"


def lane_corpus(a):
    sys.path.insert(0, os.path.join(ROOT, "scripts"))
    from chain_fuzz import Runner, known_nondeterministic
    run = Runner(a.bin, a.out, 60)
    known = known_nondeterministic()
    rows, n, t0 = [], 0, time.time()
    files = corpus_files(a.only or None)
    for f in files:
        if time.time() - t0 > a.budget * 60:
            rows.append(pass_row("corpus", status="SKIP", secs=time.time() - t0, why="budget", left=len(files) - n))
            break
        n += 1
        st, detail = run.execute(open(f).read(), "audio" if corpus_kind(f) == "audio" else "picture", [], {}, os.path.basename(f), known)
        if st == "fail":
            rows.append(fail_row("corpus", classify(detail), os.path.basename(f) + " " + detail, repro=os.path.relpath(f, ROOT)))
    return rows, time.time() - t0, n


def lane_chain(a):
    n = max(5, int(a.budget * 6))  # ~10 s a chain on the M2
    out = os.path.join(a.out, "chain")
    args = [sys.executable, os.path.join(ROOT, "scripts", "chain_fuzz.py"), "--bin", a.bin, "--out", out, "--seed", str(a.seed), "--n", str(n), "--swarm", "0.5"]
    t0 = time.time()
    try:
        subprocess.run(args, capture_output=True, text=True, timeout=a.budget * 60 + 30)
    except subprocess.TimeoutExpired:
        pass  # chain_fuzz resumes by id; the rows written so far stand
    rows, total = [], 0
    tsv = os.path.join(out, "results.tsv")
    if os.path.exists(tsv):
        for ln in open(tsv):
            f = ln.rstrip("\n").split("\t")
            if len(f) < 6 or not f[0].startswith(("g%s-" % a.seed, "s%s-" % a.seed, "w%s-" % a.seed)):
                continue
            total += 1
            if f[1] == "fail":
                # key by the node types in the shrunk chain, not the job id, so the same pair twice is one bug
                rows.append(fail_row("chain", classify(f[5]), f[2] + " " + re.sub(r"rc=\S+", "", f[5]),
                                     repro=os.path.relpath(os.path.join(out, "fail", f[0] + ".inf"), ROOT), seed=a.seed))
    return rows, time.time() - t0, total


def lane_param(a):
    out = os.path.join(a.out, "param")
    args = [sys.executable, os.path.join(ROOT, "tools", "bughunt", "param_fuzz.py"), a.bin, out, "--kind", "all", "--budget", str(a.budget)]
    if a.only:
        for t in a.only.split(","):
            args += ["--only", t]
    t0 = time.time()
    subprocess.run(args, capture_output=True, text=True, timeout=a.budget * 60 + 300)
    rows, total = [], 0
    try:
        from triage import collect
        groups = collect([out])
    except Exception:
        groups = {}
    for key, g in groups.items():
        kind = "crash" if "crash" in g["what"] or "Sanitizer" in key else "hang" if "timeout" in key else \
            "nan" if "NAN" in key.upper() else "invariant"
        sig = hashlib.sha1(key.encode()).hexdigest()[:12]
        r = Row(lane="param", status="FAIL", sig=sig, kind=kind, repro=os.path.relpath(g["rows"][0][3], ROOT), seed=a.seed, secs="0.0")
        r["note"] = key
        rows.append(r)
    for res in os.listdir(out) if os.path.isdir(out) else []:
        if res.startswith("results-"):
            total += sum(1 for _ in open(os.path.join(out, res)))
    return rows, time.time() - t0, total


FF = re.compile(r"^FRAMEFUZZ (HANG|OOM|CRASH\(exit -?\d+\)|NANMESH|BIGMESH|BIGTEX|GLERR|SLOW) (\S+)")


def lane_frame(a):
    log = os.path.join(a.out, "frame.log")
    args = [sys.executable, os.path.join(ROOT, "tools", "bughunt", "frame_fuzz.py"), a.bin, log, "--budget", str(a.budget)]
    if a.only:
        args += ["--only", a.only]
    t0 = time.time()
    p = subprocess.run(args, capture_output=True, text=True, timeout=a.budget * 60 + 120)
    rows = []
    for ln in p.stdout.splitlines():
        m = FF.match(ln)
        if not m:
            continue
        what, row = m.groups()
        kind = {"HANG": "hang", "OOM": "oom", "NANMESH": "nan", "BIGMESH": "oom", "BIGTEX": "oom", "GLERR": "invariant", "SLOW": "hang"}.get(what, "crash")
        node = row.split(".", 1)[0]  # Type.param=value -> one signature per node type and flag
        rows.append(fail_row("frame", kind, f"{what.split('(')[0]} {node}", repro=f"frame_fuzz.py --only {node}", row=row))
    return rows, time.time() - t0, sum(1 for ln in open(log)) if os.path.exists(log) else 0


PF = re.compile(r"^(PASS|FAIL|SKIP)\s+([\d.]+)s\s+(\S+)")


def lane_preflight(a):
    """tools/ci/preflight.py --fast: the static CI mirror (drift, workflows, i18n, manuals, parity)."""
    t0 = time.time()
    p = subprocess.run([sys.executable, os.path.join(ROOT, "tools", "ci", "preflight.py"), "--fast"],
                       capture_output=True, text=True, cwd=ROOT, timeout=a.budget * 60 + 60)
    open(os.path.join(a.out, "preflight.log"), "w").write(p.stdout + p.stderr)
    rows, n = [], 0
    for ln in p.stdout.splitlines():
        m = PF.match(ln)
        if not m:
            continue
        n += 1
        if m.group(1) == "FAIL":
            rows.append(fail_row("preflight", "invariant", m.group(3), repro="tools/ci/preflight.py --fast", check=m.group(3)))
    return rows, time.time() - t0, n


RF = re.compile(r"^RELATION (FAIL|CRASH) (\S+)\t(\S+)\t(.*?)\t(\S+)\t(\S+)$")


def lane_relations(a):
    """tools/hunt/relations.py: pairs of runs that must agree (canonical idempotence, determinism,
    save/load, bypass = rewire, 44.1 vs 48 kHz). A disagreement is kind diff; a run that crashed
    or timed out is kind crash/hang."""
    out = os.path.join(a.out, "relations")
    args = [sys.executable, os.path.join(HERE, "relations.py"), "--bin", a.bin, "--out", out,
            "--seed", str(a.seed), "--budget", str(a.budget)]
    if a.only:
        args += ["--only", a.only]
    t0 = time.time()
    try:
        p = subprocess.run(args, capture_output=True, text=True, timeout=a.budget * 60 + 180)
        text = p.stdout
    except subprocess.TimeoutExpired as e:
        text = (e.stdout or b"").decode(errors="replace") if isinstance(e.stdout, bytes) else (e.stdout or "")
    rows, runs = [], 0
    for ln in text.splitlines():
        m = re.match(r"^RELATIONS \d+ patches, (\d+) runs", ln)
        if m:
            runs = int(m.group(1))
        m = RF.match(ln)
        if not m:
            continue
        _, rel, kind, where, patch, repro = m.groups()
        kind = kind if kind in KINDS else "diff"
        # key by relation + node types, not the patch: one save/load bug in 40 templates is one row
        rows.append(fail_row("relations", kind, f"{rel} {where}", repro=os.path.relpath(repro, ROOT) if os.path.abspath(repro).startswith(ROOT + os.sep) else repro,
                             seed=a.seed, patch=patch))
    return rows, time.time() - t0, runs


FUZZ_DIR = os.path.join(ROOT, "tools", "bughunt", "fuzz")
FUZZ_TARGETS = ("patch", "field", "hap", "gltf", "audio_decode")


def lane_libfuzz(a):
    """The in-process fuzz targets (tools/bughunt/fuzz): build any that are missing (seconds, not
    an app build), then give each its share of the budget. A crash-*/timeout-* artifact is a
    finding; its sanitizer stack is the signature, so the same bug from two targets is one."""
    out = os.path.join(ROOT, "build-fuzz")
    targets = [t for t in (a.only.split(",") if a.only else FUZZ_TARGETS) if t]
    missing = [t for t in targets if not os.path.exists(os.path.join(out, "fuzz_" + t))]
    t0 = time.time()
    if missing:
        b = subprocess.run(["bash", os.path.join(FUZZ_DIR, "build.sh"), out] + missing, capture_output=True, text=True, timeout=900)
        if b.returncode != 0:
            return [fail_row("libfuzz", "invariant", "build " + ",".join(missing), repro="tools/bughunt/fuzz/build.sh")], time.time() - t0, 0
    share = max(10, int((a.budget * 60 - (time.time() - t0)) / max(1, len(targets))))
    rows, runs = [], 0
    for t in targets:
        art = os.path.join(a.out, "libfuzz", t) + "/"
        os.makedirs(art, exist_ok=True)
        before = set(os.listdir(art))
        cmd = [os.path.join(out, "fuzz_" + t), os.path.join(out, "corpus", t), f"-max_total_time={share}",
               f"-seed={a.seed}", "-timeout=10", f"-artifact_prefix={art}"]
        try:
            p = subprocess.run(cmd, capture_output=True, text=True, timeout=share + 120)
            log = p.stdout + p.stderr
        except subprocess.TimeoutExpired:
            log = ""
        open(os.path.join(art, "run.log"), "w").write(log)
        m = re.findall(r"#(\d+)\b", log)
        runs += int(m[-1]) if m else 0
        for f in sorted(set(os.listdir(art)) - before):
            if not f.startswith(("crash-", "timeout-", "oom-", "leak-")):
                continue
            kind = {"crash": "crash", "timeout": "hang", "oom": "oom", "leak": "crash"}[f.split("-")[0]]
            rows.append(fail_row("libfuzz", kind, f"fuzz_{t}", repro=os.path.relpath(os.path.join(art, f), ROOT),
                                 seed=a.seed, stack=log if kind == "crash" else "", target=t))
    return rows, time.time() - t0, runs



OPF = re.compile(r"^OPFUZZ FAIL op=(\d+) seed=(\d+): (.*?)  \(repro (\S+)\)$")
OPP = re.compile(r"^OPFUZZ seed=\d+ ops=(\d+) .*PASS$")


def lane_opfuzz(a):
    """INFINITE_OPFUZZ (FrameTests5.cpp): seeded graph edits through HandleRpcCommand with invariants after
    every op. One app launch per seed (~60 frames, 480 ops) until the budget runs out; seeds a.seed*1000+i."""
    t0, rows, cases, i = time.time(), [], 0, 0
    d = os.path.join(a.out, "opfuzz")
    os.makedirs(d, exist_ok=True)
    only = int(a.only) if a.only else None  # --only SEED replays one seed
    while (i == 0 or only is None) and (time.time() - t0) < a.budget * 60:
        seed = only if only is not None else int(a.seed) * 1000 + i + 1
        i += 1
        ops_log = os.path.join(d, f"ops-{seed}.jsonl")
        env = dict(os.environ, INFINITE_OPFUZZ=str(seed), INFINITE_EXITAFTER="120", INFINITE_OPFUZZ_LOG=ops_log)
        s0 = time.time()
        try:
            p = subprocess.run([a.bin], env=env, capture_output=True, text=True, timeout=180)
            out, rc = p.stdout + p.stderr, p.returncode
        except subprocess.TimeoutExpired as e:
            out = e.stdout.decode(errors="replace") if isinstance(e.stdout, bytes) else (e.stdout or "")
            rc = "hang"
        secs = time.time() - s0
        repro = f"INFINITE_OPFUZZ={seed} INFINITE_EXITAFTER=120 <bin>  (ops {os.path.relpath(ops_log, ROOT) if ops_log.startswith(ROOT) else ops_log})"
        cases += 1
        fail = next((OPF.match(ln) for ln in out.splitlines() if OPF.match(ln)), None)
        if fail:
            rows.append(fail_row("opfuzz", "invariant", fail.group(3), repro=repro, seed=seed, secs=secs))
        elif rc == "hang":
            rows.append(fail_row("opfuzz", "hang", "no verdict in 180 s", repro=repro, seed=seed, secs=secs))
        elif not any(OPP.match(ln) for ln in out.splitlines()):
            tail = "\n".join(out.splitlines()[-60:])
            last = ""
            if os.path.exists(ops_log):
                with open(ops_log) as f:
                    lines = f.read().splitlines()
                last = lines[-1][:120] if lines else ""
            rows.append(fail_row("opfuzz", "crash", f"exit {rc} after {last}", repro=repro, seed=seed, secs=secs, stack=tail))
        else:
            os.remove(ops_log) if os.path.exists(ops_log) else None
    return rows, time.time() - t0, cases

MW_FAIL = re.compile(r"\[(FAIL|fail)\]\s*(.*)")


def lane_menuwalk(a):
    """tools/design/menu_walk.py (MENUALIVETEST): click every row of every right-click menu; a row that
    changes nothing or a crash fails. --only all walks every menu (night, release); otherwise only the
    menus whose popup id lives in a file changed since --base (push). Found missing by bench B03."""
    t0 = time.time()
    args = [sys.executable, os.path.join(ROOT, "tools", "design", "menu_walk.py"), "--app", a.bin,
            "--timeout", str(int(a.budget * 60))]
    args += ["--all"] if a.only == "all" else ["--base", getattr(a, "base", "") or "main"]
    p = subprocess.run(args, capture_output=True, text=True, cwd=ROOT, timeout=a.budget * 60 + 120)
    open(os.path.join(a.out, "menuwalk.log"), "w").write(p.stdout + p.stderr)
    rows, n = [], 0
    for ln in p.stdout.splitlines():
        m = MW_FAIL.search(ln)
        if m:
            n += 1
            rows.append(fail_row("menuwalk", "invariant", m.group(2).strip()[:160], repro="tools/design/menu_walk.py --all"))
    if p.returncode and not rows:
        why = "timed out" if "timed out" in p.stdout else "no MENUALIVETEST OK line (crash or assert)"
        rows.append(fail_row("menuwalk", "crash", why, repro="tools/design/menu_walk.py --all", stack=p.stdout[-3000:]))
    walked = "no walked menu changed" not in p.stdout
    return rows, time.time() - t0, n + (1 if walked else 0)

LANES = {"preflight": lane_preflight, "driver": lane_driver, "corpus": lane_corpus, "chain": lane_chain, "param": lane_param, "frame": lane_frame,
         "relations": lane_relations, "libfuzz": lane_libfuzz, "opfuzz": lane_opfuzz, "menuwalk": lane_menuwalk}


def run_lane(a, out_rows=None):
    os.makedirs(a.out, exist_ok=True)
    rows, secs, cases = LANES[a.lane](a)
    if not any(r["status"] == "FAIL" for r in rows):
        rows.append(pass_row(a.lane, seed=a.seed, secs=secs, cases=cases))
    led = ledger_path()
    new = merge_ledger(led, rows)
    if getattr(a, "keep", False):
        for r in rows:
            if r["status"] == "FAIL" and r["sig"] in new:
                kept = keep_repro(r, a)
                if kept:
                    r["corpus"] = kept
    with open(os.path.join(a.out, "hunt.tsv"), "a") as tsv:
        for r in rows:
            if r["status"] == "FAIL":
                r["new"] = "1" if r["sig"] in new else "0"
            print(r.line(), flush=True)
            tsv.write(r.line() + "\n")
    if out_rows is not None:
        out_rows.extend(rows)
    return rows


def patch_kind(text):
    """audio when the patch routes sound (aud/note links or an Audio Out); else a picture patch."""
    return "audio" if re.search(r"^(aud|note) |^node \d+ \S+ Audio Out\s*$", text, re.M) else "frame"


def keep_repro(r, a, minutes=3):
    """A new fuzz signature with a .inf repro: shrink it, then keep it in tests/corpus/<lane>/
    so every later push replays it. Returns the corpus path or ''."""
    src = os.path.join(ROOT, r.get("repro", ""))
    if r["lane"] not in ("chain", "param") or not src.endswith(".inf") or not os.path.exists(src):
        return ""
    import shrink
    text = open(src).read()
    kind = patch_kind(text)
    small = text
    try:
        verdict = shrink.runner_check(a.bin, kind, os.path.join(a.out, "shrink"))
        st, k0, d0 = verdict(text)
        if st == "fail":
            small = shrink.shrink_text(text, lambda t: (lambda v: v[0] == "fail" and v[1] == k0 and v[2] == d0)(verdict(t)), minutes * 60)
    except Exception as e:
        print(f"# keep: shrink failed ({e}); keeping the unshrunk repro", flush=True)
    d = os.path.join(CORPUS, r["lane"])
    os.makedirs(d, exist_ok=True)
    name = f"{r['sig']}{'.audio' if kind == 'audio' else ''}.inf"
    open(os.path.join(d, name), "w").write(small)
    return os.path.relpath(os.path.join(d, name), ROOT)


# ---------------------------------------------------------------- tiers

def tier_plan(tier, base):
    """-> [(lane, budget_min, only)] for a tier. Selection comes from select.py."""
    from select_tests import select
    from select_tests import hot_tests
    if tier in ("commit", "push"):
        sel = select(base=base)
        budget = 60 if tier == "commit" else 420  # S1 60 s; S2 10 min less preflight and corpus
        run, later = sel.budgeted(tier, budget, hot=hot_tests())
        print(f"# {tier}: {len(run)} test(s) ~{sel.est:.0f} s; {len(later)} deferred to night" +
              (f" ({','.join(later[:8])}{'...' if len(later) > 8 else ''})" if later else ""))
        if sel.unmatched:
            print(f"# {tier}: {len(sel.unmatched)} file(s) with no owner or rule; full suite runs tonight")
        lanes = [("driver", budget / 60.0 + 1, ",".join(run))]
        return lanes if tier == "commit" else [("preflight", 1, "")] + lanes + [("corpus", 2, ""), ("menuwalk", 3, "")]
    if tier == "night":
        return [("driver", 15, ",".join(t.split(":")[0] for s, t in catalog() if s == "full")), ("corpus", 10, ""), ("chain", 40, ""), ("frame", 30, ""), ("param", 60, ""),
                ("relations", 30, ""), ("libfuzz", 20, ""), ("opfuzz", 20, ""), ("menuwalk", 25, "all")]
    if tier == "release":
        return [("driver", 45, ",".join(t.split(":")[0] for s, t in catalog() if s == "full")), ("corpus", 20, ""),
                ("chain", 60, ""), ("frame", 30, ""), ("param", 120, ""), ("relations", 60, ""), ("libfuzz", 30, ""), ("opfuzz", 30, ""), ("menuwalk", 25, "all")]
    raise SystemExit("unknown tier " + tier)


_CAT = None


def catalog():
    global _CAT
    if _CAT is None:
        out = sh(["bash", DRIVER, "--list-tests"], timeout=30)
        _CAT = [tuple(ln.split("\t", 1)) for ln in out.splitlines() if "\t" in ln]
    return _CAT


def run_tier(a):
    why = guard(a.tier, a.dry)
    if why and a.dry:
        print("# guard would refuse: " + "; ".join(why))
    elif why:
        print("HUNT lane=%s status=SKIP sig=- kind=- repro=- seed=- secs=0.0 why=%s" % (a.tier, "|".join(w.replace(" ", "_") for w in why)))
        return 0 if a.tier == "night" else 3
    plan = tier_plan(a.tier, a.base)
    if a.tier == "night":
        seed = int(time.strftime("%Y%m%d"))
    else:
        seed = 1
    rows = []
    for lane, budget, only in plan:
        print(f"# {a.tier}: {lane} budget {budget} min {('only ' + only[:80]) if only else ''}", flush=True)
        if a.dry:
            continue
        if lane in ("driver",) and a.tier in ("commit", "push") and not only:
            continue
        ns = argparse.Namespace(lane=lane, seed=seed, budget=budget, only=only, out=os.path.join(a.out, a.tier), bin=a.bin,
                                keep=a.tier in ("night", "release"), base=a.base)
        run_lane(ns, rows)
        if a.tier == "night" and guard("night", True):
            print("# night: owner back or machine busy, stopping", flush=True)
            break
    fails = [r for r in rows if r["status"] == "FAIL"]
    new = [r for r in fails if r.get("new") == "1"]
    print(f"# {a.tier}: {len(fails)} finding(s), {len(new)} new signature(s); ledger {ledger_path()}")
    return 1 if fails else 0



# ---------------------------------------------------------------- wrap (CI adapter)

SANREPORT = re.compile(r"ERROR: (?:Leak|Address|Thread)Sanitizer|runtime error:|SUMMARY: \w*Sanitizer|WARNING: ThreadSanitizer|RealtimeSanitizer")


def wrap(a):
    """Run a command that has no HUNT output of its own (a self-test under LSan, RTSan ...).
    A sanitizer report in its output, or a non-zero exit, is one FAIL row: the signature is the
    report's top 2 src/ frames (so the same leak from two tests is one finding); otherwise
    kind + lane + the command's last failing line. Rows go to stdout and OUT/hunt.tsv."""
    cmd = a.argv[1:] if a.argv and a.argv[0] == "--" else a.argv
    t0 = time.time()
    try:
        p = subprocess.run(cmd, capture_output=True, text=True, errors="replace", timeout=int(a.budget * 60))
        out, rc = p.stdout + p.stderr, p.returncode
    except subprocess.TimeoutExpired as e:
        out, rc = ((e.stdout or b"").decode(errors="replace") if isinstance(e.stdout, bytes) else (e.stdout or "")), -999
    except OSError as e:  # the command itself is missing: a failure, not a traceback that leaves no row
        out, rc = f"error: cannot run {cmd[:1]}: {e}", 127
    secs = time.time() - t0
    os.makedirs(a.out, exist_ok=True)
    log = os.path.join(a.out, a.lane + ".log")
    open(log, "w").write(out)
    if rc == -999:
        rows = [fail_row(a.lane, "hang", " ".join(cmd)[:80], repro=log, secs=secs)]
    elif SANREPORT.search(out):
        rows = [fail_row(a.lane, a.kind, " ".join(cmd)[:80], repro=log, secs=secs, stack=out)]
    elif rc != 0:
        last = next((l for l in reversed(out.splitlines()) if re.search(r"FAIL|error|Error", l)), f"exit {rc}")
        rows = [fail_row(a.lane, "invariant", last[:80], repro=log, secs=secs)]
    else:
        rows = [pass_row(a.lane, secs=secs)]
    led = ledger_path()
    new = merge_ledger(led, rows)
    with open(os.path.join(a.out, "hunt.tsv"), "a") as tsv:
        for r in rows:
            if r["status"] == "FAIL":
                r["new"] = "1" if r["sig"] in new else "0"
            print(r.line(), flush=True)
            tsv.write(r.line() + "\n")
    return 1 if rows[0]["status"] == "FAIL" else 0

# ---------------------------------------------------------------- pull (CI -> ledger)

def read_hunt_rows(root):
    """Every HUNT row in every hunt.tsv / *.log under root (a downloaded artifact tree)."""
    rows = []
    for dp, _, fs in os.walk(root):
        for f in sorted(fs):
            if not (f.endswith(".tsv") or f.endswith(".log") or f.endswith(".txt")):
                continue
            try:
                text = open(os.path.join(dp, f), errors="replace").read()
            except OSError:
                continue
            for ln in text.splitlines():
                r = Row.parse(ln) if ln.startswith("HUNT ") else None
                if r and r.get("lane") and r.get("status") in ("FAIL", "PASS", "SKIP"):
                    r.setdefault("sig", "-")
                    rows.append(r)
    return rows


def pull(a):
    """Merge a nightly CI run's rows (workflow hunt-night.yml uploads artifacts named hunt-*)
    into the local ledger. --run ID downloads them with gh; --from DIR reads a folder already
    downloaded. A signature the ledger already holds counts up; a new one is printed as NEW."""
    import tempfile
    root = a.src
    tmp = None
    if not root:
        tmp = tempfile.mkdtemp(prefix="hunt-pull-")
        cmd = ["gh", "run", "download"] + ([a.run] if a.run else []) + ["-p", "hunt-*", "-D", tmp]
        if not a.run:  # latest completed nightly
            lst = sh(["gh", "run", "list", "--workflow", "hunt-night.yml", "--status", "completed", "--limit", "1",
                      "--json", "databaseId", "-q", ".[0].databaseId"], 60)
            rid = (lst or "").strip()
            if not rid:
                print("# pull: no completed hunt-night run found")
                return 2
            cmd = ["gh", "run", "download", rid, "-p", "hunt-*", "-D", tmp]
        p = subprocess.run(cmd, capture_output=True, text=True)
        if p.returncode != 0:
            print("# pull: gh run download failed: " + p.stderr.strip()[:300])
            return 2
        root = tmp
    rows = read_hunt_rows(root)
    fails = [r for r in rows if r["status"] == "FAIL"]
    new = merge_ledger(ledger_path(), fails) if not a.dry else {r["sig"] for r in fails if r["sig"] not in load_ledger(ledger_path())}
    seen = set()
    for r in fails:
        if r["sig"] in seen:
            continue
        seen.add(r["sig"])
        print(("NEW   " if r["sig"] in new else "known ") + r.line())
    lanes = sorted({r["lane"] for r in rows})
    print(f"# pull: {len(rows)} row(s) from {', '.join(lanes) or 'nothing'}; {len(fails)} FAIL, {len(new)} new signature(s); "
          f"ledger {ledger_path()}{' (dry, not written)' if a.dry else ''}")
    return 0

# ---------------------------------------------------------------- selftest

def selftest():
    import tempfile
    r = fail_row("driver", "crash", "MACROTEST", repro="x", seed=3, secs=1.25, test="MACROTEST")
    p = Row.parse(r.line())
    assert p["lane"] == "driver" and p["status"] == "FAIL" and p["sig"] == r["sig"] and p["test"] == "MACROTEST", p
    # numbers in "where" do not split a signature
    assert sig_of("hang", "frame", "Plane.detail=100")[0] == sig_of("hang", "frame", "Plane.detail=9")[0]
    assert sig_of("hang", "frame", "Plane")[0] != sig_of("hang", "frame", "Torus")[0]
    # two lanes reaching the same sanitizer stack are one signature
    st = ("==1==ERROR: AddressSanitizer: heap-buffer-overflow on address 0x1\n"
          "    #0 0x1 in app::Foo(int) /a/src/nodes/Foo.cpp:12\n    #1 0x2 in app::Bar() /a/src/core/Bar.cpp:40\n")
    assert sig_of("crash", "chain", "x", st)[0] == sig_of("crash", "param", "y", st)[0]
    drv = "  [pass] AUDIOTEST\n  [FAIL] MACROTEST (exit 1)\n  [CRASH] PLAYTEST\n  [xfail] OLDTEST\n"
    rows = parse_driver(drv)
    assert [(x["kind"], x["test"]) for x in rows] == [("invariant", "MACROTEST"), ("crash", "PLAYTEST")], rows
    assert classify("TIMEOUT ") == "hang" and classify("signal 11 ") == "crash" and classify("nan pixels") == "nan"
    assert classify("audio peak 4000") == "hot" and classify("nondeterministic") == "diff"
    pf = PF.match("FAIL     3.3s  i18n")
    assert pf and pf.group(3) == "i18n" and not PF.match("preflight: FAILED (1 failing of 7)")
    m = FF.match("FRAMEFUZZ CRASH(exit -11) Twist.angle=1e9")
    assert m and m.group(2) == "Twist.angle=1e9"
    with tempfile.TemporaryDirectory() as d:
        led = os.path.join(d, "seen.tsv")
        assert merge_ledger(led, rows) == {rows[0]["sig"], rows[1]["sig"]}
        assert merge_ledger(led, rows[:1]) == set()
        l2 = load_ledger(led)
        assert l2[rows[0]["sig"]][3] == "2" and l2[rows[1]["sig"]][3] == "1", l2
    assert corpus_kind("a/x.audio.inf") == "audio" and corpus_kind("a/x.inf") == "frame"
    assert patch_kind("node 0 Audio Osc\nend\naud 1 0 0\n") == "audio" and patch_kind("node 0 Sources Noise\nend\ncable 1 0 0\n") == "frame"
    assert isinstance(heavy_jobs(), list)
    cat = catalog()
    assert any(s == "tier1" for s, _ in cat) and any(s == "full" for s, _ in cat), "driver.sh --list-tests is empty"
    import select_tests
    select_tests.selftest()
    import shrink
    shrink.selftest()
    import relations
    relations.selftest()
    m = RF.match("RELATION FAIL reload\tdiff\tsaved patch renders differently: Notes Random Note Generator,Synths Analog\t"
                 "website/assets/templates/x.inf\t/tmp/out/fail/reload-1a2b.inf")
    assert m and m.group(2) == "reload" and m.group(3) == "diff" and m.group(6).endswith("reload-1a2b.inf"), m
    assert {"relations", "libfuzz", "opfuzz"} <= set(LANES)
    m = OPF.match("OPFUZZ FAIL op=37 seed=1001: after delete_node: cable 4000003 names a missing node (5 -> 2)  (repro /tmp/o.jsonl)")
    assert m and m.group(2) == "1001" and m.group(3).startswith("after delete_node"), m
    assert OPP.match("OPFUZZ seed=1 ops=480 applied=300 refused=180 undo-checks=40 nodes=12 cables=9  PASS")
    with tempfile.TemporaryDirectory() as d:
        os.makedirs(os.path.join(d, "hunt-libfuzz"))
        fr = fail_row("libfuzz", "crash", "fuzz_field", repro="x/crash-1", seed=7)
        open(os.path.join(d, "hunt-libfuzz", "hunt.tsv"), "w").write(fr.line() + "\n" + pass_row("libfuzz", seed=7).line() + "\nnoise\n")
        got = read_hunt_rows(d)
        assert [g["status"] for g in got] == ["FAIL", "PASS"] and got[0]["sig"] == fr["sig"], got
        led = os.path.join(d, "seen.tsv")
        os.environ["HUNT_LEDGER"] = led
        ns = argparse.Namespace(src=d, run="", dry=False)
        assert pull(ns) == 0 and fr["sig"] in load_ledger(led)
        assert pull(ns) == 0 and load_ledger(led)[fr["sig"]][3] == "2"
        del os.environ["HUNT_LEDGER"]
    with tempfile.TemporaryDirectory() as d:
        os.environ["HUNT_LEDGER"] = os.path.join(d, "seen.tsv")
        base = dict(lane="lsan", kind="crash", budget=1, out=d)
        leak = ("==1==ERROR: LeakSanitizer: detected memory leaks\n    #0 0x1 in app::Foo() /a/src/nodes/Foo.cpp:12\n"
                "    #1 0x2 in app::Bar() /a/src/core/Bar.cpp:40\n")
        assert wrap(argparse.Namespace(argv=["--", sys.executable, "-c", "import sys;sys.stderr.write(%r)" % leak], **base)) == 1
        assert wrap(argparse.Namespace(argv=["--", sys.executable, "-c", "print(1)"], **base)) == 0
        assert wrap(argparse.Namespace(argv=["--", sys.executable, "-c", "print('[FAIL] X');raise SystemExit(2)"], **base)) == 1
        # through the parser, exactly as hunt-night.yml calls it (the first night run printed usage instead)
        assert main([sys.argv[0], "wrap", "lsan", "crash", "--budget", "1", "--out", d, "--", sys.executable, "-c", "print(1)"]) == 0
        led = load_ledger(os.environ["HUNT_LEDGER"])
        assert len(led) == 2 and any(v[5] == "crash" for v in led.values()), led
        del os.environ["HUNT_LEDGER"]
    print("hunt selftest OK")
    return 0


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd")
    r = sub.add_parser("run")
    r.add_argument("lane", choices=sorted(LANES))
    for p in [r] + [sub.add_parser(t) for t in ("commit", "push", "night", "release")]:
        p.add_argument("--seed", type=int, default=1)
        p.add_argument("--budget", type=float, default=5)
        p.add_argument("--only", default="")
        p.add_argument("--out", default=os.path.join(ROOT, "build", "hunt"))
        p.add_argument("--bin", default=default_bin())
        p.add_argument("--base", default="")
        p.add_argument("--dry", action="store_true")
        p.add_argument("--keep", action="store_true", help="shrink each new .inf repro into tests/corpus (night does this)")
    s = sub.add_parser("select")
    s.add_argument("--base", default="")
    s.add_argument("--files", default="")
    s.add_argument("--tier", default="push", choices=("commit", "push"))
    lg = sub.add_parser("ledger")
    lg.add_argument("--new", action="store_true")
    c = sub.add_parser("corpus")
    c.add_argument("action", choices=["add", "list"])
    c.add_argument("file", nargs="?")
    c.add_argument("--lane", default="chain")
    c.add_argument("--kind", default="frame", choices=("audio", "frame"))
    pl = sub.add_parser("pull")
    pl.add_argument("--run", default="", help="GitHub run id (default: latest completed hunt-night)")
    pl.add_argument("--from", dest="src", default="", help="folder of already-downloaded artifacts")
    pl.add_argument("--dry", action="store_true")
    w = sub.add_parser("wrap")
    w.add_argument("lane")
    w.add_argument("kind", choices=KINDS)
    w.add_argument("--budget", type=float, default=30)
    w.add_argument("--out", default=os.path.join(ROOT, "build", "hunt"))
    w.add_argument("argv", nargs=argparse.REMAINDER)  # not "cmd": that is the subcommand's dest
    sub.add_parser("selftest")
    rest = None
    if len(argv) > 1 and argv[1] == "wrap" and "--" in argv:
        # argparse's REMAINDER takes "--budget/--out" too when they follow the positionals: split at "--" first
        i = argv.index("--")
        argv, rest = argv[:i], argv[i + 1:]
    a = ap.parse_args(argv[1:])
    if rest is not None:
        a.argv = rest

    if a.cmd == "selftest":
        return selftest()
    if a.cmd == "run":
        rows = run_lane(a)
        return 1 if any(x["status"] == "FAIL" for x in rows) else 0
    if a.cmd in ("commit", "push", "night", "release"):
        a.tier = a.cmd
        return run_tier(a)
    if a.cmd == "wrap":
        return wrap(a)
    if a.cmd == "pull":
        return pull(a)
    if a.cmd == "select":
        from select_tests import select
        sel = select(base=a.base, files=[f for f in a.files.split(",") if f] or None)
        print(sel.explain())
        print(",".join(sel.tests_for(a.tier)))
        return 0
    if a.cmd == "ledger":
        led = load_ledger(ledger_path())
        today = time.strftime("%Y-%m-%d")
        for v in sorted(led.values(), key=lambda v: v[2], reverse=True):
            if a.new and v[1] != today:
                continue
            print("\t".join(v[:7]) + "\t" + v[7][:100])
        print(f"# {len(led)} signature(s) in {ledger_path()}")
        return 0
    if a.cmd == "corpus":
        if a.action == "list":
            for f in corpus_files():
                print(os.path.relpath(f, ROOT))
            return 0
        if not a.file:
            raise SystemExit("corpus add FILE")
        d = os.path.join(CORPUS, a.lane)
        os.makedirs(d, exist_ok=True)
        text = open(a.file).read()
        name = hashlib.sha1(text.encode()).hexdigest()[:10] + (".audio" if a.kind == "audio" else "") + ".inf"
        open(os.path.join(d, name), "w").write(text)
        print(os.path.relpath(os.path.join(d, name), ROOT))
        return 0
    ap.print_help()
    return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv))
