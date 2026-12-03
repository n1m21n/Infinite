#!/usr/bin/env python3
"""Deterministic grammar, node-schema registry, and repair-hint guards for Field Coder.

Loads Infinite's exported node registry (`build/field-coder/describe.json`) when
present and provides fast static validators for Field code, `.inf` patches, and
`propose` JSON edits plus compiler-aware repair enrichment.

Infinite, by Naman Soni (n1m21n), https://infinitedevices.org
"""
from __future__ import annotations

import difflib
import json
import os
import re
from pathlib import Path
from typing import Any, Dict, List, Optional, Tuple

TOOL_DIR = Path(__file__).resolve().parent
REPO_ROOT = TOOL_DIR.parent.parent
def _describe_json() -> Path:
    """Node registry dump: next to an installed pack (one per Infinite build), else the dev build folder."""
    if os.environ.get("FIELD_CODER_DESCRIBE"):
        return Path(os.environ["FIELD_CODER_DESCRIBE"])
    home = os.environ.get("FIELD_CODER_HOME")
    if home:
        b = os.environ.get("INFINITE_BIN", "")
        tag = int(os.path.getmtime(b)) if b and os.path.exists(b) else 0
        return Path(home) / f"describe-{tag}.json"
    return REPO_ROOT / "build" / "field-coder" / "describe.json"


DESCRIBE_JSON = _describe_json()

_REGISTRY_CACHE: Optional[Dict[str, Any]] = None

VALID_PROPOSE_METHODS = {
    "add",
    "remove",
    "connect",
    "disconnect",
    "set",
    "mod",
    "expr",
    "bypass",
    "create_node",
}


def load_describe_registry(describe_path: Optional[Path] = None) -> Dict[str, Any]:
    """Load Infinite node types, categories, params, and ports from describe.json."""
    global _REGISTRY_CACHE
    if describe_path is None and _REGISTRY_CACHE is not None:
        return _REGISTRY_CACHE

    path = describe_path or DESCRIBE_JSON
    reg: Dict[str, Any] = {
        "full_types": {},      # "Category Type" -> metadata
        "short_types": {},     # "Type" -> metadata
        "categories": set(),
    }
    if path.exists():
        try:
            raw = json.loads(path.read_text(encoding="utf-8"))
            for item in raw.get("types", []):
                cat = str(item.get("category", "")).strip()
                typ = str(item.get("type", "")).strip()
                if not typ:
                    continue
                meta = {
                    "category": cat,
                    "type": typ,
                    "full": f"{cat} {typ}".strip(),
                    "params": [str(p.get("key", "")) for p in item.get("params", []) if p.get("key")],
                    "inputs": {str(i.get("slot", "")): str(i.get("kind", "image")) for i in item.get("inputs", [])},
                    "outputs": [str(o.get("kind", "image")) for o in item.get("outputs", [])],
                }
                full = meta["full"]
                reg["full_types"][full] = meta
                reg["short_types"][typ] = meta
                reg.setdefault("short_lower", {})[typ.lower()] = meta
                if cat:
                    reg["categories"].add(cat)
        except Exception:
            pass

    if describe_path is None:
        _REGISTRY_CACHE = reg
    return reg


def _strip_comments_and_strings(text: str) -> str:
    """Strip C/JS-style comments and quoted string literals before bracket checks."""
    text = re.sub(r"//[^\n]*", "", text)
    text = re.sub(r"/\*.*?\*/", "", text, flags=re.DOTALL)
    text = re.sub(r'"(?:\\.|[^"\\])*"', '""', text)
    text = re.sub(r"'(?:\\.|[^'\\])*'", "''", text)
    return text


def _check_balanced_delimiters(code: str) -> List[Dict[str, str]]:
    cleaned = _strip_comments_and_strings(code)
    pairs = {"(": ")", "{": "}", "[": "]"}
    closing = {")": "(", "}": "{", "]": "["}
    stack: List[str] = []
    for ch in cleaned:
        if ch in pairs:
            stack.append(ch)
        elif ch in closing:
            if not stack or stack[-1] != closing[ch]:
                return [{
                    "code": "E_GRAMMAR_DELIM",
                    "message": f"Unmatched closing '{ch}' delimiter.",
                    "hint": "Balance all parentheses (), braces {}, and brackets [].",
                }]
            stack.pop()
    if stack:
        return [{
            "code": "E_GRAMMAR_DELIM",
            "message": f"Unclosed opening '{stack[-1]}' delimiter.",
            "hint": "Close every open (, {, and [.",
        }]
    return []


