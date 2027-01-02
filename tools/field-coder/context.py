"""Task context for an agent's small edits (docs/plans/ai-engine, C4).

What a one-shot agent is missing when it edits Infinite from a one-line ask:

  node map    the exact `<Category> <type>`, setting keys and input slots of the nodes the ask names
              (the schema is the app's own describe.json, see oracles._load_schema)
  live state  every node of the current patch with its index, id, type and keys, and the wires into it
  example     one worked answer in the shape the task's kind wants

    context.for_task(kind, prompt, start_patch) -> str   (empty when there is nothing to add)

Infinite, by Naman Soni (n1m21n), https://infinitedevices.org
"""
from __future__ import annotations

import re
from typing import Dict, List, Optional

import oracles

MAX_TYPES = 12

# Common natural-language terms users write that do not verbatim-match a registered node type.
# Mapped to canonical node type names in describe.json so the C4 node map always surfaces the exact type.
PROMPT_ALIASES: Dict[str, List[str]] = {
    "filter": ["Audio Filter"],
    "lowpass": ["Audio Filter"],
    "highpass": ["Audio Filter"],
    "bandpass": ["Audio Filter"],
    "glow": ["bloom", "diffuseglow"],
    "distortion": ["Drive", "Saturator"],
    "overdrive": ["Drive"],
    "saturation": ["Saturator"],
    "chromaticaberration": ["lensdistortion"],
    "chromatic": ["lensdistortion"],
    "rgbsplit": ["lensdistortion"],
    "edgedetect": ["edge sobel", "edge outline"],
    "edges": ["edge sobel"],
    "blur": ["gaussianblur"],
    "compressor": ["Dynamics"],
    "compression": ["Dynamics"],
    "equalizer": ["EQ"],
    "speakers": ["Audio Out"],
    "speaker": ["Audio Out"],
    "screen": ["Output"],
    "circle": ["Shape"],
    "hexagon": ["Shape"],
    "square": ["Shape"],
    "triangle": ["Shape"],
}

EXAMPLES: Dict[str, str] = {
    "propose": (
        "Ask: add a blur after the noise and make it softer.\n"
        "Answer (a JSON array of calls, never a whole patch):\n"
        '[{"method": "add", "params": {"type": "gaussianblur", "id": "blur"}},\n'
        ' {"method": "connect", "params": {"src": 1, "dst": "blur", "slot": 0}},\n'
        ' {"method": "connect", "params": {"src": "blur", "dst": 4, "slot": 0}},\n'
        ' {"method": "set", "params": {"node": "blur", "key": "uRadius", "value": 6}}]\n'
        "Other calls: remove {node}, disconnect {dst, slot}, set colour {node, key, value: [r, g, b]}, "
        "mod {src, dst, key, depth}, expr {node, key, expr}, bypass {node, on}."
    ),
    "inf": (
        "Ask: a red star to the output.\n"
        "Answer:\n"
        "infinite-patch 1\n"
        "node 1 Source Shape\n  id star\n  i shapeType Star\n  c fillColor 1 0 0\nend\n"
        "node 2 Utility Output\n  id out\nend\n"
        "cable out 0 star\n"
        "Indices start at 1. Category and type exactly as the node map writes them. "
        "Wires name the destination first, then the input slot, then the source."
    ),
    "field-modifier": (
        "Ask: colour by height and lift the middle.\n"
        "Answer:\n"
        "h = clamp(P.y * 0.5 + 0.5, 0, 1)\n"
        "P.y += 0.2 * exp(-4 * (P.x * P.x + P.z * P.z))\n"
        "Cd = mix(vec3(0.1, 0.1, 0.2), vec3(1, 0.9, 0.2), h)\n"
        "Locals have no type word: write `h = ...`, never `float h = ...`. Left/right and up/down are P.x and P.y."
    ),
    "field-primitive": (
        "Ask: a sphere.\n"
        "Answer:\n"
        "a = uv.x * 6.283185\nb = uv.y * 3.141593\n"
        "P = vec3(sin(b) * cos(a), cos(b), sin(b) * sin(a))\nN = normalize(P)\n"
        "Locals have no type word: write `a = ...`, never `float a = ...`."
    ),
    "field-pixel": (
        "Ask: a soft orange disc.\n"
        "Answer:\n"
        "p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5)\n"
        "d = smoothstep(0.3, 0.28, length(p))\n"
        "col = vec3(1, 0.5, 0.1) * d\n"
        "Locals have no type word."
    ),
    "sketch": (
        "Ask: a large blue square spinning in the middle.\n"
        "Answer:\n"
        "function draw(t) {\n  background(0.05);\n  noStroke();\n  fill(0.1, 0.3, 1);\n"
        "  push();\n  translate(width / 2, height / 2);\n  rotate(t);\n  rect(-width * 0.2, -width * 0.2, width * 0.4, width * 0.4);\n  pop();\n}\n"
        "Size shapes from width and height so they fill a good part of the frame."
    ),
}
EXAMPLES["equation"] = (
    "Ask: a square wave with a width control.\n"
    "Answer (one expression in x, phase 0..1, and a b c d; nothing else):\n"
    "if(x < a, 1, -1)"
)
EXAMPLES["sketch3d"] = (
    "Ask: a purple box spinning.\n"
    "Answer:\n"
    "function draw(t) {\n  push();\n  rotateY(t);\n  fill(0.5, 0.1, 0.8);\n  box(1, 1, 1);\n  pop();\n}\n"
    "Colours are 0..1. No background() or lights(): the Render 3D node lights the scene."
)
EXAMPLES["patch"] = EXAMPLES["inf"]


