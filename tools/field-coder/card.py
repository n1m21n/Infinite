"""Task cards: the one call an orchestrator (the chat agent, a Band member) makes to Field Coder.

A card asks for one small, checkable edit. Field Coder either returns an edit that passed every check,
or hands the card back with a typed reason, so the orchestrator never applies a broken edit.

Card (plan Block 3.1):
  {
    "kind":        "field-pixel" | "field-synth" | ... | "inf" | "propose",
    "target":      {"node": "3", "code": "<current code>"}        # code kinds: edit this code (or omit code: new)
                   {"patch": "<.inf text>", "node": "shape"}      # propose: edit this patch, around this node
    "intent":      "make it bluer and slower",
    "constraints": ["keep the speed param"],                      # optional, plain words
    "accept":      {"hue_range": [200, 250]},                     # optional, oracle predicates the edit must pass
    "budget_ms":   4000                                           # optional, default 4000
  }

Result: {"ok": true, "kind", "output", "checks", "ms", "model", "adapter"}            edit passed
        {"ok": false, "handback": CODE, "reason", "last_output", "errors", "ms"}      do it yourself

Hand-back codes:
  E_CARD         the card is malformed (fix the card, do not retry as is)
  E_UNAVAILABLE  no local model on this machine (no Field Coder pack and no MLX)
  E_COMPILE      nothing it wrote compiled or validated
  E_ACCEPT       it compiled but failed the card's own checks
  E_BUDGET       it compiled, but the time budget ran out before an edit passed

Infinite, by Naman Soni (n1m21n), https://infinitedevices.org
"""
from __future__ import annotations

import json
import re
import time
from typing import Any, Dict, List, Optional, Tuple

CODE_CARD_KINDS = ("field-pixel", "field-synth", "field-effect", "field-notes", "field-primitive",
                   "field-modifier", "sketch", "sketch3d", "shadertoy", "formula", "equation")
GRAPH_CARD_KINDS = ("inf", "propose")
CARD_KINDS = CODE_CARD_KINDS + GRAPH_CARD_KINDS
SOUND_KINDS = ("field-synth", "field-effect", "field-notes", "equation")
PICTURE_KINDS = ("field-pixel", "sketch", "formula", "shadertoy", "field-primitive", "field-modifier", "sketch3d")
HANDBACKS = ("E_CARD", "E_UNAVAILABLE", "E_COMPILE", "E_ACCEPT", "E_BUDGET")
DEFAULT_BUDGET_MS = 4000
_KNOWN_KEYS = {"kind", "target", "intent", "constraints", "accept", "budget_ms", "id"}


def handback(code: str, reason: str, last_output: str = "", errors: Optional[List[Any]] = None,
             ms: float = 0.0) -> Dict[str, Any]:
    assert code in HANDBACKS, code
    return {"ok": False, "handback": code, "reason": reason, "last_output": last_output,
            "errors": list(errors or []), "ms": round(ms, 1)}


def validate_card(card: Any) -> List[str]:
    """Every problem with the card, in plain words; empty when the card is good."""
    if not isinstance(card, dict):
        return ["a card is a JSON object"]
    if "__bad_json__" in card:
        return [f"the card is not JSON: {card['__bad_json__']}"]
    problems: List[str] = []
    extra = sorted(set(card) - _KNOWN_KEYS)
    if extra:
        problems.append(f"unknown keys: {', '.join(extra)}")
    kind = card.get("kind")
    if kind not in CARD_KINDS:
        problems.append(f"kind must be one of {', '.join(CARD_KINDS)}")
    intent = card.get("intent")
    if not isinstance(intent, str) or not intent.strip():
        problems.append("intent is the change in plain words, and it is missing")
    target = card.get("target", {})
    if not isinstance(target, dict):
        problems.append("target is an object")
        target = {}
    if kind == "propose" and not str(target.get("patch") or "").strip():
        problems.append("a propose card needs target.patch, the .inf text to edit")
    if "code" in target and not isinstance(target["code"], str):
        problems.append("target.code is text")
    cons = card.get("constraints", [])
    if not isinstance(cons, list) or not all(isinstance(c, str) for c in cons):
        problems.append("constraints is a list of strings")
    acc = card.get("accept", {})
    if not isinstance(acc, dict):
        problems.append("accept is an object of checks")
    elif acc:
        try:
            import oracles  # noqa: PLC0415
            bad = sorted(k for k in acc if k not in oracles.KNOWN_PREDICATES)
        except ImportError:
            bad = []
        if bad:
            problems.append(f"unknown checks in accept: {', '.join(bad)}")
    b = card.get("budget_ms", DEFAULT_BUDGET_MS)
    if not isinstance(b, (int, float)) or isinstance(b, bool) or not (500 <= b <= 60000):
        problems.append("budget_ms is a number from 500 to 60000")
    return problems


