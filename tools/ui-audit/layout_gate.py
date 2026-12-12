#!/usr/bin/env python3
"""Layout gate: no control may sit on another control, or be cut by a window that cannot scroll to it.

  python3 tools/ui-audit/layout_gate.py --app build-linux/Infinite      every surface at three window sizes
  python3 tools/ui-audit/layout_gate.py --app ... --surface History,v3d  only surfaces whose name holds one of these
  python3 tools/ui-audit/layout_gate.py --report-only                   re-read --out from an earlier run

Runs the crawler (src/app/selftest/UiAudit.cpp) in its layout mode (INFINITE_CRAWL_LAYOUT): every panel, every 3D
View tab and its overlays (Adjust Last card, Edit Mode bar), every 2D View state and one node of every type; panels
and views at 1600x1000, 1280x800 and 1024x700 (node bodies at the first size only). No clicks, dark theme only.

Gated checks, each on every control that draws:
  overlap   two controls share more than 2 x 2 px, in one window or across windows (a card over a bar). A popup, menu,
            tooltip or modal floats over the rest by design; a control that holds another whole is a backdrop.
  clipped   a control cut at a window edge that cannot be scrolled to show it (left/right, or top/bottom).

Intended layering that the rules above do not already allow goes in tools/ui-audit/layout_allow.tsv, one row per
case with its reason; nothing else loosens the gate. The canary (one of each fault, drawn on purpose) must fire, or
the run fails: a gate that finds nothing because it is not looking is worse than none.

Needs a build with the ImGui test engine hooks: Debug, or Linux TEST_HOOKS=1 tools/linux/build.sh. On Linux run it
under a display (xvfb-run). Exit 0 clean, 1 a finding not allowed or a canary missed, 2 the run did not finish.
"""
import argparse, os, re, subprocess, sys, tempfile, time

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
PATCH = os.path.join(ROOT, "tests/render3d/shadows.inf")   # a 3D scene, so the 3D View's tabs and overlays have items
ALLOW = os.path.join(ROOT, "tools/ui-audit/layout_allow.tsv")
GATED = ("overlap", "clipped")
# The canary's four faults: (check, label holds, detail holds). The two windows' overlap is reported on whichever of
# its pair the run lists second, so it is "Cross##canary" or "Same##canary", always with " in " for the other window.
CANARY = [("overlap", "Over B", ""), ("overlap", "##canary", " in "), ("clipped", "Cut off", ""),
          ("clipped", "Cut below", "tall")]
PAIR = re.compile(r"^with (.+) in (\S+), ")
DEFAULT_APP = {"linux": "build-linux/Infinite", "darwin": "build-dev/Infinite.app/Contents/MacOS/Infinite"}


def read_tsv(path):
    if not os.path.exists(path):
        return []
    lines = open(path, errors="replace").read().splitlines()
    if not lines:
        return []
    head = lines[0].split("\t")
    return [dict(zip(head, l.split("\t"))) for l in lines[1:] if l and not l.startswith("#")]


def read_allow():
    rows = []
    for r in read_tsv(ALLOW):
        if not r.get("reason", "").strip():
            print("layout_allow.tsv: a row without a reason is ignored: %s" % r)
            continue
        rows.append(r)
    return rows


def allowed_by(f, allow):
    """A row allows a finding on its control, or an overlap across windows whose other side is its control (that
    overlap is reported on whichever of the two the run lists second)."""
    m = PAIR.match(f.get("detail", "")) if f["check"] == "overlap" else None
    for a in allow:
        if a["check"] != f["check"]:
            continue
        if a["window"] in f["window"] and (a["label"] == "*" or a["label"] in f["label"]):
            return a
        if m and a["window"] in m.group(2) and a["label"] != "*" and a["label"] in m.group(1):
            return a
    return None