def lint_field_code(code: str, kind: str) -> List[Dict[str, str]]:
    """Static pre-flight syntax & Infinite DSL rules check for all 11 code kinds."""
    errors: List[Dict[str, str]] = []
    text = (code or "").strip()
    if not text:
        return [{"code": "E_GRAMMAR_EMPTY", "message": "Generated code is empty.", "hint": f"Output valid {kind} code."}]

    errors.extend(_check_balanced_delimiters(text))

    # Reject Houdini VEX @ sigils
    sigil_match = re.search(r"(?<![A-Za-z0-9_])@(P|Cd|N|uv|in|out|freq|gate|t)\b", text)
    if sigil_match and kind != "shadertoy":
        bare = sigil_match.group(1)
        errors.append({
            "code": "E_GRAMMAR_HOUDINI_SIGIL",
            "message": f"Invalid Houdini '@' sigil '{sigil_match.group(0)}'.",
            "hint": f"Infinite uses bare variable names ONLY: replace '{sigil_match.group(0)}' with '{bare}'.",
        })

    if kind.startswith("field-") and kind != "field-notes":
        if re.search(r"\bgl_FragColor\b|\buniform\s+float\b|\bvoid\s+main\s*\(", text):
            errors.append({
                "code": "E_GRAMMAR_GLSL_LEAK",
                "message": "Found raw GLSL boilerplate (gl_FragColor / uniform / void main) inside a Field kernel.",
                "hint": "Write a bare Field kernel body without void main() or gl_FragColor.",
            })
        if re.search(r"\bTAU\b", text) and not re.search(r"\b(?:float|attrib\s+float)\s+TAU\b", text):
            errors.append({
                "code": "E_GRAMMAR_FIELD_TAU",
                "message": "`TAU` is not a built-in constant in Field kernels.",
                "hint": "Replace `TAU` with `6.2831853`.",
            })

    if kind == "field-pixel":
        if not re.search(r"\bcol(?:\.[rgbxyz]+)?\s*[+\-*/]?=", text):
            errors.append({
                "code": "E_GRAMMAR_MISSING_COL",
                "message": "Field Pixel kernel does not assign output `col`.",
                "hint": "Assign `col = vec3(...)` using `uv` (and `p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5)`).",
            })
        if re.search(r"\batan\s*\(", text):
            errors.append({
                "code": "E_GRAMMAR_ATAN",
                "message": "Field Pixel uses `atan2(y, x)` rather than `atan(...)`.",
                "hint": "Replace `atan(...)` with `atan2(y, x)`.",
            })
        if re.search(r"\bu?hsl\s*\(", text):
            errors.append({
                "code": "E_GRAMMAR_HSL",
                "message": "Field Pixel does not support `hsl()`/`uhsl()`.",
                "hint": "Replace `hsl`/`uhsl` with a GLSL cosine palette: `0.5 + 0.5 * cos(6.28318 * (phase + vec3(0.0, 0.33, 0.67)))`.",
            })
        if re.search(r"param\s+float\s+\w+\s*=\s*[^\[\n]+\[\s*[^-\d.\s]", text):
            errors.append({
                "code": "E_GRAMMAR_PARAM_BOUNDS",
                "message": "Field `param float` range bounds `[min, max]` must be literal numbers.",
                "hint": "Use literal numeric bounds like `param float speed = 1.0 [0.0, 5.0]`.",
            })
    elif kind in ("field-synth", "field-effect"):
        if not re.search(r"\bout\s*[+\-*/]?=", text):
            errors.append({
                "code": "E_GRAMMAR_MISSING_OUT",
                "message": f"{kind} kernel does not assign `out`.",
                "hint": "Assign `out = ...` at the end of the sample kernel.",
            })
        res_decl = re.search(r"^\s*(?:param|state)\s+float\s+(in|out|sr|n|freq|gate|t|dt|frame)\b", text, re.MULTILINE)
        if res_decl:
            rname = res_decl.group(1)
            errors.append({
                "code": "E_GRAMMAR_RESERVED_NAME",
                "message": f"Reserved built-in `{rname}` cannot be declared as param/state.",
                "hint": f"Remove `param`/`state` declaration of `{rname}` or rename it (e.g. `base_{rname}`).",
            })
    elif kind == "field-primitive":
        if not re.search(r"\bP(?:\.[xyz]+)?\s*[+\-*/]?=", text):
            errors.append({
                "code": "E_GRAMMAR_MISSING_P",
                "message": "Field Primitive kernel does not assign vertex position `P`.",
                "hint": "Assign `P = vec3(...)` and `N = normalize(...)`.",
            })
    elif kind == "formula":
        if re.search(r"\bcol\b", text) and not re.search(r"\bvec3\s+col\b", text):
            errors.append({
                "code": "E_GRAMMAR_FORMULA_COL",
                "message": "Formula GLSL references `col` without declaring `vec3 col`.",
                "hint": "Declare `vec3 col = ...;` and end with `return vec4(col, 1.0);`.",
            })
        if "return " not in text:
            errors.append({
                "code": "E_GRAMMAR_FORMULA_RETURN",
                "message": "Formula GLSL body must return `vec4(col, 1.0)`.",
                "hint": "End the GLSL body with `return vec4(col, 1.0);`.",
            })
    elif kind in ("sketch", "sketch3d"):
        if re.search(r"\bTHREE\.", text):
            errors.append({
                "code": "E_GRAMMAR_THREEJS",
                "message": "Invalid Three.js reference inside QuickJS Sketch.",
                "hint": "Use built-in Infinite Sketch/Sketch3D helpers inside `function draw(t) { ... }`.",
            })
        if not re.search(r"\bfunction\s+draw\s*\(", text):
            errors.append({
                "code": "E_GRAMMAR_MISSING_DRAW",
                "message": f"{kind} must define `function draw(t) {{ ... }}`.",
                "hint": "Define `function draw(t) { ... }`.",
            })
        if re.search(r"\bparam\s*\([^,]+,\s*def\b", text):
            errors.append({
                "code": "E_GRAMMAR_SKETCH_DEF",
                "message": "Placeholder `def` used in `param(...)` instead of a numeric default.",
                "hint": "Pass numeric literals: `param(\"speed\", 1.0, 0.1, 5.0);`.",
            })
        if kind == "sketch" and re.search(r"\bsquare\s*\(", text):
            errors.append({
                "code": "E_GRAMMAR_SKETCH_SQUARE",
                "message": "`square(...)` is not defined in Infinite Sketch.",
                "hint": "Use `rect(x, y, size, size)` instead of `square(...)`.",
            })
        if kind == "sketch" and re.search(r"\bangleMode\s*\(", text):
            errors.append({
                "code": "E_GRAMMAR_SKETCH_ANGLEMODE",
                "message": "`angleMode(...)` is not defined in Infinite Sketch.",
                "hint": "Remove `angleMode(...)`; Infinite Sketch always uses radians.",
            })
        if kind == "sketch3d":
            leak = re.search(r"\b(vec[234]\s*\(|mix\s*\(|param\s+float|state\s+float)\b", text)
            if leak:
                errors.append({
                    "code": "E_GRAMMAR_SKETCH3D_FIELD_LEAK",
                    "message": f"Field/GLSL syntax `{leak.group(0)}` used inside QuickJS Sketch 3D.",
                    "hint": "Sketch 3D is JavaScript: use `param(\"k\", 1, 0, 5); function draw(t) { push(); translate(x,y,z); rotateY(t); fill(r,g,b); box/sphere/torus/cylinder/cone/plane/tube(...); pop(); }` and `lerp(a,b,f)` / `Math.sin`.",
                })
            if re.search(r"(?<![.\w])(?:P\.(?:x|y|z)|P\s*=)", text):
                errors.append({
                    "code": "E_GRAMMAR_SKETCH3D_P_LEAK",
                    "message": "Field variable `P` is not defined in QuickJS Sketch 3D.",
                    "hint": "Build 3D scenes with `push(); translate(x,y,z); rotateY(a); fill(r,g,b); sphere/box/torus/cylinder/tube(...); pop();` inside `function draw(t)`.",
                })

    return errors


