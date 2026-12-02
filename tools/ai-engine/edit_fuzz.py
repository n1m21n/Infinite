#!/usr/bin/env python3
"""Malformed-call fuzzer for the agent edit path (`Infinite --edit patch calls out`).

An agent will send wrong types, missing params, huge numbers, stale node refs and
broken JSON. The contract: the app never crashes or hangs, always prints one JSON
result, exits 0 (applied) or 3 (E_EDIT, nothing written), and an applied edit writes
a patch that loads and saves again. Anything else is a finding.

  edit_fuzz.py [--bin PATH] [--n 150] [--seed 1] [--out DIR] [--patches a.inf,b.inf]

Prints one `HUNT lane=agent-edit ...` row per finding (tools/hunt format) and a
summary. Exit 1 if any finding. No GPU or audio needed beyond what --edit itself does.

Infinite, by Naman Soni (n1m21n), https://infinitedevices.org
"""
import argparse, json, os, random, subprocess, sys, time

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
VERBS = ["add", "remove", "set", "connect", "disconnect", "mod", "expr", "bypass",
         "look", "place", "camera", "light", "check", "undo", "batch", "nope", ""]
KEYS = ["gain", "freq", "x", "", "a" * 300, "../../etc", "mix", "volume", "frequency", "rotation", "shapeType", "\u0000", "‮"]
TYPES = ["gaussianblur", "Gaussian Blur", "osc", "Audio Oscillator", "star", "", "x" * 500, "Utility Output", "field-pixel", None, 7]
NUMS = [0, 1, -1, 2, 3, 99, 2**31, 2**63, -2**63, 1e308, -1e308, 1e-320, 0.5, 3.7, True, False, None]
STRS = ["selected", "all", "out", "fx", "", "Output", " ", "*", "..", "node 1", "1", "-1"]


def junk(r, depth=0):
    c = r.random()
    if c < 0.35: return r.choice(NUMS)
    if c < 0.65: return r.choice(STRS + KEYS)
    if c < 0.75: return r.choice(["nan", "inf", "-inf", "1e999", "0x10", "1,5"])
    if c < 0.85 and depth < 3: return [junk(r, depth + 1) for _ in range(r.randint(0, 4))]
    if depth < 3: return {r.choice(KEYS): junk(r, depth + 1) for _ in range(r.randint(0, 3))}
    return None


def params(r):
    p = {}
    for k in r.sample(["node", "id", "type", "key", "value", "src", "dst", "slot", "srcOut", "on", "params", "expr",
                       "polarity", "depth", "centre", "pos", "x", "y", "z", "name", "index", "calls"], r.randint(0, 6)):
        if k == "type": p[k] = r.choice(TYPES)
        elif k == "key": p[k] = r.choice(KEYS)
        elif k == "params": p[k] = {r.choice(KEYS): junk(r) for _ in range(r.randint(0, 3))}
        else: p[k] = junk(r)
    return p


def call(r):
    c = {"method": r.choice(VERBS), "params": params(r)}
    q = r.random()
    if q < 0.05: c.pop("params")
    elif q < 0.08: c.pop("method")
    elif q < 0.10: c["params"] = junk(r)
    return c


def case(r):
    q = r.random()
    if q < 0.06: return r.choice(["", "null", "{}", "[", "[1,2]", '"x"', '[{"method":"set"', "[[]]", "\u0000", "0"])
    n = r.choice([0, 1, 1, 2, 3, 6, 25])
    calls = [call(r) for _ in range(n)]
    if q < 0.12 and calls:  # one good-looking add first, then junk wired to it
        calls.insert(0, {"method": "add", "params": {"type": "gaussianblur", "id": "g"}})
        calls.append({"method": "connect", "params": {"src": "g", "dst": junk(r), "slot": junk(r)}})
    return json.dumps(calls)


def run(binp, patch, calls, out, timeout):
    env = dict(os.environ, INFINITE_NO_UPDATE_CHECK="1")
    t0 = time.time()
    try:
        p = subprocess.run([binp, "--edit", patch, calls, out], capture_output=True, text=True, errors="replace", timeout=timeout, env=env)
        return p.returncode, p.stdout, p.stderr, time.time() - t0
    except subprocess.TimeoutExpired:
        return "timeout", "", "", time.time() - t0


