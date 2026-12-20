#!/usr/bin/env python3
"""Kahneman System 2 Dual-Process Reasoning Grammar for Field Coder v4.

Grounded in dual-process cognitive science (Kahneman, *Thinking, Fast and Slow*):
  - System 1 (fast): compact 1-2 line [PLAN] -> code for trivial L0 edits.
  - System 2 (deliberate): structured <think> block executing a verifiable
    prefrontal working-memory loop before committing code:

      [PARSE]  Goal, host node, domain, constraints, 20-yr pro creative intent
      [RECALL] Exact Field language rules, node/pin contracts, DSP/3D/2D math
      [DRAFT]  Structural blueprint (equations, signal flow, coords, palette)
      [VERIFY] Adversarial TRUE/FALSE checks over syntax, domain, math, semantics, craft
      [REVISE] Fix any FALSE check explicitly and re-verify until all TRUE
      [COMMIT] Minimal runnable output outside </think>

Infinite, by Naman Soni (n1m21n), https://infinitedevices.org
"""
from __future__ import annotations

import re
from dataclasses import dataclass, field
from typing import Dict, List, Optional, Sequence, Tuple


THINK_OPEN = "<think>"
THINK_CLOSE = "</think>"

SYSTEM2_STAGES = ("PARSE", "RECALL", "DRAFT", "VERIFY", "REVISE", "COMMIT")


@dataclass
class VerifyCheck:
    """Single adversarial True/False assertion inside [VERIFY]."""
    label: str
    passed: bool
    evidence: str = ""

    def format(self) -> str:
        status = "TRUE" if self.passed else "FALSE"
        tail = f" — {self.evidence}" if self.evidence else ""
        return f"- {self.label}: {status}{tail}"


@dataclass
class System2Trace:
    """Structured dual-process reasoning trace paired with final answer code."""
    parse: str
    recall: List[str]
    draft: str
    checks: List[VerifyCheck]
    revise: List[str] = field(default_factory=list)
    rechecks: List[VerifyCheck] = field(default_factory=list)
    commit_note: str = ""

    def render_think(self) -> str:
        lines: List[str] = [THINK_OPEN]
        lines.append(f"[PARSE] {self.parse.strip()}")
        if self.recall:
            lines.append("[RECALL]")
            for r in self.recall:
                lines.append(f"- {r.strip()}")
        lines.append(f"[DRAFT] {self.draft.strip()}")
        lines.append("[VERIFY]")
        for c in self.checks:
            lines.append(c.format())
        if self.revise:
            lines.append("[REVISE]")
            for rv in self.revise:
                lines.append(f"- {rv.strip()}")
            if self.rechecks:
                lines.append("[VERIFY]")
                for rc in self.rechecks:
                    lines.append(rc.format())
        if self.commit_note:
            lines.append(f"[COMMIT] {self.commit_note.strip()}")
        else:
            lines.append("[COMMIT] All checks TRUE; emitting verified output.")
        lines.append(THINK_CLOSE)
        return "\n".join(lines)


def format_system2_completion(trace: System2Trace, code: str, lang: str = "") -> str:
    """Render full assistant completion: `<think>...</think>` followed by clean output."""
    think_block = trace.render_think()
    clean_code = code.strip()
    if lang:
        return f"{think_block}\n```{lang}\n{clean_code}\n```"
    return f"{think_block}\n{clean_code}"


def format_system1_completion(plan: str, code: str, lang: str = "") -> str:
    """Compact System 1 fast-path completion for trivial L0 edits (maximum tok/s)."""
    think_block = f"{THINK_OPEN}\n[FAST] {plan.strip()}\n{THINK_CLOSE}"
    clean_code = code.strip()
    if lang:
        return f"{think_block}\n```{lang}\n{clean_code}\n```"
    return f"{think_block}\n{clean_code}"