def _suggest_node_types(spec: str, reg: Dict[str, Any], n: int = 3) -> List[str]:
    candidates = list(reg.get("full_types", {}).keys()) + list(reg.get("short_types", {}).keys())
    if not candidates:
        return []
    return difflib.get_close_matches(spec, candidates, n=n, cutoff=0.35)


def lint_inf_patch(patch_text: str, describe_path: Optional[Path] = None) -> List[Dict[str, str]]:
    """Static validator for `.inf` patches against `describe.json` node registry."""
    errors: List[Dict[str, str]] = []
    text = (patch_text or "").strip()
    if not text:
        return [{"code": "E_INF_EMPTY", "message": "Empty .inf patch.", "hint": "Start with `infinite-patch 1`."}]

    lines = [ln.strip() for ln in text.splitlines() if ln.strip() and not ln.strip().startswith("#")]
    if not lines or not lines[0].startswith("infinite-patch"):
        errors.append({
            "code": "E_INF_HEADER",
            "message": f"First line must be `infinite-patch 1`, got {lines[0]!r}." if lines else "Missing header.",
            "hint": "Start the file with `infinite-patch 1`.",
        })

    reg = load_describe_registry(describe_path)
    full_types = reg.get("full_types", {})
    short_types = reg.get("short_types", {})
    short_lower = reg.get("short_lower", {})

    node_refs: set[str] = set()
    ref_meta: Dict[str, Dict[str, Any]] = {}
    has_output = False
    in_node = False
    current_idx: Optional[str] = None
    current_meta: Optional[Dict[str, Any]] = None

    wire_for_kind = {"image": "cable", "audio": "aud", "note": "note", "notes": "note", "geometry": "geo", "mesh": "geo", "camera": "geo", "light": "geo"}

    for line in lines[1:]:
        if line.startswith("node "):
            in_node = True
            current_meta = None
            parts = line.split(None, 2)
            if len(parts) < 3:
                errors.append({
                    "code": "E_INF_NODE_SYNTAX",
                    "message": f"Malformed node declaration: `{line}`.",
                    "hint": "Use `node <idx> <Category> <Type>` (e.g. `node 1 Source FieldPixel`).",
                })
                continue
            current_idx = parts[1]
            node_refs.add(current_idx)
            type_spec = parts[2].strip()
            if "Output" in type_spec or "Audio Out" in type_spec:
                has_output = True
            if full_types and type_spec not in full_types:
                # Check if wrong category precedes a valid Type name (e.g. "Effects Reverb" -> "AudioEffects Reverb")
                tokens = type_spec.split(None, 1)
                trailing = tokens[1] if len(tokens) == 2 else type_spec
                matched_meta = short_types.get(type_spec) or short_types.get(trailing) or short_lower.get(trailing.lower())
                if matched_meta:
                    current_meta = matched_meta
                    ref_meta[current_idx] = matched_meta
                    errors.append({
                        "code": "E_INF_WRONG_CATEGORY",
                        "message": f"Node spec `{type_spec}` has invalid/missing category.",
                        "hint": f"Use exact canonical node spec `{matched_meta['full']}` (valid params: {', '.join(matched_meta['params'][:8])}).",
                    })
                else:
                    sugg = _suggest_node_types(type_spec, reg)
                    hint = f"Did you mean: {', '.join(sugg)}?" if sugg else "Use `<Category> <Type>` from Infinite node registry."
                    errors.append({
                        "code": "E_INF_UNKNOWN_NODE",
                        "message": f"Unknown Infinite node `{type_spec}`.",
                        "hint": hint,
                    })
            elif type_spec in full_types:
                current_meta = full_types[type_spec]
                ref_meta[current_idx] = current_meta
        elif line == "end":
            in_node = False
            current_idx = None
            current_meta = None
        elif in_node and line.startswith("id "):
            nid = line.split(None, 1)[1].strip()
            node_refs.add(nid)
            if current_meta is not None:
                ref_meta[nid] = current_meta
        elif not in_node:
            parts = line.split()
            if parts and parts[0] in ("cable", "aud", "note", "geo"):
                if len(parts) < 4:
                    errors.append({
                        "code": "E_INF_WIRE_SYNTAX",
                        "message": f"Malformed wire `{line}`.",
                        "hint": "Use destination-first format: `cable|aud|note|geo <dst> <slot> <src>`.",
                    })
                else:
                    wop, dst, slot, src = parts[0], parts[1], parts[2], parts[3]
                    if node_refs and dst not in node_refs:
                        errors.append({
                            "code": "E_INF_MISSING_DST",
                            "message": f"Wire `{line}` references unknown destination node `{dst}`.",
                            "hint": f"Known node IDs: {', '.join(sorted(node_refs))}",
                        })
                    if node_refs and src not in node_refs:
                        errors.append({
                            "code": "E_INF_MISSING_SRC",
                            "message": f"Wire `{line}` references unknown source node `{src}`.",
                            "hint": f"Known node IDs: {', '.join(sorted(node_refs))}",
                        })
                    dst_meta = ref_meta.get(dst)
                    if dst_meta:
                        expected_kind = dst_meta.get("inputs", {}).get(slot)
                        expected_op = wire_for_kind.get(expected_kind or "")
                        if expected_op and wop != expected_op:
                            errors.append({
                                "code": "E_INF_WIRE_KIND",
                                "message": f"Wire `{line}` uses `{wop}` for `{dst_meta['full']}` slot `{slot}` (kind={expected_kind}).",
                                "hint": f"Replace `{wop}` with `{expected_op} {dst} {slot} {src}`.",
                            })

    if not has_output:
        errors.append({
            "code": "E_INF_NO_SINK",
            "message": "Patch has no `Utility Output` or `Utility Audio Out` node.",
            "hint": "Add `Utility Output` (visual) or `Utility Audio Out` (audio) and wire into it.",
        })

    return errors