def last_json(text):
    for ln in reversed(text.strip().splitlines()):
        ln = ln.strip()
        if ln.startswith("{"):
            try: return json.loads(ln)
            except Exception: return None
    return None


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--bin", default=os.path.join(ROOT, "build-dev/Infinite.app/Contents/MacOS/Infinite"))
    ap.add_argument("--n", type=int, default=150)
    ap.add_argument("--seed", type=int, default=1)
    ap.add_argument("--out", default=os.path.join(ROOT, "build", "edit-fuzz"))
    ap.add_argument("--patches", default="website/assets/templates/3d.inf,tests/headless/topology/g11_open_blend.inf")
    ap.add_argument("--timeout", type=int, default=45)
    a = ap.parse_args()
    os.makedirs(a.out, exist_ok=True)
    patches = [p if os.path.isabs(p) else os.path.join(ROOT, p) for p in a.patches.split(",")]
    r = random.Random(a.seed)
    finds, t0 = [], time.time()
    for i in range(a.n):
        patch = r.choice(patches)
        calls = case(r)
        cf, of = os.path.join(a.out, f"case{i}.json"), os.path.join(a.out, f"case{i}.inf")
        open(cf, "w").write(calls)
        rc, so, se, secs = run(a.bin, patch, cf, of, a.timeout)
        why = None
        j = last_json(so) if rc in (0, 3) else None
        if rc == "timeout": why = ("hang", "timeout")
        elif not isinstance(rc, int) or rc < 0 or rc >= 124: why = ("crash", f"exit {rc}")
        elif rc not in (0, 3): why = ("invariant", f"unexpected exit {rc}")
        elif j is None: why = ("invariant", "no JSON result on stdout")
        elif rc == 0 and not os.path.exists(of): why = ("invariant", "exit 0 but no output patch")
        elif rc == 3 and os.path.exists(of): why = ("invariant", "failed edit still wrote a patch")
        elif rc == 3 and not any(e.get("code", "").startswith("E_") for e in j.get("errors", [])): why = ("invariant", "exit 3 without an E_ error")
        elif rc == 0 and j.get("ok") is not True: why = ("invariant", "exit 0 but ok is not true")
        elif secs > 20: why = ("hang", f"slow {secs:.0f}s")
        if not why and rc == 0:  # applied: the written patch must reload and save again
            rc2, so2, _, _ = run(a.bin, of, os.path.join(a.out, "empty.json"), of + ".re", a.timeout) if open(os.path.join(a.out, "empty.json"), "w").write("[]") is not None else (0, "", "", 0)
            if rc2 != 0: why = ("invariant", f"applied patch does not reload (exit {rc2})")
        if why:
            flaky = ""
            if why[0] in ("crash", "hang"):  # same input again: deterministic or intermittent?
                rc_b, _, _, _ = run(a.bin, patch, cf, of + ".b", a.timeout)
                flaky = " repeat=" + ("same" if rc_b == rc else "differs")
            open(os.path.join(a.out, f"case{i}.stderr"), "w").write(se[-4000:])
            finds.append((i, why, patch, cf))
            print(f"HUNT lane=agent-edit status=FAIL sig=- kind={why[0]} repro={os.path.relpath(cf, ROOT)} seed={a.seed} secs={secs:.1f} case={i} why={why[1].replace(' ', '_')} patch={os.path.basename(patch)}{flaky} stderr={os.path.relpath(os.path.join(a.out, f'case{i}.stderr'), ROOT)}", flush=True)
        else:
            for f in (cf, of, of + ".re"):
                if os.path.exists(f): os.remove(f)
    print(f"# edit_fuzz: {a.n} cases, seed {a.seed}, {len(finds)} finding(s), {time.time()-t0:.0f}s", flush=True)
    return 1 if finds else 0


if __name__ == "__main__":
    sys.exit(main())
