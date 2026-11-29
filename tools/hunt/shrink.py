#!/usr/bin/env python3
"""Shrink a failing .inf to the smallest patch that still fails the same way (ddmin).

  shrink.py IN.inf OUT.inf [--kind audio|frame] [--bin PATH] [--budget MIN]
  shrink.py IN.inf OUT.inf --cmd 'Infinite --validate {patch}' --rc 4
  shrink.py selftest

Units, in passes until nothing more goes: whole nodes (a node takes every link,
modulation, palette, expression and perf line that names it), then the other
top-level lines, then param lines inside the nodes left. chain_fuzz only drops a
tail; this removes any subset, so a 9-node graph whose bug is nodes 2 and 6
comes out as 2 nodes.

A candidate "still fails" only when it fails with the same kind and detail
class as the original (the default check is chain_fuzz's Runner: validate,
then two renders or two audio summaries). Node indexes are not renumbered; the
loader keys nodes by index, and a candidate it rejects simply does not count.
"""
import argparse
import os
import shlex
import subprocess
import sys
import tempfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", ".."))

# tag -> positions (in the split line) that hold node indexes
REFS = {"cable": (1, 3), "geo": (1, 3), "aud": (1, 3), "note": (1, 3), "mod": (1, 3),
        "pal": (1,), "expr": (1,), "exprcurve": (1,), "hostparam": (2,), "perf": (2,), "perftarget": (2,)}
PARAM_TAGS = ("f", "i", "b", "c", "s")


def parse(text):
    """-> (head, nodes{idx: [lines]}, order[idx], others[(line, refs)])."""
    head, nodes, order, others = [], {}, [], []
    ids = {}  # `id synth` inside a node block -> that node's index; links may name either
    cur = None
    for ln in text.splitlines():
        tok = ln.split()
        tag = tok[0] if tok else ""
        if cur is not None:
            nodes[cur].append(ln)
            if tag == "id" and len(tok) >= 2:
                ids[tok[1]] = cur
            if tag == "end":
                cur = None
            continue
        if tag == "node" and len(tok) >= 2:
            cur = tok[1]
            nodes[cur] = [ln]
            order.append(cur)
            continue
        if not order and not others and (tag in ("infinite-patch", "") or ln.startswith("#")):
            head.append(ln)
            continue
        refs = tuple(tok[i] for i in REFS.get(tag, ()) if i < len(tok))
        others.append((ln, refs))
    others = [(ln, tuple(ids.get(r, r) for r in refs)) for ln, refs in others]
    return head, nodes, order, others


def render(head, nodes, order, others, keep_nodes=None, keep_others=None):
    keep_nodes = set(order if keep_nodes is None else keep_nodes)
    out = list(head)
    for i in order:
        if i in keep_nodes:
            out += nodes[i]
    for k, (ln, refs) in enumerate(others):
        if keep_others is not None and k not in keep_others:
            continue
        if all(r in keep_nodes for r in refs):
            out.append(ln)
    return "\n".join(out) + "\n"