def lint_propose_json(text: str) -> List[Dict[str, str]]:
    """Static validator for JSON `propose` MCP/editor call arrays."""
    try:
        parsed = json.loads(text)
    except Exception as exc:
        return [{
            "code": "E_JSON",
            "message": f"Invalid JSON: {exc}",
            "hint": "Output ONLY a valid JSON array `[{\"method\": ..., \"params\": {...}}]`.",
        }]
    if not isinstance(parsed, list):
        return [{
            "code": "E_PROPOSE_ARRAY",
            "message": "Propose payload must be a JSON array.",
            "hint": "Wrap calls in `[ ... ]`.",
        }]
    errors: List[Dict[str, str]] = []
    for i, item in enumerate(parsed):
        if not isinstance(item, dict) or "method" not in item:
            errors.append({
                "code": "E_PROPOSE_ITEM",
                "message": f"Item {i} missing `method` field.",
                "hint": "Each item must be `{\"method\": ..., \"params\": {...}}`.",
            })
            continue
        m = str(item.get("method", ""))
        if m not in VALID_PROPOSE_METHODS:
            sugg = difflib.get_close_matches(m, sorted(VALID_PROPOSE_METHODS), n=2)
            errors.append({
                "code": "E_PROPOSE_METHOD",
                "message": f"Unknown propose method `{m}`.",
                "hint": f"Valid methods: {', '.join(sorted(VALID_PROPOSE_METHODS))}" + (f" (close: {', '.join(sugg)})" if sugg else ""),
            })
    return errors


