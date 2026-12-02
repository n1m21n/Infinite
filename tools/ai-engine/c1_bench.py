#!/usr/bin/env python3
"""C1 benchmark (docs/plans/ai-engine): how well an agent edits Infinite from a one-line ask.

Reuses Field Coder's frozen bench_v3 (docs/research/field-coder/data/bench_v3.json, frozen at c111a8fc) instead of a
second task set. For each task:

  pass     the task's full attribute checks (hue range, onset count, param value, node / wire present ...), graded
           by the same headless oracle as tools/field-coder/bench.py (verify_artifact, honest mode)
  close    how near the answer's picture or sound is to the reference answer's (0..1): a 128 px frame at t = 1 s
           (1 - mean abs pixel diff) or the audio summary's numbers (1 - mean relative diff). Secondary: a right
           answer may look different from the reference; pass is the score that gates a change.

  c1_bench.py --arm reference            grade the reference answers (sanity: should all pass)
  c1_bench.py --arm haiku --split dev    one claude -p call per task (no tools), then grade
  c1_bench.py ... --limit N --ids a,b    subsets
  c1_bench.py --replay c1-haiku-dev.json regrade a stored run's answers (no model calls)
  c1_bench.py ... --engine app           apply edit calls with the app itself (Infinite --edit) instead of Python
  c1_bench.py ... --min-pass N           exit 1 below N passes (CI)

Writes docs/research/ai-engine/c1-<arm>-<split>.json. The binary is INFINITE_BIN or the oracle default (build-dev).
Infinite, by Naman Soni (n1m21n), https://infinitedevices.org
"""
from __future__ import annotations

import argparse, json, os, re, subprocess, sys, tempfile, time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
FC = ROOT / "tools" / "field-coder"
sys.path.insert(0, str(FC))
import oracles  # noqa: E402
import context as task_context  # noqa: E402
from engine import get_domain_prompt, verify_artifact  # noqa: E402

BENCH = ROOT / "docs" / "research" / "field-coder" / "data" / "bench_v3.json"
OUT = ROOT / "docs" / "research" / "ai-engine"
BIN = os.environ.get("INFINITE_BIN") or oracles.DEFAULT_BIN
SOUND = ("field-synth", "field-effect", "field-notes", "equation")
MODELS = {"haiku": "claude-haiku-5-5", "sonnet": "claude-sonnet-5-5", "opus": "claude-opus-5-5"}


def wants(t):
    p = t.get("predicates") if isinstance(t.get("predicates"), dict) else {}
    audio = bool(t.get("want_audio") or t["kind"] in SOUND or p.get("audible"))
    render = bool(t.get("want_render") or any(p.get(k) for k in ("non_black", "has_detail", "motion_changes")))
    return render, audio


def as_patch(t, answer):
    k = t["kind"]
    if k == "propose":
        return oracles.apply_propose(t.get("start_patch") or "", answer, BIN)
    if k in ("inf", "patch"):
        return answer
    return oracles.wrap_code_as_patch(answer, k)


def media(t, answer):
    """('png', path) or ('audio', summary dict) or None."""
    try:
        patch = as_patch(t, answer)
    except Exception:
        return None
    d = Path(tempfile.mkdtemp(prefix="c1_"))
    (d / "p.inf").write_text(patch, encoding="utf-8")
    _, audio = wants(t)
    if audio:
        rc, out, _ = oracles._run_cmd([BIN, "--audio-summary", str(d / "p.inf"), str(d / "a.json"), "--duration", "1.2", "--isolated"])
        rep = oracles._last_json_line(out)
        s = rep.get("audio_summary")
        if s is None and (d / "a.json").exists():
            s = json.loads((d / "a.json").read_text())
        return ("audio", s) if s else None
    (d / "f").mkdir()
    rc, out, _ = oracles._run_cmd([BIN, "--frame", str(d / "p.inf"), "1.0", str(d / "f") + "/", "--size", "128x128", "--isolated"])
    files = oracles._last_json_line(out).get("files") or []
    return ("png", files[0]) if files and os.path.exists(files[0]) else None


def _nums(s, pre=""):
    out = {}
    for k, v in (s or {}).items():
        if isinstance(v, bool):
            continue
        if isinstance(v, (int, float)):
            out[pre + k] = float(v)
        elif isinstance(v, dict):
            out.update(_nums(v, pre + k + "."))
    return out


def closeness(a, b):
    if not a or not b or a[0] != b[0]:
        return 0.0
    if a[0] == "png":
        return round(1.0 - oracles._png_pixel_diff(a[1], b[1]), 4)
    na, nb = _nums(a[1]), _nums(b[1])
    keys = [k for k in na if k in nb]
    if not keys:
        return 0.0
    rel = [abs(na[k] - nb[k]) / max(abs(na[k]), abs(nb[k]), 1e-6) for k in keys]
    return round(1.0 - sum(min(r, 1.0) for r in rel) / len(rel), 4)