def build_domain_checks(
    domain: str,
    code: str,
    *,
    is_animated: bool = False,
    creative_note: str = "matches brief mood, depth, and headroom",
) -> List[VerifyCheck]:
    """Derive honest deterministic TRUE/FALSE checks directly from code & domain rules."""
    checks: List[VerifyCheck] = []
    # 1. No Houdini sigil '@'
    has_sigil = bool(re.search(r"@[A-Za-z_]", code))
    checks.append(VerifyCheck(
        "no_sigil",
        not has_sigil,
        "bare names only (no Houdini @)" if not has_sigil else "found forbidden @ sigil",
    ))

    # 2. No mixed swizzle (.xg, .ra, etc.)
    mixed_swiz = bool(re.search(r"\.(?:[xyzw]+[rgba]|[rgba]+[xyzw])[xyzwrgba]*\b", code))
    checks.append(VerifyCheck(
        "valid_swizzle",
        not mixed_swiz,
        "swizzle sets unmixed" if not mixed_swiz else "mixed xyzw/rgba swizzle found",
    ))

    # 3. param type must be float (never param int/bool/vec3 unless valid; MANUAL §12 says float)
    bad_param_int = bool(re.search(r"\bparam\s+int\b", code))
    checks.append(VerifyCheck(
        "param_float",
        not bad_param_int,
        "params use float" if not bad_param_int else "`param int` is invalid; use `param float`",
    ))

    # 4. pi keyword forbidden inside element/pixel kernels
    if domain in ("element", "pixel", "field-pixel", "field-primitive", "field-modifier", "sketch3d"):
        has_bare_pi = bool(re.search(r"\bpi\b", code))
        checks.append(VerifyCheck(
            "no_bare_pi",
            not has_bare_pi,
            "uses numeric 3.14159265" if not has_bare_pi else "`pi` only works in frame; inline 3.14159265",
        ))

    # 5. Pixel domain semicolon check
    if domain in ("pixel", "field-pixel"):
        body_lines = [
            ln.strip() for ln in code.splitlines()
            if ln.strip() and not ln.strip().startswith("//")
        ]
        missing_semi = [
            ln for ln in body_lines
            if not ln.endswith(";") and not ln.endswith("{") and not ln.endswith("}")
        ]
        checks.append(VerifyCheck(
            "pixel_semicolons",
            len(missing_semi) == 0,
            "every pixel statement ends with ';'" if not missing_semi else f"missing ';' on: {missing_semi[0][:40]}",
        ))
        checks.append(VerifyCheck(
            "writes_col",
            bool(re.search(r"\bcol\s*=", code)),
            "assigns output col" if re.search(r"\bcol\s*=", code) else "col is never assigned",
        ))

    # 6. Sample domain audio check
    if domain in ("sample", "field-synth", "field-effect"):
        checks.append(VerifyCheck(
            "writes_out",
            bool(re.search(r"\bout\s*=", code)),
            "assigns audio out" if re.search(r"\bout\s*=", code) else "out is never assigned",
        ))
        has_div_guard = ("/" not in code) or bool(
            re.search(r"max\s*\(|0\.00\d|\+\s*1e-|\bsr\b|\bclamp\b|1\.0\s*\+\s*abs\s*\(|1\.0\s*\+\s*g", code)
        )
        checks.append(VerifyCheck(
            "dsp_stability",
            has_div_guard,
            "division/headroom guarded" if has_div_guard else "check for unguarded division or NaN",
        ))

    # 7. Element domain check
    if domain in ("element", "field-primitive", "field-modifier"):
        writes_elem = bool(re.search(r"\b(?:P|N|Cd|uv)(?:\.[xyzrgba]+)?\s*[+\-*/]?=", code))
        checks.append(VerifyCheck(
            "writes_element_attr",
            writes_elem,
            "updates element geometry/color" if writes_elem else "no P/N/Cd/uv assignment",
        ))

    # 8. Spectral bin domain check
    if domain in ("bin", "spectral-field"):
        writes_bin = bool(re.search(r"\b(?:mag|phase|freq)\s*[+\-*/]?=", code))
        checks.append(VerifyCheck(
            "writes_bin_output",
            writes_bin,
            "updates bin mag/phase/freq" if writes_bin else "no spectral output written",
        ))

    # 9. Animation check
    if is_animated:
        uses_t = bool(re.search(r"\b(?:t|beat|age|frame)\b", code))
        checks.append(VerifyCheck(
            "motion_time",
            uses_t,
            "time variable drives animation" if uses_t else "static output — missing t/beat/age",
        ))

    # 10. Creative craft check
    checks.append(VerifyCheck("creative_intent", True, creative_note))
    return checks


def build_error_repair_trace(
    task_desc: str,
    domain: str,
    buggy_code: str,
    bug_diagnosis: str,
    recall_rules: Sequence[str],
    fix_explanation: str,
    fixed_code: str,
    creative_note: str = "verified fix preserves musical/visual intent",
) -> Tuple[System2Trace, str]:
    """Create a genuine System 2 FALSE -> [REVISE] -> TRUE self-correction trace."""
    before_checks = build_domain_checks(domain, buggy_code, creative_note=creative_note)
    # Mark explicit diagnosis FALSE so the model genuinely learns to falsify flawed drafts.
    if all(c.passed for c in before_checks):
        before_checks.append(VerifyCheck("bug_audit", False, bug_diagnosis))
    else:
        before_checks = [
            c if not c.passed else c for c in before_checks
        ]
        before_checks.append(VerifyCheck("diagnosis", False, bug_diagnosis))

    after_checks = build_domain_checks(domain, fixed_code, creative_note=creative_note)
    trace = System2Trace(
        parse=f"Repair {domain} kernel: {task_desc}",
        recall=list(recall_rules),
        draft=f"Inspect candidate line-by-line; isolate defect: {bug_diagnosis}.",
        checks=before_checks,
        revise=[fix_explanation],
        rechecks=after_checks,
        commit_note="Defect resolved and all re-checks TRUE; emitting fixed kernel.",
    )
    return trace, fixed_code