def lint_artifact(output_text: str, domain: str, describe_path: Optional[Path] = None) -> List[Dict[str, str]]:
    """Run deterministic pre-flight grammar checks for any Infinite domain/kind."""
    if domain in ("patch", "inf"):
        return lint_inf_patch(output_text, describe_path=describe_path)
    if domain == "propose":
        return lint_propose_json(output_text)
    return lint_field_code(output_text, domain)


def canonicalize_inf_patch(patch_text: str, describe_path: Optional[Path] = None) -> str:
    """Apply deterministic `describe.json` category, 1-based indexing, ID, & wire-kind fixes to `.inf` patches.

    Fixes hallucinated node categories (e.g. `Effects Reverb` -> `AudioEffects Reverb`),
    common synth aliases (`Source Synth` -> `Synths Oscillator`), 0-indexed node declarations,
    duplicate node IDs, and mismatched wire types (`cable` -> `aud`/`note`/`geo`).
    """
    reg = load_describe_registry(describe_path)
    full_types = reg.get("full_types", {})
    short_types = reg.get("short_types", {})
    short_lower = reg.get("short_lower", {})
    if not full_types:
        return patch_text

    wire_for_kind = {"image": "cable", "audio": "aud", "note": "note", "notes": "note", "geometry": "geo", "mesh": "geo", "camera": "geo", "light": "geo"}
    lines = patch_text.splitlines()
    # Detect 0-based node indices (Infinite requires 1-based node indices)
    has_zero_idx = any(re.match(r"^\s*node\s+0\s+", ln) for ln in lines)

    out_lines: List[str] = []
    ref_meta: Dict[str, Dict[str, Any]] = {}
    seen_ids: Dict[str, int] = {}
    in_node = False
    cur_idx: Optional[str] = None
    cur_meta: Optional[Dict[str, Any]] = None

    for i, raw in enumerate(lines):
        s = raw.strip()
        if s.startswith("node "):
            in_node = True
            cur_meta = None
            parts = s.split(None, 2)
            if len(parts) == 3:
                cur_idx, spec = parts[1], parts[2].strip()
                if has_zero_idx and cur_idx.isdigit():
                    cur_idx = str(int(cur_idx) + 1)
                # Peek ahead at node body to disambiguate `Synth` -> `Field Synth` vs `Oscillator`
                body_lines: List[str] = []
                for j in range(i + 1, len(lines)):
                    bs = lines[j].strip()
                    if bs == "end" or bs.startswith("node "):
                        break
                    body_lines.append(bs)
                has_code = any(b.startswith("s code ") for b in body_lines)

                if spec in full_types:
                    cur_meta = full_types[spec]
                    indent = raw[: len(raw) - len(raw.lstrip())]
                    out_lines.append(f"{indent}node {cur_idx} {spec}")
                else:
                    tokens = spec.split(None, 1)
                    trailing = tokens[1] if len(tokens) == 2 else spec
                    if trailing.lower() in ("synth", "field synth") and not has_code:
                        m = short_types.get("Oscillator")
                    else:
                        m = short_types.get(spec) or short_types.get(trailing) or short_lower.get(trailing.lower())
                        if not m and trailing.lower() == "synth":
                            m = short_types.get("Field Synth") or short_types.get("Oscillator")
                        if not m:
                            # Fuzzy match against full_types / short_types
                            close = difflib.get_close_matches(trailing, list(short_types.keys()), n=1, cutoff=0.72)
                            if close:
                                m = short_types[close[0]]
                    if m:
                        cur_meta = m
                        indent = raw[: len(raw) - len(raw.lstrip())]
                        out_lines.append(f"{indent}node {cur_idx} {m['full']}")
                    else:
                        indent = raw[: len(raw) - len(raw.lstrip())]
                        out_lines.append(f"{indent}node {cur_idx} {spec}")
                if cur_meta:
                    ref_meta[cur_idx] = cur_meta
                continue
        elif s == "end":
            in_node = False
            cur_idx = None
            cur_meta = None
        elif in_node and s.startswith("id "):
            nid = s.split(None, 1)[1].strip().lstrip("= ").strip()
            if not nid or not re.match(r"^[A-Za-z_][A-Za-z0-9_]*$", nid):
                # Drop invalid/numeric id lines; wires can reference the 1-based node index directly
                continue
            if nid in seen_ids:
                seen_ids[nid] += 1
                nid = f"{nid}_{seen_ids[nid]}"
                indent = raw[: len(raw) - len(raw.lstrip())]
                out_lines.append(f"{indent}id {nid}")
                if cur_meta:
                    ref_meta[nid] = cur_meta
                continue
            seen_ids[nid] = 1
            if cur_meta:
                ref_meta[nid] = cur_meta
            if nid != s.split(None, 1)[1].strip():
                indent = raw[: len(raw) - len(raw.lstrip())]
                out_lines.append(f"{indent}id {nid}")
                continue
        elif in_node and cur_meta and s[:2] in ("f ", "i ", "b ", "c ", "s "):
            kv = s.split(None, 2)
            if len(kv) >= 3:
                tag, pkey, pval = kv[0], kv[1], kv[2]
                valid_params = set(cur_meta.get("params", []))
                if pkey == "roomSize" and "size" in valid_params:
                    pkey = "size"
                if valid_params and pkey not in valid_params:
                    continue
                if tag == "i":
                    # Strip stray '= ' prefix if present
                    pval_clean = pval.lstrip("= ").strip()
                    if pval_clean != pval:
                        pval = pval_clean
                indent = raw[: len(raw) - len(raw.lstrip())]
                out_lines.append(f"{indent}{tag} {pkey} {pval}")
                continue
        elif not in_node:
            parts = s.split()
            if parts and parts[0] in ("cable", "aud", "note", "geo") and len(parts) >= 4:
                wop, dst, slot, src = parts[0], parts[1], parts[2], parts[3]
                if has_zero_idx and dst.isdigit():
                    dst = str(int(dst) + 1)
                if has_zero_idx and src.isdigit():
                    src = str(int(src) + 1)
                dst_meta = ref_meta.get(dst)
                exp_op = wop
                if dst_meta:
                    exp_kind = dst_meta.get("inputs", {}).get(slot)
                    mapped = wire_for_kind.get(exp_kind or "")
                    if mapped:
                        exp_op = mapped
                if exp_op != wop or has_zero_idx:
                    indent = raw[: len(raw) - len(raw.lstrip())]
                    tail = " ".join(parts[4:])
                    out_lines.append(f"{indent}{exp_op} {dst} {slot} {src}" + (f" {tail}" if tail else ""))
                    continue
        out_lines.append(raw)
    return "\n".join(out_lines)