def run(a):
    out = a.out
    os.makedirs(out, exist_ok=True)
    for f in ("report.tsv", "progress.txt"):
        if os.path.exists(os.path.join(out, f)):
            os.remove(os.path.join(out, f))
    app = a.app or os.path.join(ROOT, DEFAULT_APP.get(sys.platform, DEFAULT_APP["linux"]))
    if not os.path.exists(app):
        print("no app at %s" % app)
        return None
    with open(app, "rb") as fh:
        if b"INFINITE_CRAWL_LAYOUT" not in fh.read():
            print("%s has no layout gate (needs the ImGui test engine hooks: Debug, or TEST_HOOKS=1 on Linux)" % app)
            return None
    env = dict(os.environ, INFINITE_CRAWL=out, INFINITE_CRAWL_LAYOUT="1", INFINITE_CRAWL_PATCH=PATCH,
               INFINITE_CRAWL_SIZES=a.sizes, HOME=tempfile.mkdtemp(prefix="layout-gate-home-"),
               INFINITE_REDUCEMOTION="1", INFINITE_NO_UPDATE_CHECK="1", INFINITE_NOSPLASH="1")
    if a.surface:
        env["INFINITE_CRAWL_SURFACE"] = "canary," + a.surface
    t0 = time.time()
    with open(os.path.join(out, "run.log"), "w") as log:
        p = subprocess.Popen([app], env=env, stdin=subprocess.DEVNULL, stdout=log, stderr=subprocess.STDOUT)
        killed = False
        try:
            p.wait(timeout=a.budget)
        except subprocess.TimeoutExpired:
            p.kill()
            killed = True
    prog_path = os.path.join(out, "progress.txt")
    prog = open(prog_path, errors="replace").read().splitlines() if os.path.exists(prog_path) else []
    return dict(secs=time.time() - t0, killed=killed, done=bool(prog) and prog[-1] == "done",
                last=prog[-1] if prog else "(no progress written)", rc=p.returncode)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--app", default="")
    ap.add_argument("--out", default=os.path.join(ROOT, "layout-gate"))
    ap.add_argument("--surface", default="", help="comma list: only surfaces whose name holds one of these")
    ap.add_argument("--sizes", default="1600x1000,1280x800,1024x700")
    ap.add_argument("--budget", type=int, default=2400, help="seconds before the run is killed")
    ap.add_argument("--report-only", action="store_true")
    a = ap.parse_args()

    status = None
    if not a.report_only:
        status = run(a)
        if status is None:
            return 2
    rows = read_tsv(os.path.join(a.out, "report.tsv"))
    canary = [r for r in rows if "UI audit canary" in r["window"]]
    found = [r for r in rows if r["check"] in GATED and "UI audit canary" not in r["window"]]
    missed = [c for c in CANARY if not any(r["check"] == c[0] and c[1] in r["label"] and c[2] in r["detail"] for r in canary)]
    allow = read_allow()
    used = set()
    bad, ok = [], []
    for f in found:
        hit = allowed_by(f, allow)
        if hit is None:
            bad.append(f)
        else:
            ok.append((f, hit["reason"]))
            used.add(id(hit))
    stale = [x for x in allow if id(x) not in used]

    lines = ["# Layout gate", ""]
    if status is not None:
        lines.append("%.0f s, %s; last step: %s" % (status["secs"], "killed at the budget" if status["killed"] else
                                                     "finished" if status["done"] else "exited %s before the end" % status["rc"],
                                                     status["last"]))
    lines.append("Canary: %s" % ("all four faults found" if not missed else "MISSED " + ", ".join("%s %s" % (c[0], c[1]) for c in missed)))
    lines.append("%d overlaps or cuts, %d allowed, %d to fix" % (len(found), len(ok), len(bad)))
    lines.append("")
    if bad:
        lines += ["| Check | State | Window | Control | Detail |", "|---|---|---|---|---|"]
        for r in bad:
            lines.append("| %s | %s | %s | %s | %s |" % (r["check"], r["state"], r["window"], r["label"].replace("|", "\\|"), r["detail"]))
        lines.append("")
    if ok:
        lines += ["Allowed:", ""]
        for r, why in ok:
            lines.append("- %s %s / %s: %s" % (r["check"], r["window"].rsplit("/", 1)[-1], r["label"], why))
        lines.append("")
    if stale:
        lines += ["Allow-list rows that matched nothing (remove them once their fix is in):", ""]
        for x in stale:
            lines.append("- %s %s / %s: %s" % (x["check"], x["window"], x["label"], x["reason"]))
        lines.append("")
    if os.path.isdir(os.path.join(a.out, "shots")):
        lines.append("Pictures of each state with a finding: %s/shots" % a.out)
    text = "\n".join(lines) + "\n"
    with open(os.path.join(a.out, "report.md"), "w") as f:
        f.write(text)
    print(text)
    if os.environ.get("GITHUB_STEP_SUMMARY"):
        with open(os.environ["GITHUB_STEP_SUMMARY"], "a") as f:
            f.write(text)
    if status is not None and not status["done"]:
        return 2
    return 1 if bad or missed else 0


if __name__ == "__main__":
    sys.exit(main())