# ---- context: only the target ------------------------------------------------------------------

_NODE_RE = re.compile(r"^node\s+(\d+)\s+\S+\s+(.+?)\s*$")


def _blocks(patch: str) -> Tuple[List[str], List[Dict[str, Any]], List[str]]:
    """Split .inf text into header lines, node blocks and the lines after them (cables, mods...)."""
    header: List[str] = []
    nodes: List[Dict[str, Any]] = []
    rest: List[str] = []
    cur: Optional[Dict[str, Any]] = None
    for line in patch.splitlines():
        m = _NODE_RE.match(line)
        if m and cur is None:
            cur = {"index": m.group(1), "type": m.group(2), "id": "", "lines": [line]}
            continue
        if cur is not None:
            cur["lines"].append(line)
            s = line.strip()
            if s.startswith("id "):
                cur["id"] = s[3:].strip()
            if s == "end":
                nodes.append(cur)
                cur = None
            continue
        (rest if nodes else header).append(line)
    return header, nodes, rest


def trim_patch(patch: str, node: Optional[str]) -> str:
    """The target node, the nodes wired straight to it, and the lines joining them.

    With no node, or a node not in the patch, the whole patch is the context.
    """
    if not node:
        return patch
    header, nodes, rest = _blocks(patch)
    names = {}
    for n in nodes:
        for key in (n["index"], n["id"], n["type"]):
            if key:
                names.setdefault(key, set()).add(n["index"])
    want = names.get(str(node))
    if not want or len(want) != 1:
        return patch
    target = next(iter(want))
    tags = {n["index"]: {n["index"], n["id"]} - {""} for n in nodes}

    def refs(line: str) -> set:
        words = {w.split(":")[0] for w in line.split()[1:]}
        return {i for i, t in tags.items() if t & words}

    keep = {target}
    for line in rest:
        r = refs(line)
        if target in r:
            keep |= r
    kept_rest = [ln for ln in rest if refs(ln) and refs(ln) <= keep]
    body = [ln for n in nodes if n["index"] in keep for ln in n["lines"]]
    return "\n".join(header + body + kept_rest) + "\n"


def card_prompt(card: Dict[str, Any]) -> Tuple[str, Optional[Dict[str, Any]], Optional[str]]:
    """(user prompt, context, start patch) in the shapes the adapters were trained on."""
    kind = card["kind"]
    target = card.get("target") or {}
    intent = card["intent"].strip()
    cons = [c.strip() for c in card.get("constraints") or [] if c.strip()]
    if cons:
        intent += " Constraints: " + "; ".join(cons) + "."
    if kind == "propose":
        full = str(target["patch"])
        shown = trim_patch(full, target.get("node"))
        return intent, {"start_patch": shown}, full
    code = str(target.get("code") or "").strip()
    if kind in CODE_CARD_KINDS and code:
        prompt = (f"Modify the following `{kind}` code according to this instruction: {intent}\n\n"
                  f"Current code:\n```\n{code}\n```\n\nReturn the complete updated `{kind}` code.")
        return prompt, None, None
    return intent, None, None