def ddmin(items, fails, deadline):
    """Classic delta debugging: smallest subset of items for which fails(subset) holds."""
    n = 2
    while len(items) >= 2 and time.time() < deadline:
        chunk = max(1, len(items) // n)
        parts = [items[i:i + chunk] for i in range(0, len(items), chunk)]
        reduced = False
        for p in parts:
            if fails(p):
                items, n, reduced = p, 2, True
                break
        if not reduced:
            for p in parts:
                rest = [x for x in items if x not in p]
                if rest and fails(rest):
                    items, n, reduced = rest, max(n - 1, 2), True
                    break
        if not reduced:
            if n >= len(items):
                break
            n = min(len(items), n * 2)
    if len(items) == 1 and time.time() < deadline and fails([]):
        return []
    return items


def shrink_text(text, fails, budget_s=600):
    """fails(text) -> bool. Returns the smallest failing text found within the budget."""
    deadline = time.time() + budget_s
    assert fails(text), "the input does not fail; nothing to shrink"
    while time.time() < deadline:
        before = text
        head, nodes, order, others = parse(text)
        keep = ddmin(order, lambda sub: fails(render(head, nodes, order, others, keep_nodes=sub)), deadline)
        text = render(head, nodes, order, others, keep_nodes=keep)
        head, nodes, order, others = parse(text)
        idx = list(range(len(others)))
        keep_o = ddmin(idx, lambda sub: fails(render(head, nodes, order, others, keep_others=set(sub))), deadline)
        text = render(head, nodes, order, others, keep_others=set(keep_o))
        # params inside the nodes that are left: each param line is one unit
        head, nodes, order, others = parse(text)
        params = [(i, k) for i in order for k, ln in enumerate(nodes[i]) if ln.split()[:1] and ln.split()[0] in PARAM_TAGS]

        def with_params(sub):
            s = set(sub)
            nn = {i: [ln for k, ln in enumerate(nodes[i]) if (i, k) in s or not (ln.split()[:1] and ln.split()[0] in PARAM_TAGS)] for i in order}
            return render(head, nn, order, others)
        keep_p = ddmin(params, lambda sub: fails(with_params(sub)), deadline)
        text = with_params(keep_p)
        if text == before:
            break
    return text


def runner_check(binary, kind, out):
    sys.path.insert(0, os.path.join(ROOT, "scripts"))
    from chain_fuzz import Runner, known_nondeterministic
    from hunt import classify
    run, known = Runner(binary, out, 60), known_nondeterministic()
    n = [0]

    def verdict(text):
        n[0] += 1
        st, detail = run.execute(text, "audio" if kind == "audio" else "picture", [], {}, f"shrink{n[0] % 4}", known)
        return st, classify(detail) if st == "fail" else "", detail.split(" ")[0] if st == "fail" else ""
    return verdict


def cmd_check(cmd, want_rc, out, match=""):
    """Failing = exit code want_rc AND (when given) output matching `match`. The exit code alone
    slips: an empty patch is also 'invalid', so ddmin would shrink every bug to nothing."""
    import re
    rx = re.compile(match) if match else None

    def verdict(text):
        pf = os.path.join(out, "cand.inf")
        open(pf, "w").write(text)
        try:
            p = subprocess.run(cmd.replace("{patch}", shlex.quote(pf)), shell=True, capture_output=True, text=True, timeout=120)
            rc, txt = p.returncode, p.stdout + p.stderr
        except subprocess.TimeoutExpired:
            rc, txt = "timeout", ""
        ok = str(rc) == str(want_rc) and (rx is None or rx.search(txt))
        return ("fail" if ok else "pass"), str(rc), ""
    return verdict


def selftest():
    text = "\n".join([
        "infinite-patch 1",
        "node 0 Sources Noise", "pos 0 0", "f scale 2", "f speed 1", "end",
        "node 1 Filters Blur", "pos 1 0", "f radius 900", "i passes 3", "end",
        "node 2 Filters Sharpen", "pos 2 0", "f amount 1", "end",
        "node 3 Output Output", "pos 3 0", "end",
        "cable 1 0 0", "cable 2 0 1", "cable 3 0 2", "mod 2 amount 0 0 0 1 0.5", "transport 120 4",
    ]) + "\n"
    h, nodes, order, others = parse(text)
    assert order == ["0", "1", "2", "3"] and len(others) == 5 and others[3][1] == ("2", "0"), others
    # dropping node 1 drops both cables that name it
    r = render(h, nodes, order, others, keep_nodes=["0", "2", "3"])
    assert "cable 1 0 0" not in r and "cable 2 0 1" not in r and "cable 3 0 2" in r and "mod 2" in r
    # the "bug": Blur with radius 900 fed by any source
    calls = [0]

    def fails(t):
        calls[0] += 1
        return "Blur" in t and "f radius 900" in t and "cable 1 0 0" in t
    small = shrink_text(text, fails, 30)
    h, nodes, order, others = parse(small)
    assert order == ["0", "1"], (order, small)
    assert [ln for ln, _ in others] == ["cable 1 0 0"], others
    assert "f scale" not in small and "i passes" not in small and "f radius 900" in small, small
    # links that name nodes by id resolve to the node's index
    named = "infinite-patch 1\nnode 4 Sources Noise\n  id src\nend\nnode 7 Output Output\n  id out\nend\ncable out 0 src\n"
    h, nodes, order, others = parse(named)
    assert others == [("cable out 0 src", ("7", "4"))], others
    assert "cable out 0 src" in render(h, nodes, order, others) and "cable" not in render(h, nodes, order, others, keep_nodes=["7"])
    assert ddmin(list(range(16)), lambda s: 3 in s and 11 in s, time.time() + 5) == [3, 11]
    print(f"shrink selftest OK ({calls[0]} candidate runs)")


def main(argv):
    if len(argv) > 1 and argv[1] == "selftest":
        selftest()
        return 0
    ap = argparse.ArgumentParser()
    ap.add_argument("inp")
    ap.add_argument("out")
    ap.add_argument("--kind", default="frame", choices=("audio", "frame"))
    ap.add_argument("--bin", default="")
    ap.add_argument("--cmd", default="", help="shell command with {patch}; failing = exit code --rc")
    ap.add_argument("--rc", default="")
    ap.add_argument("--match", default="", help="regex the failing output must contain (strongly advised with --cmd)")
    ap.add_argument("--budget", type=float, default=10, help="minutes")
    a = ap.parse_args(argv[1:])
    work = tempfile.mkdtemp(prefix="shrink-")
    if a.cmd:
        verdict = cmd_check(a.cmd, a.rc, work, a.match)
        if not a.match:
            print("shrink: warning: no --match; any run with the same exit code counts, so the result may slip to a different failure")
    else:
        sys.path.insert(0, HERE)
        from hunt import default_bin
        verdict = runner_check(a.bin or default_bin(), a.kind, work)
    text = open(a.inp).read()
    st, k0, d0 = verdict(text)
    if st != "fail":
        print(f"shrink: {a.inp} does not fail ({st}); nothing to do")
        return 2
    def same(t):
        v = verdict(t)
        return v[0] == "fail" and v[1] == k0 and v[2] == d0
    small = shrink_text(text, same, a.budget * 60)
    open(a.out, "w").write(small)
    h, n, o, _ = parse(text)
    h2, n2, o2, _ = parse(small)
    if not o2:
        print("shrink: warning: no nodes left; the check is probably too loose (add --match)")
    print(f"shrink: {len(o)} -> {len(o2)} nodes, {len(text.splitlines())} -> {len(small.splitlines())} lines -> {a.out}")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