def ask(model, t, extra=False):
    c = t.get("context")
    ctx = t.get("start_patch") or (c.get("start_patch") if isinstance(c, dict) else None)
    sys_p = get_domain_prompt(t["kind"]) + "\n\nReply with only the answer (code, patch or JSON), no prose, no code fences."
    user = f"Kind: {t['kind']}\nTask: {t['prompt']}\n" + (f"\nCurrent patch:\n{ctx}\n" if ctx else "")
    if extra:  # C4: node map, live state, an example for the kind (tools/field-coder/context.py)
        more = task_context.for_task(t["kind"], t["prompt"], ctx)
        user += f"\n{more}\n" if more else ""
    t0 = time.monotonic()
    r = subprocess.run(["claude", "-p", "--model", model, "--tools", "", "--strict-mcp-config", "--no-session-persistence", "--output-format", "json",
                        "--system-prompt", sys_p, user], capture_output=True, text=True, timeout=240)
    ms = (time.monotonic() - t0) * 1000
    try:
        j = json.loads(r.stdout)
        text, usage, cost = j.get("result", ""), j.get("usage", {}), j.get("total_cost_usd", 0.0)
    except Exception:
        text, usage, cost = "", {}, 0.0
    m = re.search(r"```[a-zA-Z0-9]*\n(.*?)```", text, re.S)
    return (m.group(1) if m else text).strip() + "\n", ms, usage, cost


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--arm", default="reference", choices=["reference", *MODELS])
    ap.add_argument("--split", default="dev", choices=["dev", "test", "all"])
    ap.add_argument("--limit", type=int)
    ap.add_argument("--ids")
    ap.add_argument("--replay", help="a stored c1-*.json: regrade its answers, no model calls")
    ap.add_argument("--engine", default="python", choices=["python", "app"])
    ap.add_argument("--min-pass", type=int)
    ap.add_argument("--context", action="store_true", help="C4 task context: node map, live state, example per kind")
    ap.add_argument("--out", help="result file (default docs/research/ai-engine/c1-<arm>-<split>.json)")
    a = ap.parse_args()
    oracles.PROPOSE_ENGINE = a.engine
    stored = {}
    if a.replay:
        rp = Path(a.replay) if Path(a.replay).exists() else OUT / a.replay
        prev = json.loads(rp.read_text())
        stored = {r["id"]: r["answer"] for r in prev["rows"]}
        a.arm, a.split = prev["arm"], prev["split"]
    tasks = [t for t in json.loads(BENCH.read_text())["tasks"] if a.split == "all" or t["split"] == a.split]
    if a.ids:
        want = set(a.ids.split(","))
        tasks = [t for t in tasks if t["id"] in want]
    tasks = tasks[: a.limit] if a.limit else tasks
    rows = []
    for i, t in enumerate(tasks, 1):
        if a.arm == "reference":
            ans, ms, usage, cost = t["reference"], 0.0, {}, 0.0
        elif a.replay:
            if t["id"] not in stored:
                continue
            ans, ms, usage, cost = stored[t["id"]], 0.0, {}, 0.0
        else:
            ans, ms, usage, cost = ask(MODELS[a.arm], t, a.context)
        render, audio = wants(t)
        g = verify_artifact(ans, domain=t["kind"], want_render=render, want_audio=audio, predicates=t.get("predicates"),
                            start_patch=t.get("start_patch"), bin_path=BIN)
        close = 1.0 if a.arm == "reference" else (closeness(media(t, ans), media(t, t["reference"])) if g.get("compiled") else 0.0)
        row = {"id": t["id"], "kind": t["kind"], "level": t.get("level"), "source": t.get("source"), "pass": bool(g.get("ok")),
               "compiled": bool(g.get("compiled")), "close": close, "ms": round(ms), "cost_usd": cost,
               "tokens_out": usage.get("output_tokens"), "errors": [str(e.get("message", ""))[:160] for e in (g.get("errors") or [])[:3]],
               "answer": ans}
        rows.append(row)
        print(f"[{i}/{len(tasks)}] {t['id']:<14} {t['kind']:<15} pass={int(row['pass'])} close={close:.2f} {row['errors'][:1]}", flush=True)
    n = len(rows)
    summ = {"arm": a.arm, "split": a.split, "bench": "bench_v3@c111a8fc", "bin": BIN, "engine": a.engine, "context": a.context,
            "replay": a.replay, "n": n,
            "pass": sum(r["pass"] for r in rows), "pass_rate": round(sum(r["pass"] for r in rows) / max(n, 1), 4),
            "compiled_rate": round(sum(r["compiled"] for r in rows) / max(n, 1), 4),
            "close_mean": round(sum(r["close"] for r in rows) / max(n, 1), 4),
            "cost_usd": round(sum(r["cost_usd"] or 0 for r in rows), 4),
            "by_kind": {}, "rows": rows}
    for r in rows:
        k = summ["by_kind"].setdefault(r["kind"], [0, 0])
        k[0] += r["pass"]; k[1] += 1
    OUT.mkdir(parents=True, exist_ok=True)
    p = Path(a.out) if a.out else OUT / (f"c1-{a.arm}-{a.split}" + ("-replay" if a.replay else "") + ".json")
    p.write_text(json.dumps(summ, indent=1))
    print(f"\n{a.arm} {a.split}: pass {summ['pass']}/{n} ({summ['pass_rate']:.0%}), compiled {summ['compiled_rate']:.0%}, "
          f"close {summ['close_mean']:.2f}, ${summ['cost_usd']}, engine {a.engine}  -> {p}")
    if a.min_pass is not None and summ["pass"] < a.min_pass:
        print(f"FAIL: {summ['pass']} < --min-pass {a.min_pass}")
        sys.exit(1)


if __name__ == "__main__":
    main()
