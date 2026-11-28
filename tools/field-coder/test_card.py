"""Task-card contract tests (plan Block 3.1-3.2). No model and no Infinite binary: a fake engine."""
from __future__ import annotations

import sys
from pathlib import Path
from types import SimpleNamespace

sys.path.insert(0, str(Path(__file__).resolve().parent))
import card as c  # noqa: E402

PATCH = """infinite-patch 1
node 1 Source Shape
  id shape
  f sizeX 0.4
end
node 2 Effects Bloom
  id glow
end
node 3 Source Noise
  id noise
end
node 4 Utility Output
  id out
end
cable glow 0 shape
cable out 0 glow
"""


class FakeEngine:
    mock = True
    model_id = "fake"
    adapter_path = None

    def __init__(self, **res):
        self.res = dict(ok=False, compiled=False, budget_hit=False, output="x", errors=[], repairs=0,
                        model="fake", adapter=None)
        self.res.update(res)
        self.calls = []

    def generate_verified(self, **kw):
        self.calls.append(kw)
        return SimpleNamespace(**self.res)


def test_validate():
    assert c.validate_card({"kind": "field-pixel", "intent": "a red disc"}) == []
    assert c.validate_card([]) == ["a card is a JSON object"]
    assert any("kind" in p for p in c.validate_card({"kind": "python", "intent": "x"}))
    assert any("intent" in p for p in c.validate_card({"kind": "field-pixel"}))
    assert any("target.patch" in p for p in c.validate_card({"kind": "propose", "intent": "x"}))
    assert any("unknown keys" in p for p in c.validate_card({"kind": "field-pixel", "intent": "x", "prompt": "y"}))
    assert any("budget_ms" in p for p in c.validate_card({"kind": "field-pixel", "intent": "x", "budget_ms": 10}))
    assert any("hue_rnage" in p for p in c.validate_card({"kind": "field-pixel", "intent": "x", "accept": {"hue_rnage": [1, 2]}}))
    assert any("not JSON" in p for p in c.validate_card(c.load_card("{nope")))


def test_trim_keeps_target_and_neighbours():
    t = c.trim_patch(PATCH, "glow")
    assert "id shape" in t and "id glow" in t and "id out" in t
    assert "id noise" not in t
    assert "cable glow 0 shape" in t and "cable out 0 glow" in t
    assert c.trim_patch(PATCH, "noise").count("node ") == 1
    assert c.trim_patch(PATCH, "missing") == PATCH
    assert c.trim_patch(PATCH, None) == PATCH


def test_prompts():
    p, ctx, start = c.card_prompt({"kind": "propose", "intent": "brighter glow",
                                   "target": {"patch": PATCH, "node": "noise"}})
    assert start == PATCH and "id noise" in ctx["start_patch"] and "id glow" not in ctx["start_patch"]
    p, ctx, start = c.card_prompt({"kind": "field-pixel", "intent": "bluer", "constraints": ["keep speed"],
                                   "target": {"code": "col = vec3(1)"}})
    assert "Current code" in p and "col = vec3(1)" in p and "keep speed" in p and ctx is None
    p, _, _ = c.card_prompt({"kind": "field-pixel", "intent": "a red disc"})
    assert p == "a red disc"


def test_loop_checks_merge_accept():
    preds, render, audio = c.loop_checks("field-pixel", {"hue_range": [200, 250]})
    assert preds == {"non_black": True, "has_detail": True, "hue_range": [200, 250]} and render and not audio
    preds, render, audio = c.loop_checks("field-synth", {"min_onsets": 4})
    assert preds["audible"] and audio and not render
    preds, render, audio = c.loop_checks("propose", {})
    assert preds is None and not render and not audio


def test_handbacks():
    card = {"kind": "field-pixel", "intent": "a red disc", "budget_ms": 3000}
    ok = c.run_card(card, FakeEngine(ok=True, compiled=True, output="col = vec3(1,0,0)"))
    assert ok["ok"] and ok["output"] == "col = vec3(1,0,0)" and c.exit_code(ok) == 0
    eng = FakeEngine(compiled=True)
    r = c.run_card(card, eng)
    assert r["handback"] == "E_ACCEPT" and c.exit_code(r) == 4
    assert eng.calls[0]["budget_ms"] == 3000 and eng.calls[0]["fast_check"] and eng.calls[0]["max_repairs"] == 1
    assert c.run_card(card, FakeEngine())["handback"] == "E_COMPILE"
    assert c.run_card(card, FakeEngine(compiled=True, budget_hit=True))["handback"] == "E_BUDGET"
    assert c.run_card(card, FakeEngine(budget_hit=True))["handback"] == "E_COMPILE"  # the more useful reason
    bad = c.run_card({"kind": "field-pixel"}, FakeEngine())
    assert bad["handback"] == "E_CARD" and c.exit_code(bad) == 2


def test_never_returns_a_failed_edit():
    for res in ({}, {"compiled": True}, {"compiled": True, "budget_hit": True}):
        r = c.run_card({"kind": "field-pixel", "intent": "x"}, FakeEngine(**res))
        assert not r["ok"] and "output" not in r and r["last_output"] == "x"


if __name__ == "__main__":
    n = 0
    for name, fn in list(globals().items()):
        if name.startswith("test_"):
            fn(); n += 1
    print(f"{n} card tests passed")