def canonicalize_propose_calls(text: str, describe_path: Optional[Path] = None) -> str:
    """Canonicalize node type strings inside JSON `propose` call arrays against describe.json."""
    reg = load_describe_registry(describe_path)
    full_types = reg.get("full_types", {})
    short_types = reg.get("short_types", {})
    short_lower = reg.get("short_lower", {})
    if not full_types:
        return text
    try:
        calls = json.loads(text)
    except Exception:
        return text
    if not isinstance(calls, list):
        return text

    changed = False
    for call in calls:
        if not isinstance(call, dict):
            continue
        method = str(call.get("method", ""))
        params = call.get("params")
        if method in ("add", "create_node") and isinstance(params, dict):
            spec = str(params.get("type", "")).strip()
            if spec and spec not in full_types:
                tokens = spec.split(None, 1)
                trailing = tokens[1] if len(tokens) == 2 else spec
                m = short_types.get(spec) or short_types.get(trailing) or short_lower.get(trailing.lower())
                if not m:
                    close = difflib.get_close_matches(trailing, list(short_types.keys()), n=1, cutoff=0.72)
                    if close:
                        m = short_types[close[0]]
                if m:
                    params["type"] = m["full"]
                    changed = True
    return json.dumps(calls, indent=2, ensure_ascii=False) if changed else text