def _squash(s: str) -> str:
    return re.sub(r"[^a-z0-9]", "", s.lower())


def _schema() -> Dict[str, dict]:
    try:
        return oracles._load_schema()
    except Exception:
        return {}


MAX_KEYS = 16


def type_line(type_name: str, spec: dict) -> str:
    shown = [f"{k} {v}" for k, v in (spec.get("params") or {}).items() if not k.startswith("__") and not k.startswith("field_")]
    keys = ", ".join(shown[:MAX_KEYS]) + (" ..." if len(shown) > MAX_KEYS else "")
    ins = ", ".join(f"{s} {i.get('kind', '')}" + (f" ({i['name']})" if i.get("name") else "")
                    for s, i in sorted((spec.get("inputs_by_slot") or {}).items(), key=lambda kv: int(kv[0])))
    return f"{spec.get('category', '?')} {type_name}: keys {keys or '-'}; inputs {ins or '-'}"


def types_named(prompt: str, schema: Dict[str, dict], limit: int = MAX_TYPES, have: Optional[List[dict]] = None) -> List[str]:
    """Types the ask names, longest name first ("Gaussian Blur" before "Blur"). A name that is another
    name's alias (Star is a Shape preset) or a node the patch already has is left out: live state shows it."""
    toks = re.findall(r"[a-z0-9]+", prompt.lower())
    grams = {"".join(toks[i:i + k]) for k in (1, 2, 3) for i in range(len(toks) - k + 1)}  # whole words only
    grams |= {g[:-1] for g in grams if len(g) > 3 and g.endswith("s")}  # "oscillators" names Oscillator
    # A word that is a setting of a node already in the patch ("volume", "feedback") is about that setting.
    keys = {_squash(k) for h in (have or []) for k in (h.get("params") or {})}
    have_types = {_squash(t) for t, spec in schema.items() if any(spec == h for h in (have or []))}
    found: List[str] = []
    seen = list(have or [])
    for t in sorted(schema, key=lambda n: -len(_squash(n))):
        sq = _squash(t)
        if len(sq) < 3 or sq not in grams or sq in keys or sq in have_types:
            continue
        if any(sq in _squash(f) for f in found) or any(schema[t] == h for h in seen):
            continue
        seen.append(schema[t])
        found.append(t)
        if len(found) >= limit:
            break
    # Resolve common natural-language aliases (e.g. "Filter" -> "Audio Filter", "Glow" -> "bloom").
    for alias, targets in PROMPT_ALIASES.items():
        if alias not in grams or alias in keys:
            continue
        for target in targets:
            if target not in schema or len(found) >= limit:
                continue
            if _squash(target) in have_types or any(schema[target] == h for h in seen):
                continue
            seen.append(schema[target])
            found.append(target)
    return found


def live_state(start_patch: str, schema: Dict[str, dict]) -> str:
    try:
        parsed = oracles.parse_patch(start_patch)
    except Exception:
        return ""
    lines = []
    for n in parsed.get("nodes", []):
        t = n.get("type") or n.get("typeName") or ""
        spec = schema.get(t) or schema.get(oracles._SCHEMA_LOWER.get(t.lower(), ""), {})
        ident = f" id {n['id']}" if n.get("id") else ""
        lines.append(f"node {n.get('index')}{ident}: " + type_line(t, spec) if spec else f"node {n.get('index')}{ident}: {t}")
    return "\n".join(lines)


def for_task(kind: str, prompt: str, start_patch: Optional[str] = None, include_example: bool = True) -> str:
    schema = _schema()
    parts = []
    have = []
    if start_patch:
        try:
            for n in oracles.parse_patch(start_patch).get("nodes", []):
                t = n.get("type", "")
                if schema.get(t) or schema.get(oracles._SCHEMA_LOWER.get(t.lower(), "")):
                    have.append(schema.get(t) or schema[oracles._SCHEMA_LOWER[t.lower()]])
        except Exception:
            pass
        state = live_state(start_patch, schema)
        if state:
            parts.append("Nodes in the current patch (index, id, type, keys with their kind, input slots):\n" + state)
    if kind in ("propose", "inf", "patch"):
        named = types_named(prompt, schema, have=have)
        if kind in ("inf", "patch"):
            named += [t for t in ("Output", "Audio Out") if t in schema and t not in named]
        if named:
            parts.append("Node map for this ask (`<Category> <type>` exactly as the patch writes it):\n" +
                         "\n".join(type_line(t, schema[t]) for t in named))
    if include_example and kind in EXAMPLES:
        parts.append("Example:\n" + EXAMPLES[kind])
    return "\n\n".join(parts)