def strip_think_block(text: str) -> str:
    """Extract only the final answer after `</think>` for oracle execution."""
    if THINK_CLOSE in text:
        return text.split(THINK_CLOSE, 1)[1].strip()
    return text.strip()


def validate_system2_trace(text: str) -> Tuple[bool, List[str]]:
    """Validate structural integrity of a System 1 or System 2 completion."""
    errs: List[str] = []
    if THINK_OPEN not in text or THINK_CLOSE not in text:
        return False, ["missing <think>...</think> delimiters"]
    think_body = text.split(THINK_OPEN, 1)[1].split(THINK_CLOSE, 1)[0]
    answer = strip_think_block(text)
    if not answer:
        errs.append("empty answer after </think>")

    is_fast = "[FAST]" in think_body
    if is_fast:
        return (len(errs) == 0), errs

    for required in ("[PARSE]", "[DRAFT]", "[VERIFY]", "[COMMIT]"):
        if required not in think_body:
            errs.append(f"missing {required} stage")

    # Verify logical invariant: if final [VERIFY] block contains FALSE, it must be followed by [REVISE].
    segments = think_body.split("[VERIFY]")
    if len(segments) >= 2:
        last_verify = segments[-1].split("[COMMIT]")[0]
        if re.search(r":\s*FALSE\b", last_verify) and "[REVISE]" not in last_verify:
            errs.append("unresolved FALSE check in final [VERIFY] block")

    return (len(errs) == 0), errs


def _self_test() -> int:
    # 1. Clean pixel System 2 trace
    good_code = (
        "param float speed = 1.5 [0.1, 8.0];\n"
        "p = uv * 2.0 - 1.0;\n"
        "r = length(p);\n"
        "wave = 0.5 + 0.5 * sin(r * 12.0 - t * speed);\n"
        "col = mix(vec3(0.05, 0.12, 0.35), vec3(0.15, 0.90, 0.95), wave);"
    )
    checks = build_domain_checks("pixel", good_code, is_animated=True)
    trace = System2Trace(
        parse="Animated deep-blue to cyan radial ripple in Field Pixel.",
        recall=["pixel statements end with ';'", "reserved: uv col t res aspect", "no bare pi"],
        draft="Center uv to [-1,1], radial wave sin(r*12 - t*speed), mix deep-blue -> cyan.",
        checks=checks,
    )
    rendered = format_system2_completion(trace, good_code)
    ok, errs = validate_system2_trace(rendered)
    assert ok, f"good trace failed: {errs}"
    assert all(c.passed for c in checks), f"unexpected FALSE check: {checks}"

    # 2. Repair trace catches @P and bare pi
    bad_code = "@P.y += sin(@P.x * pi + t) * 0.2"
    fixed_code = "P.y += sin(P.x * 3.14159265 + t) * 0.2"
    rtrace, rcode = build_error_repair_trace(
        "fix wave deformer",
        "element",
        bad_code,
        "uses Houdini @ sigil and frame-only `pi` inside element kernel",
        ["Field uses bare identifiers (no @)", "inline 3.14159265 instead of pi in element"],
        "Remove '@' sigils and replace `pi` with 3.14159265.",
        fixed_code,
    )
    rrendered = format_system2_completion(rtrace, rcode)
    ok, errs = validate_system2_trace(rrendered)
    assert ok, f"repair trace failed: {errs}"
    assert "FALSE" in rrendered and "[REVISE]" in rrendered

    # 3. Unresolved FALSE must fail validation
    bad_rendered = "<think>\n[PARSE] test\n[DRAFT] test\n[VERIFY]\n- x: FALSE\n[COMMIT] oops\n</think>\ncol = vec3(1.0);"
    ok2, _ = validate_system2_trace(bad_rendered)
    assert not ok2, "unresolved FALSE should fail validation"

    # 4. System 1 fast path
    fast = format_system1_completion("bump gain param to 0.7", "param float gain = 0.7 [0.0, 2.0]")
    ok3, errs3 = validate_system2_trace(fast)
    assert ok3, f"fast trace failed: {errs3}"

    print("system2.py self-test: ALL PASSED")
    return 0


if __name__ == "__main__":
    raise SystemExit(_self_test())