def schema_hint_for_text(text: str, describe_path: Optional[Path] = None, max_nodes: int = 6) -> str:
    """Extract concise canonical `<Category> <Type>` names & wire types from describe.json."""
    reg = load_describe_registry(describe_path)
    low = (text or "").lower()
    if not low or not reg.get("short_types"):
        return ""
    matched: List[Dict[str, Any]] = []
    for typ in sorted(reg["short_types"].keys(), key=len, reverse=True):
        if len(typ) < 3:
            continue
        if re.search(rf"\b{re.escape(typ.lower())}\b", low):
            matched.append(reg["short_types"][typ])
            if len(matched) >= max_nodes:
                break
    if not matched:
        return ""
    names = ", ".join(m["full"] for m in matched)
    return (
        f"Use ONLY canonical node types ({names}) in standard `node N <Category> <Type>` / `id <w>` / `end` blocks, "
        "and destination-first wires (`aud` for audio, `note` for notes, `cable` for image, `geo` for 3D)."
    )


def enrich_repair_prompt(
    domain: str,
    prev_output: str,
    errors: List[Dict[str, Any]],
    describe_path: Optional[Path] = None,
) -> str:
    """Combine Infinite compiler diagnostics with grammar lint + describe.json registry hints."""
    grammar_errs = lint_artifact(prev_output, domain, describe_path=describe_path)
    seen_msgs = {str(e.get("message", "")) for e in errors}
    merged: List[Dict[str, Any]] = list(errors)
    for g in grammar_errs:
        if g["message"] not in seen_msgs:
            merged.append(g)
            seen_msgs.add(g["message"])

    err_json = json.dumps(merged, indent=2, ensure_ascii=False)
    schema_block = ""
    if domain in ("patch", "inf", "propose"):
        combined = prev_output + "\n" + err_json
        hint_block = schema_hint_for_text(combined, describe_path=describe_path)
        if hint_block:
            schema_block = f"\n{hint_block}\n"

    return (
        f"Your previous `{domain}` output failed verification with these exact compiler & grammar errors:\n"
        f"{err_json}\n"
        f"{schema_block}\n"
        f"Previous output:\n```\n{prev_output}\n```\n\n"
        f"Fix every error above and output ONLY the corrected `{domain}` code/payload with no explanation."
    )