def loop_checks(kind: str, accept: Dict[str, Any]) -> Tuple[Optional[Dict[str, Any]], bool, bool]:
    """Generic checks for the kind, plus the card's own: (predicates, want_render, want_audio)."""
    preds: Dict[str, Any] = {}
    if kind in SOUND_KINDS:
        preds["audible"] = True
    elif kind in PICTURE_KINDS:
        preds.update({"non_black": True, "has_detail": True})
    preds.update(accept or {})
    audio_keys = ("audible", "min_onsets", "max_onsets", "rms_range", "bpm_range", "loudest_band_range")
    want_audio = kind in SOUND_KINDS or any(k in preds for k in audio_keys)
    image_keys = ("non_black", "has_detail", "motion_changes", "hue_range", "brighter_side", "center_brighter",
                  "coverage_range", "min_saturation", "max_saturation", "max_coloured_fraction")
    want_render = kind not in SOUND_KINDS and any(k in preds for k in image_keys)
    return (preds or None), want_render, want_audio


# ---- running a card ----------------------------------------------------------------------------

def run_card(card: Any, engine: Any = None, bin_path: Optional[str] = None) -> Dict[str, Any]:
    """Run one card on `engine` (a FieldCoderEngine; made here when None) with the executor policy
    measured as FC-Exec-fast: routed adapter, one sample, at most one repair, fast check, time budget."""
    t0 = time.perf_counter()
    ms = lambda: (time.perf_counter() - t0) * 1000.0  # noqa: E731
    problems = validate_card(card)
    if problems:
        return handback("E_CARD", "; ".join(problems), ms=ms())

    kind = card["kind"]
    try:
        from engine import make_engine, resolve_best_adapter, DEFAULT_CODER_MODEL  # noqa: PLC0415
        if engine is None:
            engine = make_engine(model_id=DEFAULT_CODER_MODEL)
        if not getattr(engine, "mock", False):
            engine.ensure_ready()
    except Exception as exc:  # MLX missing and no pack, model files missing, the server would not start
        return handback("E_UNAVAILABLE", f"no local model here: {exc}", ms=ms())
    # A pack running on the CPU (Windows, Linux) sets a longer default in runtime.json than Metal or MLX.
    budget = float(card.get("budget_ms", getattr(engine, "default_budget_ms", DEFAULT_BUDGET_MS)))

    prompt, context, start_patch = card_prompt(card)
    preds, want_render, want_audio = loop_checks(kind, card.get("accept") or {})
    prompt_override = None
    if not getattr(engine, "mock", False):
        adapter, prompt_override = resolve_best_adapter(kind, prompt=prompt, model_id=engine.model_id)
        if adapter != engine.adapter_path:
            try:
                engine.switch_model(model_id=engine.model_id, adapter_path=adapter)
            except Exception as exc:  # model or adapter files missing
                return handback("E_UNAVAILABLE", f"could not load the local model: {exc}", ms=ms())

    res = engine.generate_verified(
        domain=kind,
        user_prompt=prompt,
        context=context,
        max_tokens=512,
        max_repairs=1,
        verify=True,
        want_render=want_render,
        want_audio=want_audio,
        predicates=preds,
        start_patch=start_patch,
        prompt_domain_override=prompt_override,
        bin_path=bin_path,
        schema_project=True,
        budget_ms=budget,
        fast_check=True,
    )
    errors = list(res.errors or [])
    if res.ok:
        out: Dict[str, Any] = {"ok": True, "kind": kind, "output": res.output,
                               "checks": sorted((preds or {}).keys()) or ["compile"],
                               "repairs": res.repairs, "ms": round(ms(), 1),
                               "model": res.model, "adapter": res.adapter}
        if kind == "propose" and start_patch:
            try:
                import oracles  # noqa: PLC0415
                out["patch"] = oracles.apply_propose_calls(start_patch, res.output)
            except Exception:
                pass
        return out
    if not res.compiled:
        return handback("E_COMPILE", "what it wrote did not compile or validate", res.output, errors, ms())
    if getattr(res, "budget_hit", False):
        return handback("E_BUDGET", f"no passing edit within {int(budget)} ms", res.output, errors, ms())
    return handback("E_ACCEPT", "it compiled but failed the card's checks", res.output, errors, ms())


def exit_code(result: Dict[str, Any]) -> int:
    """0 edit passed, 2 bad card, 4 handed back (any other reason)."""
    if result.get("ok"):
        return 0
    return 2 if result.get("handback") == "E_CARD" else 4


def load_card(text: str) -> Any:
    try:
        return json.loads(text)
    except json.JSONDecodeError as exc:
        return {"__bad_json__": str(exc)}
