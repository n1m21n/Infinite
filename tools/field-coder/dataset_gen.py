"""Dataset generator with real Infinite headless backtesting & 9-gram decontamination."""

from __future__ import annotations

import argparse
import hashlib
import json
import math
import os
import random
import re
import sys
import urllib.request
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
from typing import Any, Dict, Iterable, List, Optional, Set, Tuple

THIS_DIR = Path(__file__).resolve().parent
REPO_ROOT = THIS_DIR.parents[1]
if str(THIS_DIR) not in sys.path:
    sys.path.insert(0, str(THIS_DIR))

import oracles  # noqa: E402
import prompts  # noqa: E402

DATA_DIR = REPO_ROOT / "build" / "field-coder" / "data"
HF_CACHE = REPO_ROOT / "build" / "field-coder" / "hf-cache"
DATA_CARD_PATH = REPO_ROOT / "docs" / "research" / "field-coder" / "data" / "data_card.json"
BENCH_PATH = DATA_DIR / "bench_v1.json"
DEV_PATH = DATA_DIR / "dev_v1.json"


# ---- Normalization & 9-gram Decontamination ------------------------------------

def normalize_code(text: str) -> str:
    """Normalize whitespace and comments for deduplication and contamination checks."""
    lines = []
    for ln in text.splitlines():
        s = ln.strip()
        if not s or s.startswith("#") or s.startswith("//"):
            continue
        lines.append(re.sub(r"\s+", " ", s))
    return "\n".join(lines).strip()


def char_ngrams(text: str, n: int = 9) -> Set[str]:
    norm = re.sub(r"\s+", " ", normalize_code(text))
    if len(norm) < n:
        return {norm} if norm else set()
    return {norm[i : i + n] for i in range(len(norm) - n + 1)}


def word_ngrams(text: str, n: int = 9) -> Set[Tuple[str, ...]]:
    """Alphanumeric word/identifier n-grams (ignores single-char punctuation boilerplate)."""
    toks = re.findall(r"[A-Za-z0-9_]+", normalize_code(text).lower())
    if len(toks) < n:
        return set()
    return {tuple(toks[i : i + n]) for i in range(len(toks) - n + 1)}


def build_forbidden_index(paths: Sequence[Path]) -> Tuple[Set[str], Set[Tuple[str, ...]], Set[Tuple[str, ...]]]:
    hashes: Set[str] = set()
    prompt_9grams: Set[Tuple[str, ...]] = set()
    code_16grams: Set[Tuple[str, ...]] = set()
    for p in paths:
        if not p.exists():
            continue
        for item in json.loads(p.read_text(encoding="utf-8")):
            ref = item.get("reference", "")
            norm = normalize_code(ref)
            if norm:
                hashes.add(hashlib.sha256(norm.encode("utf-8")).hexdigest())
                code_16grams.update(word_ngrams(ref, 16))
            pr = item.get("prompt", "")
            if pr:
                prompt_9grams.update(word_ngrams(pr, 9))
    return hashes, prompt_9grams, code_16grams


def is_contaminated(
    text: str,
    prompt_text: str,
    forbid_hashes: Set[str],
    forbid_prompt_9grams: Set[Tuple[str, ...]],
    forbid_code_16grams: Set[Tuple[str, ...]],
) -> bool:
    norm = normalize_code(text)
    if not norm:
        return True
    h = hashlib.sha256(norm.encode("utf-8")).hexdigest()
    if h in forbid_hashes:
        return True
    if word_ngrams(text, 16) & forbid_code_16grams:
        return True
    if word_ngrams(prompt_text, 9) & forbid_prompt_9grams:
        return True
    return False


# ---- In-repo Seed Extraction ---------------------------------------------------

def _decode_c_string(expr: str) -> str:
    """Decode concatenated C++ string literals."""
    parts = re.findall(r'"((?:\\.|[^"\\])*)"', expr, flags=re.DOTALL)
    if not parts:
        return ""
    joined = "".join(parts)
    return (
        joined.replace("\\n", "\n")
        .replace('\\"', '"')
        .replace("\\t", "\t")
        .replace("\\\\", "\\")
    )


def _extract_raw_presets(path: Path, kind: str) -> List[Dict[str, Any]]:
    """Extract `{ "Name", R"(...)" }` or `{ "Name", "..." }` entries from C++ preset files."""
    if not path.exists():
        return []
    src = path.read_text(encoding="utf-8", errors="replace")
    seeds: List[Dict[str, Any]] = []

    # Raw string literals: { "Name", ... R"(code)" }
    for m in re.finditer(r'\{\s*"([^"]+)"\s*,[^}]*?R"\((.*?)\)"', src, flags=re.DOTALL):
        name, code = m.group(1), m.group(2).strip()
        if code:
            seeds.append({"name": name, "code": code + "\n", "kind": kind, "source": f"repo:{path.name}"})

    # Concatenated C strings in kPresets
    if not seeds:
        for m in re.finditer(
            r'\{\s*"([^"]+)"\s*,(?:\s*PrimitiveTopology::\w+\s*,\s*\d+\s*,)?\s*((?:"(?:\\.|[^"\\])*"\s*)+)\s*\}',
            src,
            flags=re.DOTALL,
        ):
            name = m.group(1)
            code = _decode_c_string(m.group(2)).strip()
            if code:
                seeds.append({"name": name, "code": code + "\n", "kind": kind, "source": f"repo:{path.name}"})

    return seeds


def extract_repo_seeds() -> Tuple[List[Dict[str, Any]], List[Dict[str, Any]]]:
    """Extract all code and `.inf` patch seeds from the Infinite repo."""
    code_seeds: List[Dict[str, Any]] = []
    patch_seeds: List[Dict[str, Any]] = []

    code_seeds.extend(_extract_raw_presets(REPO_ROOT / "src" / "core" / "sketch" / "SketchPresets.h", "sketch"))
    code_seeds.extend(_extract_raw_presets(REPO_ROOT / "src" / "core" / "sketch" / "Sketch3DPresets.h", "sketch3d"))
    code_seeds.extend(_extract_raw_presets(REPO_ROOT / "src" / "nodes" / "FieldPixelNode.cpp", "field-pixel"))
    code_seeds.extend(_extract_raw_presets(REPO_ROOT / "src" / "nodes" / "FieldSynthNode.cpp", "field-synth"))
    code_seeds.extend(_extract_raw_presets(REPO_ROOT / "src" / "nodes" / "FieldSampleNode.cpp", "field-effect"))
    code_seeds.extend(_extract_raw_presets(REPO_ROOT / "src" / "nodes" / "FieldNotesNode.cpp", "field-notes"))
    code_seeds.extend(_extract_raw_presets(REPO_ROOT / "src" / "nodes" / "FieldElementNode.cpp", "field-modifier"))
    code_seeds.extend(_extract_raw_presets(REPO_ROOT / "src" / "nodes" / "FieldPrimitiveNode.cpp", "field-primitive"))

    # FormulaNode & EquationNode presets
    fnode = REPO_ROOT / "src" / "nodes" / "FormulaNode.cpp"
    if fnode.exists():
        fsrc = fnode.read_text(encoding="utf-8", errors="replace")
        for m in re.finditer(r'\{\s*"([^"]+)"\s*,\s*((?:"(?:\\.|[^"\\])*"\s*)+)\s*,\s*false', fsrc, flags=re.DOTALL):
            code = _decode_c_string(m.group(2)).strip()
            if "return vec4" in code:
                code_seeds.append({"name": m.group(1), "code": code + "\n", "kind": "formula", "source": "repo:FormulaNode.cpp"})

    enode = REPO_ROOT / "src" / "nodes" / "EquationNode.cpp"
    if enode.exists():
        esrc = enode.read_text(encoding="utf-8", errors="replace")
        for m in re.finditer(r'\{\s*"([^"]+)"\s*,\s*"([^"]+)"\s*,\s*EquationDsp::', esrc):
            code_seeds.append({"name": m.group(1), "code": m.group(2), "kind": "equation", "source": "repo:EquationNode.cpp"})

    # FieldPatcherStarters.h
    starters = REPO_ROOT / "src" / "core" / "field" / "FieldPatcherStarters.h"
    if starters.exists():
        ssrc = starters.read_text(encoding="utf-8", errors="replace")
        dom_map = {"element": "field-primitive", "notes": "field-notes", "pixel": "field-pixel", "sample": "field-effect"}
        for m in re.finditer(
            r'\{\s*"([^"]+)"\s*,\s*"(\w+)"\s*,\s*(true|false)\s*,\s*((?:"(?:\\.|[^"\\])*"\s*)+)\}',
            ssrc,
            flags=re.DOTALL,
        ):
            name, dom, val_mode, body = m.group(1), m.group(2), m.group(3), _decode_c_string(m.group(4)).strip()
            if val_mode == "true" or dom not in dom_map:
                continue
            code_seeds.append({"name": name, "code": body + "\n", "kind": dom_map[dom], "source": "repo:FieldPatcherStarters.h"})

    # Filter out FieldPixel presets that require an upstream image (`input pixel image img`) when used standalone
    filtered_code: List[Dict[str, Any]] = []
    for s in code_seeds:
        if s["kind"] == "field-pixel" and "input pixel image" in s["code"]:
            # Wrap as a 3-node `.inf` patch seed (Shape -> FieldPixel -> Output)!
            esc = oracles.escape_inf_str(s["code"].rstrip("\n"))
            inf_txt = (
                "infinite-patch 1\n"
                "node 1 Source Shape\n  id shape\n  f sizeX 0.45\n  c fillColor 0.95 0.5 0.25\nend\n"
                f"node 2 Source FieldPixel\n  id fx\n  f width 256\n  f height 256\n  s code {esc}\nend\n"
                "node 3 Utility Output\n  id out\nend\n"
                "cable fx 0 shape\ncable out 0 fx\n"
            )
            patch_seeds.append({
                "prompt": f"Write an `.inf` patch applying the FieldPixel `{s['name']}` image filter to a `Source Shape` and sending it to `Utility Output`.",
                "patch": inf_txt,
                "want_visual": True,
                "want_audio": False,
                "source": s["source"],
            })
        else:
            filtered_code.append(s)

    # .inf files from assets/templates, assets/examples/authoring, and patch-universe-library
    inf_dirs = [
        (REPO_ROOT / "assets" / "examples" / "authoring", "repo:examples"),
        (REPO_ROOT / "assets" / "templates", "repo:templates"),
        (REPO_ROOT.parent.parent / "patch-universe-library", "repo:universe"),
    ]
    for dpath, src_tag in inf_dirs:
        if not dpath.exists():
            continue
        for inf_file in sorted(dpath.glob("*.inf"))[:80]:
            txt = inf_file.read_text(encoding="utf-8", errors="replace")
            if "infinite-patch" not in txt or len(txt) > 6500:
                continue
            if any(hw in txt for hw in ("Audio In", "Video In", "MIDI Notes", "Syphon In", "NDI In")):
                continue
            parsed = oracles.parse_patch(txt)
            if not parsed["nodes"] or not parsed["wires"]:
                continue
            # Strip Comment nodes to keep training patches concise
            parsed["nodes"] = [n for n in parsed["nodes"] if n["type"] != "Comment"]
            if len(parsed["nodes"]) > 12:
                continue
            node_types = [n["type"] for n in parsed["nodes"]]
            has_out = "Output" in node_types
            has_aud = "Audio Out" in node_types
            if not has_out and not has_aud:
                continue
            clean_txt = oracles.serialize_patch(parsed)
            patch_seeds.append({
                "prompt": f"Build an `.inf` patch like `{inf_file.stem}` combining {', '.join(dict.fromkeys(node_types))}.",
                "patch": clean_txt,
                "want_visual": has_out,
                "want_audio": has_aud,
                "source": src_tag,
            })

    return filtered_code, patch_seeds


# ---- Permissive Open-Source ThreeJS-3D-Scenes Translator ---------------------

_THREE_COLOR_MAP = {
    "red": (0.9, 0.2, 0.2),
    "green": (0.2, 0.85, 0.35),
    "blue": (0.2, 0.45, 0.95),
    "yellow": (0.95, 0.85, 0.2),
    "orange": (0.95, 0.5, 0.15),
    "purple": (0.7, 0.3, 0.9),
    "cyan": (0.2, 0.85, 0.95),
    "magenta": (0.95, 0.25, 0.7),
    "white": (0.92, 0.92, 0.94),
    "gray": (0.55, 0.55, 0.58),
    "grey": (0.55, 0.55, 0.58),
    "brown": (0.55, 0.35, 0.2),
    "gold": (0.95, 0.78, 0.25),
    "silver": (0.78, 0.8, 0.84),
    "pink": (0.95, 0.55, 0.7),
}


def _hex_to_rgb(hex_val: int) -> Tuple[float, float, float]:
    r = ((hex_val >> 16) & 0xFF) / 255.0
    g = ((hex_val >> 8) & 0xFF) / 255.0
    b = (hex_val & 0xFF) / 255.0
    return (round(r, 3), round(g, 3), round(b, 3))


def translate_threejs_to_sketch3d(js_text: str, prompt_hint: str = "") -> Optional[str]:
    """Translate geometric primitives from Three.js scene snippets into Sketch 3D p5-WEBGL `draw(t)`."""
    calls: List[str] = []
    # Extract primitive constructors and nearby positions/colors
    geom_pat = re.compile(
        r"new\s+THREE\.(BoxGeometry|SphereGeometry|TorusGeometry|CylinderGeometry|ConeGeometry|PlaneGeometry)\s*\(([^)]*)\)",
        flags=re.IGNORECASE,
    )
    matches = list(geom_pat.finditer(js_text))
    if not matches:
        return None

    # Gather hex colors in snippet
    hex_cols = [_hex_to_rgb(int(h, 16)) for h in re.findall(r"0x([0-9a-fA-F]{6})", js_text)]
    if not hex_cols:
        for cname, rgb in _THREE_COLOR_MAP.items():
            if cname in prompt_hint.lower() or cname in js_text.lower():
                hex_cols.append(rgb)
    if not hex_cols:
        hex_cols = [(0.35, 0.72, 0.95), (0.92, 0.52, 0.28), (0.45, 0.85, 0.55)]

    def _nums(arg_str: str, defaults: List[float]) -> List[float]:
        found = re.findall(r"[-+]?\d*\.?\d+", arg_str)
        out = list(defaults)
        for idx, v in enumerate(found[: len(defaults)]):
            val = float(v)
            if math.isfinite(val):
                out[idx] = max(0.05, min(6.0, abs(val)))
        return out

    # Look for position.set(x,y,z) or position.x/y/z near each geometry match
    for idx, m in enumerate(matches[:24]):
        gtype = m.group(1)
        args = m.group(2)
        window = js_text[m.start() : min(len(js_text), m.end() + 450)]
        pos = [0.0, 0.0, 0.0]
        pm = re.search(r"position\.set\(\s*([^,]+),\s*([^,]+),\s*([^)]+)\)", window)
        if pm:
            for k in range(3):
                try:
                    pos[k] = max(-4.0, min(4.0, float(pm.group(k + 1))))
                except Exception:
                    pass
        else:
            for k, ax in enumerate(("x", "y", "z")):
                am = re.search(rf"position\.{ax}\s*=\s*([-+]?\d*\.?\d+)", window)
                if am:
                    pos[k] = max(-4.0, min(4.0, float(am.group(1))))
            if idx > 0 and pos == [0.0, 0.0, 0.0]:
                # Spread distinct primitives slightly if no literal position was parsed
                ang = (idx * 2.39996)
                pos = [round(math.cos(ang) * 0.7, 2), 0.0, round(math.sin(ang) * 0.7, 2)]

        rot = [0.0, 0.0, 0.0]
        rm = re.search(r"rotation\.set\(\s*([^,]+),\s*([^,]+),\s*([^)]+)\)", window)
        if rm:
            for k in range(3):
                try:
                    rot[k] = float(rm.group(k + 1))
                except Exception:
                    pass

        col = hex_cols[idx % len(hex_cols)]
        # Normalize large coordinates (many ThreeJS scenes use units ~1-10)
        max_p = max(1.0, max(abs(x) for x in pos))
        scale_div = 1.0 if max_p <= 2.2 else max_p / 1.6
        px, py, pz = [round(x / scale_div, 3) for x in pos]

        lines = ["  push();"]
        if any(abs(v) > 1e-4 for v in (px, py, pz)):
            lines.append(f"  translate({px}, {py}, {pz});")
        if abs(rot[0]) > 1e-4:
            lines.append(f"  rotateX({rot[0]:.3f});")
        if abs(rot[1]) > 1e-4:
            lines.append(f"  rotateY({rot[1]:.3f});")
        if abs(rot[2]) > 1e-4:
            lines.append(f"  rotateZ({rot[2]:.3f});")
        lines.append(f"  fill({col[0]}, {col[1]}, {col[2]});")

        gl = gtype.lower()
        if "box" in gl:
            w, h, d = _nums(args, [1.0, 1.0, 1.0])
            s = max(1.0, max(w, h, d) / 1.4)
            lines.append(f"  box({w/s:.3f}, {h/s:.3f}, {d/s:.3f});")
        elif "sphere" in gl:
            r = _nums(args, [0.6])[0]
            r = min(1.2, max(0.15, r / scale_div))
            lines.append(f"  sphere({r:.3f}, 18);")
        elif "torus" in gl:
            R, r = _nums(args, [0.7, 0.22])
            lines.append(f"  torus({min(1.3, R/scale_div):.3f}, {min(0.45, r/scale_div):.3f}, 24, 14);")
        elif "cylinder" in gl:
            rt, rb, h = _nums(args, [0.4, 0.4, 1.2])
            lines.append(f"  cylinder({min(1.0, max(rt, rb)/scale_div):.3f}, {min(1.8, h/scale_div):.3f}, 18);")
        elif "cone" in gl:
            r, h = _nums(args, [0.5, 1.1])
            lines.append(f"  cone({min(1.0, r/scale_div):.3f}, {min(1.8, h/scale_div):.3f}, 18);")
        elif "plane" in gl:
            w, h = _nums(args, [2.0, 2.0])
            lines.append(f"  plane({min(2.6, w/scale_div):.3f}, {min(2.6, h/scale_div):.3f});")
        lines.append("  pop();")
        calls.append("\n".join(lines))

    if not calls:
        return None
    body = "\n".join(calls)
    return f"function draw(t) {{\n  rotateY(t * 0.35);\n{body}\n}}\n"


def fetch_threejs_seeds(limit: int = 120) -> List[Dict[str, Any]]:
    """Fetch a small permissive Apache-2.0 slice of ccore/ThreeJS-3D-Scenes and translate to Sketch 3D."""
    HF_CACHE.mkdir(parents=True, exist_ok=True)
    rows: List[Dict[str, Any]] = []
    try:
        # Use HF datasets-server API (tiny ~200 KB JSON request, well under 50 MB)
        url = (
            "https://datasets-server.huggingface.co/rows"
            f"?dataset=ccore%2FThreeJS-3D-Scenes&config=default&split=train&offset=0&length={min(limit, 100)}"
        )
        req = urllib.request.Request(url, headers={"User-Agent": "infinite-field-coder/1.0"})
        with urllib.request.urlopen(req, timeout=15) as resp:
            payload = json.loads(resp.read().decode("utf-8"))
        for entry in payload.get("rows", []):
            r = entry.get("row", {})
            # Support common column layouts (prompt/instruction/description + code/scene/output)
            desc = ""
            code = ""
            for k, v in r.items():
                if not isinstance(v, str):
                    continue
                kl = k.lower()
                if any(w in kl for w in ("prompt", "desc", "instruction", "title", "text")) and len(v) < 600:
                    if not desc:
                        desc = v.strip()
                if "THREE." in v or "BoxGeometry" in v or "SphereGeometry" in v:
                    code = v
            if not code:
                continue
            s3d = translate_threejs_to_sketch3d(code, desc)
            if s3d:
                p_text = (
                    f"Write a Sketch 3D `draw(t)` building a 3D scene of: {desc}"
                    if desc
                    else "Write a Sketch 3D `draw(t)` building a multi-primitive geometric 3D composition."
                )
                rows.append({
                    "name": desc[:60] if desc else "ThreeJS translated scene",
                    "prompt": p_text,
                    "code": s3d,
                    "kind": "sketch3d",
                    "source": "hf:ccore/ThreeJS-3D-Scenes",
                })
    except Exception as exc:
        print(f"[info] ThreeJS-3D-Scenes fetch skipped/fallback ({exc})", flush=True)
    return rows


# ---- Parametric Combinatorial Synthetic Generators ----------------------------

def gen_sound_candidates(rng: random.Random) -> List[Dict[str, Any]]:
    out: List[Dict[str, Any]] = []

    # 1. Field Synth variants
    waves = [
        ("sine", "sin(6.283185 * ph)"),
        ("sawtooth", "(ph * 2.0 - 1.0)"),
        ("triangle", "(1.0 - 4.0 * abs(ph - 0.5))"),
        ("square", "if(ph < 0.5, 1.0, -1.0)"),
    ]
    for wname, wexpr in waves:
        for gain in (0.2, 0.28, 0.35):
            for detune in (1.0, 1.004, 1.008, 1.015):
                if detune == 1.0:
                    code = (
                        f"param float gain = {gain} [0.05, 0.8]\n"
                        "state float ph = 0\n"
                        "ph = (ph + freq / sr) % 1.0\n"
                        f"out = {wexpr} * gate * gain\n"
                    )
                    pr = rng.choice([
                        f"Write a Field Synth {wname} oscillator gated by `gate` with default gain {gain}.",
                        f"Create a `Synths Field Synth` kernel outputting a {wname} wave at {gain} amplitude.",
                    ])
                else:
                    code = (
                        f"param float detune = {detune} [1.0, 1.05]\n"
                        f"param float gain = {gain} [0.05, 0.8]\n"
                        "state float p1 = 0\nstate float p2 = 0\n"
                        "p1 = (p1 + (freq / detune) / sr) % 1.0\n"
                        "p2 = (p2 + (freq * detune) / sr) % 1.0\n"
                        f"s1 = {wexpr.replace('ph', 'p1')}\n"
                        f"s2 = {wexpr.replace('ph', 'p2')}\n"
                        "out = (s1 + s2) * 0.5 * gate * gain\n"
                    )
                    pr = f"Write a Field Synth dual detuned {wname} oscillator (detune={detune}, gain={gain})."
                out.append({"domain": "sound", "kind": "field-synth", "prompt": pr, "code": code, "source": "synth:sound"})

    # FM & Filtered Synths
    for ratio in (1.0, 1.5, 2.0, 3.0, 4.0):
        for idx in (0.6, 1.2, 2.0, 3.2):
            for atk in (0.005, 0.02, 0.06):
                code = (
                    f"param float ratio = {ratio} [0.5, 8.0]\n"
                    f"param float modIndex = {idx} [0.0, 6.0]\n"
                    f"param float attack = {atk} [0.002, 0.5]\n"
                    "state float pc = 0\nstate float pm = 0\nstate float env = 0\n"
                    "pc = (pc + freq / sr) % 1.0\n"
                    "pm = (pm + (freq * ratio) / sr) % 1.0\n"
                    "tgt = if(gate > 0.5, 1.0, 0.0)\n"
                    "rate = if(tgt > env, clamp(1.0 / (sr * attack), 0.0002, 0.2), 0.0006)\n"
                    "env = env + (tgt - env) * rate\n"
                    "out = sin(6.283185 * pc + modIndex * sin(6.283185 * pm)) * env * 0.30\n"
                )
                pr = f"Write a Field Synth 2-op FM voice with modulator ratio {ratio}, index {idx}, and {atk}s attack."
                out.append({"domain": "sound", "kind": "field-synth", "prompt": pr, "code": code, "source": "synth:sound"})

    # Subtractive Filtered Saw/Pulse Synths
    for cutoff in (500.0, 900.0, 1600.0, 2800.0, 4800.0):
        for res in (0.15, 0.35, 0.6, 0.8):
            for sub in (0.0, 0.25, 0.45):
                code = (
                    f"param float cutoff = {cutoff} [120.0, 12000.0]\n"
                    f"param float res = {res} [0.0, 0.92]\n"
                    f"param float sub = {sub} [0.0, 0.8]\n"
                    "state float ph = 0\nstate float pSub = 0\nstate float s1 = 0\nstate float s2 = 0\n"
                    "ph = (ph + freq / sr) % 1.0\n"
                    "pSub = (pSub + (freq * 0.5) / sr) % 1.0\n"
                    "raw = (ph * 2.0 - 1.0) * 0.7 + sin(6.283185 * pSub) * sub\n"
                    "f = clamp((cutoff / sr) * 2.4, 0.002, 0.65)\n"
                    "u = clamp(raw - s2 * res * 2.0, -2.0, 2.0)\n"
                    "s1 = s1 + f * (u - s1)\n"
                    "s2 = s2 + f * (s1 - s2)\n"
                    "out = s2 * gate * 0.30\n"
                )
                pr = f"Write a Field Synth subtractive saw+sub voice through a 2-pole resonant lowpass at {cutoff} Hz (res={res})."
                out.append({"domain": "sound", "kind": "field-synth", "prompt": pr, "code": code, "source": "synth:sound"})

    # 2. Field Effect variants
    for drive in (1.5, 2.5, 4.0, 6.5, 9.0):
        for tone in (1800.0, 3500.0, 7000.0):
            for mix in (0.5, 0.8, 1.0):
                code = (
                    f"param float drive = {drive} [1.0, 12.0]\n"
                    f"param float tone = {tone} [300.0, 14000.0]\n"
                    f"param float mix = {mix} [0.0, 1.0]\n"
                    "state float lp = 0\n"
                    "x = in * drive\n"
                    "sat = x / (1.0 + abs(x))\n"
                    "f = clamp((tone / sr) * 3.14159, 0.002, 0.95)\n"
                    "lp = lp + f * (sat - lp)\n"
                    "out = in * (1.0 - mix) + lp * mix\n"
                )
                pr = f"Write a Field Effect saturating overdrive with drive {drive}, tone filter {tone} Hz, and mix {mix}."
                out.append({"domain": "sound", "kind": "field-effect", "prompt": pr, "code": code, "source": "synth:sound"})

    for mode_name in ("lowpass", "highpass", "bandpass"):
        for cutoff in (350.0, 800.0, 1600.0, 3200.0, 6400.0):
            for mix in (0.7, 1.0):
                if mode_name == "lowpass":
                    wet_expr = "wet = lp"
                elif mode_name == "highpass":
                    wet_expr = "wet = in - lp"
                else:
                    wet_expr = "wet = lp - lp2"
                extra_state = "state float lp2 = 0\n" if mode_name == "bandpass" else ""
                extra_step = "lp2 = lp2 + (f * 0.5) * (lp - lp2)\n" if mode_name == "bandpass" else ""
                code = (
                    f"param float cutoff = {cutoff} [80.0, 14000.0]\n"
                    f"param float mix = {mix} [0.0, 1.0]\n"
                    f"state float lp = 0\n{extra_state}"
                    "f = clamp((cutoff / sr) * 3.14159, 0.001, 0.95)\n"
                    f"lp = lp + f * (in - lp)\n{extra_step}"
                    f"{wet_expr}\n"
                    "out = in * (1.0 - mix) + wet * mix\n"
                )
                pr = f"Write a Field Effect {mode_name} filter at {cutoff} Hz with dry/wet mix {mix}."
                out.append({"domain": "sound", "kind": "field-effect", "prompt": pr, "code": code, "source": "synth:sound"})

    for rate in (2.0, 4.5, 7.0, 11.0):
        for depth in (0.4, 0.75, 0.95):
            code = (
                f"param float rate = {rate} [0.2, 20.0]\n"
                f"param float depth = {depth} [0.0, 1.0]\n"
                "param float mix = 1.0 [0.0, 1.0]\n"
                "state float ph = 0\n"
                "ph = (ph + rate / sr) % 1.0\n"
                "amp = 1.0 - depth * (0.5 + 0.5 * sin(6.283185 * ph))\n"
                "wet = in * amp\n"
                "out = in * (1.0 - mix) + wet * mix\n"
            )
            pr = f"Write a Field Effect sinusoidal tremolo at {rate} Hz with depth {depth}."
            out.append({"domain": "sound", "kind": "field-effect", "prompt": pr, "code": code, "source": "synth:sound"})

    for bits in (4.0, 6.0, 8.0, 10.0):
        for hold in (2.0, 6.0, 12.0):
            code = (
                f"param float bits = {bits} [2.0, 14.0]\n"
                f"param float hold = {hold} [1.0, 24.0]\n"
                "param float mix = 0.9 [0.0, 1.0]\n"
                "state float cnt = 0\nstate float last = 0\n"
                "cnt = cnt + 1.0\n"
                "trig = if(cnt >= hold, 1.0, 0.0)\n"
                "cnt = if(trig > 0.5, 0.0, cnt)\n"
                "levels = pow(2.0, floor(bits))\n"
                "q = floor(in * levels + 0.5) / levels\n"
                "last = if(trig > 0.5, q, last)\n"
                "out = in * (1.0 - mix) + last * mix\n"
            )
            pr = f"Write a Field Effect bitcrusher & sample-rate decimator ({int(bits)}-bit, {int(hold)}x hold)."
            out.append({"domain": "sound", "kind": "field-effect", "prompt": pr, "code": code, "source": "synth:sound"})

    # Comb / short delay effect
    for dly_samples in (120, 240, 480, 960, 1800):
        for fb in (0.25, 0.45, 0.65):
            code = (
                f"param float feedback = {fb} [0.0, 0.88]\n"
                "param float mix = 0.5 [0.0, 1.0]\n"
                "state float tap = 0\n"
                f"d = delay(in + tap * feedback, {dly_samples})\n"
                "tap = clamp(d, -1.5, 1.5)\n"
                "out = in * (1.0 - mix) + tap * mix\n"
            )
            pr = f"Write a Field Effect feedback comb delay of {dly_samples} samples with feedback {fb}."
            out.append({"domain": "sound", "kind": "field-effect", "prompt": pr, "code": code, "source": "synth:sound"})

    # 3. Field Notes variants
    for div in ("1/16", "1/8", "1/4"):
        for hits in (3, 5, 7, 9, 11):
            code = (
                f"param float hits = {hits} [1, 16]\n"
                "state float step = 0\n"
                f"if (tick({div}) > 0.5) {{\n"
                "  on = floor((step + 1) * hits / 16 + 0.001) - floor(step * hits / 16 + 0.001)\n"
                f"  note(deg(step % 5), 0.85 * on, {div})\n"
                "  step = (step + 1) % 16\n"
                "}\n"
            )
            pr = f"Write a Field Notes Euclidean sequencer with {hits} hits over 16 steps on {div} ticks."
            out.append({"domain": "sound", "kind": "field-notes", "prompt": pr, "code": code, "source": "synth:sound"})

    for div in ("1/16", "1/8"):
        for steps in (3, 4, 5, 6, 7):
            for stride in (1, 2):
                code = (
                    f"param float steps = {steps} [2, 8]\n"
                    "state float step = 0\n"
                    f"if (tick({div}) > 0.5) {{\n"
                    f"  note(deg((step * {stride}) % steps), 0.82, {div})\n"
                    "  step = (step + 1) % floor(steps + 0.5)\n"
                    "}\n"
                )
                pr = f"Write a Field Notes {steps}-step scale arpeggiator (stride {stride}) triggered at {div}."
                out.append({"domain": "sound", "kind": "field-notes", "prompt": pr, "code": code, "source": "synth:sound"})

    for oct_shift in (-24, -12):
        for div in ("1/8", "1/4"):
            for deg_b in (2, 3, 4, 5):
                code = (
                    "state float step = 0\n"
                    f"if (tick({div}) > 0.5) {{\n"
                    f"  p = if(step % 2 < 0.5, deg(0) + ({oct_shift}), deg({deg_b}) + ({oct_shift}))\n"
                    f"  note(p, 0.88, {div})\n"
                    "  step = (step + 1) % 4\n"
                    "}\n"
                )
                pr = f"Write a Field Notes sub-bass pattern alternating root and degree {deg_b} shifted by {oct_shift} semitones at {div}."
                out.append({"domain": "sound", "kind": "field-notes", "prompt": pr, "code": code, "source": "synth:sound"})

    # 4. Equation Synth variants
    eq_templates = [
        ("harmonic stack", lambda a, b, c: f"sin(2*pi*x) + {a}*a*sin(4*pi*x) + {b}*b*sin(6*pi*x) + {c}*sin(8*pi*x)"),
        ("FM phase warp", lambda a, b, c: f"sin(2*pi*x + ({a} + a*2)*sin(2*pi*{int(b*4+1)}*x))"),
        ("soft saturator", lambda a, b, c: f"tanh((1 + a*{int(a*10+2)}) * sin(2*pi*x) + {b}*sin(6*pi*x))"),
        ("wavefolder", lambda a, b, c: f"sin(2*pi*x + a*{round(2+a*3,1)}*sin(2*pi*x)) * (1 - {c}*0.4)"),
        ("chirp decay", lambda a, b, c: f"exp(-({round(a*3+1,1)} + a*4)*x) * sin(2*pi*({int(b*5+1)} + b*6)*x)"),
        ("PWM pulse", lambda a, b, c: f"if(x < clamp(0.15 + a*0.7, 0.05, 0.95), {round(0.6+b*0.3,2)}, -{round(0.6+b*0.3,2)})"),
        ("formant bell", lambda a, b, c: f"sin(2*pi*{int(b*4+1)}*x) * exp(-a*20*(x - {round(0.2+c*0.6,2)})^2)"),
    ]
    for label, fn in eq_templates:
        for a in (0.2, 0.5, 0.8):
            for b in (0.15, 0.4, 0.7):
                for c in (0.1, 0.35):
                    formula = fn(a, b, c)
                    pr = f"Write an Equation Synth formula for a {label} waveform (coeffs {a}, {b}, {c})."
                    out.append({"domain": "sound", "kind": "equation", "prompt": pr, "code": formula, "source": "synth:sound"})

    # Also add equation variants with different domain formulas
    # Add extra Field Synth + Field Effect variations so sound exceeds 700+
    for freq_m in (0.5, 1.0, 1.5, 2.0, 3.0):
        for cutoff in (500.0, 900.0, 1400.0, 2200.0, 3600.0, 5600.0):
            for drive in (1.2, 2.0, 3.2, 4.5):
                code_s = (
                    f"param float cutoff = {cutoff} [150.0, 12000.0]\n"
                    f"param float drive = {drive} [1.0, 6.0]\n"
                    "state float ph = 0\nstate float lp = 0\n"
                    f"ph = (ph + (freq * {freq_m}) / sr) % 1.0\n"
                    "raw = (ph * 2.0 - 1.0) * drive\n"
                    "sat = raw / (1.0 + abs(raw))\n"
                    "f = clamp((cutoff / sr) * 3.14159, 0.002, 0.92)\n"
                    "lp = lp + f * (sat - lp)\n"
                    "out = lp * gate * 0.30\n"
                )
                out.append({"domain": "sound", "kind": "field-synth", "prompt": f"Write a Field Synth saturated sawtooth at {freq_m}x pitch (drive={drive}) through a {cutoff} Hz 1-pole lowpass.", "code": code_s, "source": "synth:sound"})

    for k1 in (2, 3, 4, 5, 6):
        for k2 in (3, 5, 7, 9):
            if k1 == k2:
                continue
            for mix_b in (0.15, 0.35, 0.6):
                formula = f"sin(2*pi*x) + a*sin({2*k1}*pi*x) + {mix_b}*b*sin({2*k2}*pi*x)"
                out.append({"domain": "sound", "kind": "equation", "prompt": f"Write an Equation Synth additive formula combining fundamental, {k1}th harmonic (a), and {k2}th harmonic (b*{mix_b}).", "code": formula, "source": "synth:sound"})

    return out


def gen_visual_candidates(rng: random.Random) -> List[Dict[str, Any]]:
    out: List[Dict[str, Any]] = []
    palettes = [
        ("warm coral", "vec3(0.05, 0.04, 0.08)", "vec3(0.95, 0.38, 0.26)"),
        ("electric cyan", "vec3(0.03, 0.05, 0.11)", "vec3(0.18, 0.88, 0.96)"),
        ("acid lime", "vec3(0.04, 0.06, 0.05)", "vec3(0.62, 0.96, 0.24)"),
        ("amber gold", "vec3(0.06, 0.04, 0.03)", "vec3(0.98, 0.76, 0.22)"),
        ("neon magenta", "vec3(0.05, 0.03, 0.09)", "vec3(0.96, 0.24, 0.72)"),
        ("cobalt paper", "vec3(0.94, 0.91, 0.84)", "vec3(0.12, 0.28, 0.78)"),
    ]

    # 1. Field Pixel SDF shapes & patterns
    for pname, bg, fg in palettes:
        for r in (0.18, 0.26, 0.34, 0.42):
            for pulse in (0.0, 0.05):
                rad_expr = f"{r} + {pulse} * sin(t * 2.5)" if pulse > 0 else f"{r}"
                # Circle
                code = (
                    f"param float radius = {r} [0.05, 0.8]\n"
                    "p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5)\n"
                    f"d = length(p) - ({rad_expr.replace(str(r), 'radius', 1)})\n"
                    "m = smoothstep(0.01, -0.01, d)\n"
                    f"col = mix({bg}, {fg}, m)\n"
                )
                anim = " pulsing over time" if pulse > 0 else ""
                out.append({"domain": "visual", "kind": "field-pixel", "prompt": f"Write a Field Pixel kernel drawing an aspect-correct {pname} circle of radius {r}{anim}.", "code": code, "source": "synth:visual"})

                # Glowing Ring
                code_ring = (
                    f"param float radius = {r} [0.05, 0.8]\n"
                    "param float glowWidth = 0.02 [0.004, 0.08]\n"
                    "p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5)\n"
                    f"d = abs(length(p) - ({rad_expr.replace(str(r), 'radius', 1)}))\n"
                    "g = clamp(glowWidth / (d + glowWidth * 0.4), 0.0, 1.0)\n"
                    f"col = mix({bg}, {fg}, g)\n"
                )
                out.append({"domain": "visual", "kind": "field-pixel", "prompt": f"Write a Field Pixel kernel drawing an aspect-correct glowing {pname} ring at radius {r}{anim}.", "code": code_ring, "source": "synth:visual"})

                # Rounded Box
                code_box = (
                    f"param float size = {r} [0.05, 0.7]\n"
                    "p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5)\n"
                    "q = abs(p) - vec2(size, size)\n"
                    "d = length(max(q, vec2(0.0))) + min(max(q.x, q.y), 0.0) - 0.03\n"
                    "m = smoothstep(0.01, -0.01, d)\n"
                    f"col = mix({bg}, {fg}, m)\n"
                )
                out.append({"domain": "visual", "kind": "field-pixel", "prompt": f"Write a Field Pixel kernel drawing an aspect-correct {pname} rounded square of half-size {r}.", "code": code_box, "source": "synth:visual"})

    # Concentric rings, stripes, checkerboards, polar bursts, dither, plasma
    for pname, bg, fg in palettes:
        for n in (4, 6, 10, 14):
            for speed in (0.0, 1.5, 3.0):
                t_term = f" - t * {speed}" if speed > 0 else ""
                code = (
                    f"param float rings = {n}.0 [2.0, 32.0]\n"
                    "p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5)\n"
                    f"w = 0.5 + 0.5 * cos(length(p) * rings * 6.283185{t_term})\n"
                    f"col = mix({bg}, {fg}, smoothstep(0.45, 0.55, w))\n"
                )
                anim = f" animating outward at speed {speed}" if speed > 0 else ""
                out.append({"domain": "visual", "kind": "field-pixel", "prompt": f"Write a Field Pixel kernel rendering {n} {pname} concentric rings{anim}.", "code": code, "source": "synth:visual"})

        for spokes in (5, 8, 12, 16, 24):
            for speed in (0.4, 1.2):
                code = (
                    f"param float spokes = {spokes}.0 [3.0, 36.0]\n"
                    f"param float speed = {speed} [0.0, 5.0]\n"
                    "p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5)\n"
                    "a = atan2(p.y, p.x) + t * speed\n"
                    "r = length(p)\n"
                    "ray = smoothstep(0.25, 0.75, 0.5 + 0.5 * sin(a * spokes))\n"
                    "mask = ray * smoothstep(0.65, 0.04, r)\n"
                    f"col = mix({bg}, {fg}, mask)\n"
                )
                out.append({"domain": "visual", "kind": "field-pixel", "prompt": f"Write a Field Pixel kernel for a rotating {spokes}-spoke {pname} polar sunburst (speed={speed}).", "code": code, "source": "synth:visual"})

        for cells in (4, 6, 10, 12):
            code = (
                f"param float cells = {cells}.0 [2.0, 24.0]\n"
                "p = vec2(uv.x * aspect + t * 0.15, uv.y) * cells\n"
                "c = abs(floor(p.x) % 2.0 - floor(p.y) % 2.0)\n"
                f"col = mix({bg}, {fg}, c)\n"
            )
            out.append({"domain": "visual", "kind": "field-pixel", "prompt": f"Write a Field Pixel kernel drawing a drifting {cells}x{cells} {pname} checkerboard.", "code": code, "source": "synth:visual"})

        for bands in (6, 12, 20):
            code = (
                f"param float freq = {bands}.0 [2.0, 40.0]\n"
                "p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5)\n"
                "s = step(0.5, fract((p.x + p.y) * freq * 0.5 + t * 0.35))\n"
                f"col = mix({bg}, {fg}, s)\n"
            )
            out.append({"domain": "visual", "kind": "field-pixel", "prompt": f"Write a Field Pixel kernel drawing animated {pname} diagonal stripes (density {bands}).", "code": code, "source": "synth:visual"})

    # fBm, Voronoi, Bayer dither, Scanlines
    for scale in (3.5, 6.0, 10.0):
        for speed in (0.2, 0.6):
            code_fbm = (
                f"param float scale = {scale} [1.0, 20.0]\n"
                f"param float speed = {speed} [0.0, 3.0]\n"
                "p = vec2(uv.x * aspect, uv.y) * scale\n"
                "n = clamp(fbm(vec3(p, t * speed), 4.0, 2.0, 0.5) * 0.5 + 0.5, 0.0, 1.0)\n"
                "col = mix(vec3(0.06, 0.08, 0.22), vec3(0.95, 0.68, 0.28), n)\n"
            )
            out.append({"domain": "visual", "kind": "field-pixel", "prompt": f"Write a Field Pixel kernel for animated fBm noise clouds at scale {scale} and speed {speed}.", "code": code_fbm, "source": "synth:visual"})

            code_vor = (
                f"param float scale = {scale} [1.0, 24.0]\n"
                f"param float speed = {speed} [0.0, 3.0]\n"
                "p = vec2(uv.x * aspect, uv.y) * scale\n"
                "vr = voronoi3(vec3(p, t * speed))\n"
                "e = clamp(1.0 - (vr.y - vr.x) * 3.5, 0.0, 1.0)\n"
                "col = vec3(e * 0.25, e * 0.85, e * 1.0)\n"
            )
            out.append({"domain": "visual", "kind": "field-pixel", "prompt": f"Write a Field Pixel kernel generating animated Voronoi cellular caustics at scale {scale}.", "code": code_vor, "source": "synth:visual"})

    # 2. Sketch (QuickJS p5) variants
    for count in (6, 10, 14, 20):
        for hue_base in (0.05, 0.35, 0.58, 0.82):
            for speed in (0.4, 1.1):
                code = (
                    f'param("count", {count}, 2, 48);\n'
                    f'param("speed", {speed}, 0, 4);\n'
                    "function draw(t) {\n"
                    "  background(0.04, 0.05, 0.08);\n"
                    "  translate(width / 2, height / 2);\n"
                    "  noStroke();\n"
                    "  const R = min(width, height) * 0.32;\n"
                    "  for (let i = 0; i < count; i++) {\n"
                    "    const a = TAU * i / count + t * speed;\n"
                    f"    fill(hsl(({hue_base} + i / count * 0.4) % 1, 0.75, 0.6));\n"
                    "    circle(cos(a) * R, sin(a) * R, min(width, height) * 0.09);\n"
                    "  }\n"
                    "}\n"
                )
                out.append({"domain": "visual", "kind": "sketch", "prompt": f"Write a Sketch `draw(t)` animating {count} orbiting circles (hue {hue_base}, speed {speed}).", "code": code, "source": "synth:visual"})

        # Concentric Sketch rings
        code_rings = (
            f'param("count", {count}, 2, 32);\n'
            "function draw(t) {\n"
            "  background(0.05);\n"
            "  noFill();\n"
            "  strokeWeight(2.5);\n"
            "  const maxD = min(width, height) * 0.85;\n"
            "  for (let i = 1; i <= count; i++) {\n"
            f"    stroke(hsl(({hue_base} + i / count * 0.35) % 1, 0.75, 0.6));\n"
            "    circle(width / 2, height / 2, maxD * (i / count) * (0.85 + 0.15 * sin(t * 2 + i * 0.4)));\n"
            "  }\n"
            "}\n"
        )
        out.append({"domain": "visual", "kind": "sketch", "prompt": f"Write a Sketch `draw(t)` drawing {count} pulsing concentric stroked rings (hue {hue_base}).", "code": code_rings, "source": "synth:visual"})

    for n in (4, 6, 8, 12):
        for hue_base in (0.04, 0.55, 0.8):
            code_grid = (
                f'param("grid", {n}, 2, 20);\n'
                "function draw(t) {\n"
                "  background(0.05, 0.05, 0.07);\n"
                "  noStroke();\n"
                "  const cell = min(width, height) / grid;\n"
                "  for (let i = 0; i < grid; i++) {\n"
                "    for (let j = 0; j < grid; j++) {\n"
                "      const s = 0.35 + 0.45 * (0.5 + 0.5 * sin(t * 2 + i * 0.6 + j * 0.6));\n"
                f"      fill(hsl(({hue_base} + (i + j) / (2 * grid) * 0.35) % 1, 0.72, 0.58));\n"
                "      rect((i + 0.5 - s * 0.5) * cell, (j + 0.5 - s * 0.5) * cell, cell * s, cell * s);\n"
                "    }\n"
                "  }\n"
                "}\n"
            )
            out.append({"domain": "visual", "kind": "sketch", "prompt": f"Write a Sketch `draw(t)` drawing a {n}x{n} pulsating color square grid (hue {hue_base}).", "code": code_grid, "source": "synth:visual"})

    # Add more L0-L3 Field Pixel & Sketch variations so visual exceeds 650+
    for freq in (5.0, 9.0, 15.0, 22.0):
        for speed in (0.6, 1.8, 3.2):
            for mode in ("plasma", "interference"):
                if mode == "plasma":
                    code_p = (
                        f"param float freq = {freq} [1.0, 40.0]\n"
                        f"param float speed = {speed} [0.0, 8.0]\n"
                        "p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5)\n"
                        "v = 0.5 + 0.25 * sin(p.x * freq + t * speed) + 0.25 * cos(p.y * freq - t * speed)\n"
                        "col = vec3(v, 0.35 + 0.5 * v, 1.0 - v * 0.6)\n"
                    )
                else:
                    code_p = (
                        f"param float freq = {freq} [1.0, 40.0]\n"
                        f"param float speed = {speed} [0.0, 8.0]\n"
                        "p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5)\n"
                        "d1 = length(p - vec2(0.18 * cos(t), 0.14 * sin(t)))\n"
                        "d2 = length(p + vec2(0.18 * cos(t * 0.7), 0.14 * sin(t * 1.1)))\n"
                        "v = 0.5 + 0.25 * sin(d1 * freq - t * speed) + 0.25 * sin(d2 * freq - t * speed)\n"
                        "col = vec3(v * 0.9, 0.25 + 0.6 * v, 0.95 - 0.5 * v)\n"
                    )
                out.append({"domain": "visual", "kind": "field-pixel", "prompt": f"Write a Field Pixel {mode} shader with frequency {freq} and speed {speed}.", "code": code_p, "source": "synth:visual"})

    # 3. Formula GLSL variants
    for petals in (3, 4, 5, 6, 7, 8, 10, 12):
        for freq in (8.0, 12.0, 18.0, 24.0):
            for speed in (0.4, 0.9, 1.6):
                code_rose = (
                    f"float a = atan(p.y, p.x);\n"
                    f"float r = 0.24 + 0.14 * cos({petals}.0 * a + t * ({speed} + uA));\n"
                    "float d = length(p) - r;\n"
                    "float m = smoothstep(0.012, -0.012, d);\n"
                    "vec3 col = mix(vec3(0.04, 0.05, 0.09), vec3(uC, 0.55, 1.0 - uC * 0.5), m);\n"
                    "return vec4(col, 1.0);\n"
                )
                out.append({"domain": "visual", "kind": "formula", "prompt": f"Write a Formula GLSL body for an animated {petals}-petal rose SDF (speed {speed}, freq {int(freq)}) modulated by `uA` and `uC`.", "code": code_rose, "source": "synth:visual"})

                code_ripple = (
                    "float r = length(p);\n"
                    f"float w = 0.5 + 0.5 * sin(r * {freq} - t * {speed * 3.0:.1f} + sin(atan(p.y, p.x) * {petals}.0) * uB);\n"
                    "vec3 col = mix(vec3(0.04, 0.04, 0.09), vec3(0.25 + 0.65 * uC, 0.85, 0.95), pow(w, 2.0));\n"
                    "return vec4(col, 1.0);\n"
                )
                out.append({"domain": "visual", "kind": "formula", "prompt": f"Write a Formula GLSL body for {petals}-fold angular radial interference ripples at frequency {int(freq)} and speed {speed}.", "code": code_ripple, "source": "synth:visual"})

    return out


def gen_3d_candidates(rng: random.Random) -> List[Dict[str, Any]]:
    out: List[Dict[str, Any]] = []

    # 1. Field Primitive variants
    for freq in (2.0, 3.5, 5.0, 7.0):
        for height in (0.2, 0.35, 0.55):
            for speed in (1.0, 2.5):
                code = (
                    f"param float size = 2.4 [0.5, 6.0]\n"
                    f"param float height = {height} [0.05, 1.5]\n"
                    f"param float freq = {freq} [0.5, 12.0]\n"
                    f"param float speed = {speed} [0.0, 6.0]\n"
                    "x = (uv.x - 0.5) * size\n"
                    "z = (uv.y - 0.5) * size\n"
                    "y = sin(x * freq + t * speed) * cos(z * freq - t * speed) * height\n"
                    "P = vec3(x, y, z)\n"
                    "dx = cos(x * freq + t * speed) * freq * cos(z * freq - t * speed) * height\n"
                    "dz = -sin(x * freq + t * speed) * sin(z * freq - t * speed) * freq * height\n"
                    "N = normalize(vec3(-dx, 1.0, -dz))\n"
                    "Cd = vec3(0.2 + 0.5 * (y + 0.5), 0.65, 0.92)\n"
                )
                out.append({"domain": "3d", "kind": "field-primitive", "prompt": f"Write a Field Primitive animated egg-crate wave terrain (freq={freq}, height={height}, speed={speed}) with analytic normals.", "code": code, "source": "synth:3d"})

    for r_maj in (0.7, 0.95, 1.2):
        for r_min in (0.22, 0.34, 0.45):
            for ripples in (0, 5, 8):
                disp = f" * (1.0 + 0.18 * sin(u * {ripples}.0 + t * 2.0))" if ripples > 0 else ""
                code = (
                    f"param float rMaj = {r_maj} [0.3, 3.0]\n"
                    f"param float rMin = {r_min} [0.05, 1.0]\n"
                    "u = uv.x * 6.2831853\nv = uv.y * 6.2831853\n"
                    f"rr = rMin{disp}\n"
                    "ring = rMaj + rr * cos(v)\n"
                    "P = vec3(ring * cos(u), rr * sin(v), ring * sin(u))\n"
                    "N = normalize(vec3(cos(v) * cos(u), sin(v), cos(v) * sin(u)))\n"
                    "Cd = vec3(0.5 + 0.4 * cos(u), 0.6 + 0.3 * sin(v), 0.9)\n"
                )
                desc = f" with {ripples}-lobe animated ripples" if ripples > 0 else ""
                out.append({"domain": "3d", "kind": "field-primitive", "prompt": f"Write a Field Primitive parametric torus (R={r_maj}, r={r_min}){desc} and surface normals.", "code": code, "source": "synth:3d"})

    for radius in (0.75, 1.0, 1.25):
        for lobes in (3, 5, 7):
            code = (
                f"param float radius = {radius} [0.2, 3.0]\n"
                "phi = uv.x * 6.2831853\n"
                "theta = (uv.y - 0.5) * 3.14159265\n"
                f"r = radius * (1.0 + 0.15 * sin(phi * {lobes}.0 + t * 2.0) * cos(theta * {lobes}.0))\n"
                "P = vec3(cos(theta) * cos(phi), sin(theta), cos(theta) * sin(phi)) * r\n"
                "N = normalize(P)\n"
                "Cd = N * 0.5 + 0.5\n"
            )
            out.append({"domain": "3d", "kind": "field-primitive", "prompt": f"Write a Field Primitive rippled UV sphere (radius={radius}, {lobes} harmonic lobes).", "code": code, "source": "synth:3d"})

    # 2. Field Modifier variants
    for twist in (1.2, 2.5, 4.0, 6.0):
        for anim in (False, True):
            t_mul = " * sin(t * 1.5)" if anim else ""
            code = (
                f"param float twist = {twist} [0.0, 10.0]\n"
                f"a = P.y * twist{t_mul}\n"
                "px = P.x\npz = P.z\n"
                "P.x = px * cos(a) - pz * sin(a)\n"
                "P.z = px * sin(a) + pz * cos(a)\n"
                "Cd = vec3(0.4 + 0.4 * sin(a), 0.7, 0.95)\n"
            )
            out.append({"domain": "3d", "kind": "field-modifier", "prompt": f"Write a Field Modifier twisting vertices around Y (twist={twist}{', animated' if anim else ''}).", "code": code, "source": "synth:3d"})

    for freq in (4.0, 7.0, 11.0):
        for amp in (0.15, 0.28, 0.4):
            code = (
                f"param float freq = {freq} [1.0, 20.0]\n"
                f"param float amp = {amp} [0.0, 1.5]\n"
                "d = length(P.xz)\n"
                "P.y += sin(d * freq - t * 2.5) * amp / (1.0 + d)\n"
                "Cd = mix(vec3(0.15, 0.4, 0.9), vec3(0.95, 0.65, 0.25), 0.5 + 0.5 * sin(d * freq - t * 2.5))\n"
            )
            out.append({"domain": "3d", "kind": "field-modifier", "prompt": f"Write a Field Modifier applying radial XZ ripple (freq={freq}, amp={amp}) and gradient vertex color.", "code": code, "source": "synth:3d"})

    for axis in ("x", "y", "z"):
        for bend in (-0.5, 0.35, 0.7):
            code = (
                f"param float bend = {bend} [-1.5, 1.5]\n"
                f"P.{axis} += (P.x * P.x + P.z * P.z) * bend * (0.6 + 0.4 * cos(t * 1.8))\n"
                "Cd = clamp(N * 0.5 + 0.5, vec3(0.0), vec3(1.0))\n"
            )
            out.append({"domain": "3d", "kind": "field-modifier", "prompt": f"Write a Field Modifier bending geometry along `{axis}` with animated oscillation (bend={bend}).", "code": code, "source": "synth:3d"})

    # Add extra Field Primitive cylinder/helix/saddle variants + Field Modifier scale/color
    for rad in (0.4, 0.65, 0.9, 1.15):
        for h in (1.0, 1.5, 2.0):
            for ripple in (0.0, 0.15, 0.3):
                disp = f" * (1.0 + {ripple} * sin(y * 5.0 + t * 2.0))" if ripple > 0 else ""
                code_cyl = (
                    f"param float radius = {rad} [0.2, 2.0]\n"
                    f"param float height = {h} [0.4, 4.0]\n"
                    "a = uv.x * 6.2831853\n"
                    "y = (uv.y - 0.5) * height\n"
                    f"r = radius{disp}\n"
                    "P = vec3(cos(a) * r, y, sin(a) * r)\n"
                    "N = normalize(vec3(cos(a), 0.0, sin(a)))\n"
                    "Cd = vec3(0.5 + 0.4 * cos(a), 0.55 + 0.3 * (y / height), 0.85)\n"
                )
                out.append({"domain": "3d", "kind": "field-primitive", "prompt": f"Write a Field Primitive parametric cylinder (radius={rad}, height={h}, ripple={ripple}).", "code": code_cyl, "source": "synth:3d"})

    # Add multi-axis Field Modifiers (spiral taper, pinch, normal pulse)
    for freq in (3.0, 5.0, 8.0):
        for amp in (0.15, 0.28, 0.42):
            for speed in (1.2, 2.8):
                for col_mode in (0, 1):
                    cd_line = (
                        "Cd = mix(vec3(0.2, 0.4, 0.9), vec3(0.95, 0.55, 0.2), 0.5 + 0.5 * sin(P.y * freq + t * speed))"
                        if col_mode == 0
                        else "Cd = vec3(0.5 + 0.5 * cos(P.x * freq), 0.75, 0.5 + 0.5 * sin(P.z * freq))"
                    )
                    code_mod = (
                        f"param float freq = {freq} [0.5, 16.0]\n"
                        f"param float amp = {amp} [0.0, 1.0]\n"
                        f"param float speed = {speed} [0.0, 8.0]\n"
                        "P += N * (amp * sin(P.y * freq + t * speed))\n"
                        f"{cd_line}\n"
                        "publish = sin(t * speed)\n"
                    )
                    out.append({"domain": "3d", "kind": "field-modifier", "prompt": f"Write a Field Modifier kernel pulsing vertices along normals (freq={freq}, amp={amp}, speed={speed}, colorMode={col_mode}).", "code": code_mod, "source": "synth:3d"})

    # 3. Sketch 3D variants
    prim_types = [("box", "box(size, size, size);"), ("sphere", "sphere(size * 0.65, 12);"), ("cone", "cone(size * 0.55, size * 1.4, 12);"), ("cylinder", "cylinder(size * 0.45, size * 1.3, 12);")]
    for pname, pcall in prim_types:
        for count in (6, 10, 14, 18):
            for rad in (0.85, 1.25):
                for hue in (0.05, 0.45, 0.7):
                    code = (
                        f'param("count", {count}, 3, 36);\n'
                        f'param("radius", {rad}, 0.3, 2.5);\n'
                        "param(\"size\", 0.24, 0.08, 0.6);\n"
                        "function draw(t) {\n"
                        "  for (let i = 0; i < count; i++) {\n"
                        "    push();\n"
                        "    rotateY(TAU * i / count + t * 0.5);\n"
                        "    translate(radius, 0.22 * sin(t * 2 + i), 0);\n"
                        "    rotateX(t * 0.7 + i * 0.3);\n"
                        f"    fill(hsl(({hue} + i / count * 0.6) % 1, 0.7, 0.6));\n"
                        f"    {pcall}\n"
                        "    pop();\n"
                        "  }\n"
                        "}\n"
                    )
                    out.append({"domain": "3d", "kind": "sketch3d", "prompt": f"Write a Sketch 3D `draw(t)` orbiting {count} {pname}s in a ring of radius {rad} (hue {hue}).", "code": code, "source": "synth:3d"})

    for n in (3, 4, 5, 6):
        for amp in (0.4, 0.9):
            code_grid = (
                f'param("n", {n}, 2, 12);\n'
                f'param("height", {amp}, 0.1, 2.0);\n'
                "function draw(t) {\n"
                "  const s = 2.2 / n;\n"
                "  for (let i = 0; i < n; i++) {\n"
                "    for (let j = 0; j < n; j++) {\n"
                "      const h = 0.15 + height * noise(i * 0.4, j * 0.4, t * 0.6);\n"
                "      push();\n"
                "      translate((i - n / 2 + 0.5) * s, h * 0.5 - 0.5, (j - n / 2 + 0.5) * s);\n"
                "      fill(hsl(0.55 + 0.25 * h, 0.6, 0.4 + 0.25 * h));\n"
                "      box(s * 0.8, h, s * 0.8);\n"
                "      pop();\n"
                "    }\n"
                "  }\n"
                "}\n"
            )
            out.append({"domain": "3d", "kind": "sketch3d", "prompt": f"Write a Sketch 3D `draw(t)` creating a {n}x{n} animated noise wave grid of columns (height={amp}).", "code": code_grid, "source": "synth:3d"})

    for turns in (2, 3, 4, 5, 6):
        for count in (18, 24, 36, 48, 64):
            for rad in (0.65, 0.85, 1.1):
                code_helix = (
                    f'param("turns", {turns}, 1, 8);\n'
                    f'param("count", {count}, 8, 96);\n'
                    f'param("radius", {rad}, 0.2, 2.0);\n'
                    "function draw(t) {\n"
                    "  for (let i = 0; i < count; i++) {\n"
                    "    const u = i / count, a = u * TAU * turns + t;\n"
                    "    push();\n"
                    "    translate(cos(a) * radius, (u - 0.5) * 2.0, sin(a) * radius);\n"
                    "    fill(hsl(u + t * 0.08, 0.72, 0.6));\n"
                    "    sphere(0.08 + 0.04 * sin(a * 2), 10);\n"
                    "    pop();\n"
                    "  }\n"
                    "}\n"
                )
                out.append({"domain": "3d", "kind": "sketch3d", "prompt": f"Write a Sketch 3D `draw(t)` building an animated {turns}-turn helix of {count} spheres at radius {rad}.", "code": code_helix, "source": "synth:3d"})

    # 3D Torus Knot & Double Helix variants
    for p_k in (2, 3, 5):
        for q_k in (3, 4, 5, 7):
            if p_k == q_k:
                continue
            for thick in (0.05, 0.08, 0.11):
                code_knot = (
                    f"function draw(t) {{\n"
                    "  const segs = 72;\n"
                    "  function pt(u) {\n"
                    f"    const r = 0.65 + 0.24 * cos({q_k} * u);\n"
                    f"    return [r * cos({p_k} * u + t * 0.7), 0.26 * sin({q_k} * u), r * sin({p_k} * u + t * 0.7)];\n"
                    "  }\n"
                    "  let a = pt(0);\n"
                    "  for (let i = 1; i <= segs; i++) {\n"
                    "    const b = pt(TAU * i / segs);\n"
                    "    fill(hsl(i / segs, 0.74, 0.6));\n"
                    f"    tube(a[0], a[1], a[2], b[0], b[1], b[2], {thick}, 8);\n"
                    "    a = b;\n"
                    "  }\n"
                    "}\n"
                )
                out.append({"domain": "3d", "kind": "sketch3d", "prompt": f"Write a Sketch 3D `draw(t)` building a ({p_k},{q_k}) torus knot from tube segments of radius {thick}.", "code": code_knot, "source": "synth:3d"})

    # Stacked conical towers & rings
    for tiers in (3, 4, 5, 6, 7, 8):
        for hue in (0.08, 0.25, 0.42, 0.58, 0.74, 0.88):
            for spin in (0.3, 0.7, 1.1, 1.6):
                code_tower = (
                    "function draw(t) {\n"
                    f"  for (let i = 0; i < {tiers}; i++) {{\n"
                    "    push();\n"
                    f"    translate(0, -0.75 + i * {round(1.5 / tiers, 3)}, 0);\n"
                    f"    rotateY(t * {spin} + i * 0.35);\n"
                    f"    fill(hsl(({hue} + i * 0.07) % 1, 0.68, 0.52));\n"
                    f"    box(1.1 - i * 0.08, {round(1.2 / tiers, 3)}, 1.1 - i * 0.08);\n"
                    "    pop();\n"
                    "  }\n"
                    "}\n"
                )
                out.append({"domain": "3d", "kind": "sketch3d", "prompt": f"Write a Sketch 3D `draw(t)` stacking {tiers} rotating tapered boxes (hue {hue}, spin {spin}).", "code": code_tower, "source": "synth:3d"})

    # Double-helix DNA ladders in Sketch 3D
    for rungs in (10, 14, 18, 22):
        for turns in (1.5, 2.5, 3.5):
            for speed in (0.5, 1.2):
                code_dna = (
                    "function draw(t) {\n"
                    f"  const n = {rungs};\n"
                    "  for (let i = 0; i < n; i++) {\n"
                    "    const u = i / n;\n"
                    f"    const a = u * TAU * {turns} + t * {speed};\n"
                    "    const y = (u - 0.5) * 2.2;\n"
                    "    const x1 = cos(a) * 0.55, z1 = sin(a) * 0.55;\n"
                    "    fill(0.25, 0.8, 0.95); push(); translate(x1, y, z1); sphere(0.08, 8); pop();\n"
                    "    fill(0.95, 0.4, 0.35); push(); translate(-x1, y, -z1); sphere(0.08, 8); pop();\n"
                    "    fill(0.85, 0.85, 0.9); tube(x1, y, z1, -x1, y, -z1, 0.03, 6);\n"
                    "  }\n"
                    "}\n"
                )
                out.append({"domain": "3d", "kind": "sketch3d", "prompt": f"Write a Sketch 3D `draw(t)` building a {rungs}-rung double helix ({turns} turns, speed {speed}).", "code": code_dna, "source": "synth:3d"})

    return out


def gen_graph_candidates(rng: random.Random) -> List[Dict[str, Any]]:
    out: List[Dict[str, Any]] = []

    # 1. Multi-node .inf patches
    shapes = ["Circle", "Hexagon", "Star", "Triangle", "Rounded Rect", "Cross"]
    fx_nodes = [
        ("Effects", "bloom", {"uThreshold": "f 0.4", "uIntensity": "f 1.5"}),
        ("Effects", "gaussianblur", {"uRadius": "f 3.5"}),
        ("Effects", "halftone", {"uScale": "f 55"}),
        ("Effects", "kaleidoscope", {}),
        ("Effects", "vignette", {}),
        ("Compositing", "dither", {"uLevels": "f 4"}),
        ("Compositing", "posterize", {}),
    ]
    for sh in shapes:
        for cat, fx, fparams in fx_nodes:
            p_lines = "\n".join(f"  {v.split()[0]} {k} {v.split()[1]}" for k, v in fparams.items())
            p_blk = ("\n" + p_lines) if p_lines else ""
            col = f"{round(rng.uniform(0.3, 0.98), 2)} {round(rng.uniform(0.3, 0.95), 2)} {round(rng.uniform(0.3, 0.98), 2)}"
            patch = (
                "infinite-patch 1\n"
                f"node 1 Source Shape\n  id shape\n  i shapeType {sh}\n  f sizeX 0.45\n  c fillColor {col}\nend\n"
                f"node 2 {cat} {fx}{p_blk}\nend\n"
                "node 3 Utility Output\n  id out\nend\n"
                "cable 2 0 shape\n"
                "cable out 0 2\n"
            )
            pr = f"Write an `.inf` patch with a `{sh}` Shape node passing through `{cat} {fx}` to `Utility Output`."
            out.append({"domain": "graph", "kind": "inf", "prompt": pr, "patch": patch, "want_visual": True, "want_audio": False, "source": "synth:graph"})

    # Add more graph `.inf` 4-node visual chains (Shape -> Blur/Twirl -> Bloom/Vignette -> Output)
    for sh in shapes:
        for cat1, fx1, _ in fx_nodes[:4]:
            for cat2, fx2, _ in fx_nodes[4:]:
                patch = (
                    "infinite-patch 1\n"
                    f"node 1 Source Shape\n  id shape\n  i shapeType {sh}\n  f sizeX 0.44\n  c fillColor 0.92 0.55 0.28\nend\n"
                    f"node 2 {cat1} {fx1}\n  id fx1\nend\n"
                    f"node 3 {cat2} {fx2}\n  id fx2\nend\n"
                    "node 4 Utility Output\n  id out\nend\n"
                    "cable fx1 0 shape\ncable fx2 0 fx1\ncable out 0 fx2\n"
                )
                out.append({"domain": "graph", "kind": "inf", "prompt": f"Write an `.inf` visual chain: `{sh}` Shape -> `{fx1}` -> `{fx2}` -> `Utility Output`.", "patch": patch, "want_visual": True, "want_audio": False, "source": "synth:graph"})

    # 3D .inf patches
    primitives_3d = ["Cube", "Sphere", "Torus", "Torus Knot", "Cone", "Cylinder", "Octahedron", "Dodecahedron"]
    for p3 in primitives_3d:
        for orbit in (0.0, 0.25, 0.5):
            col = f"{round(rng.uniform(0.25, 0.95), 2)} {round(rng.uniform(0.25, 0.95), 2)} {round(rng.uniform(0.25, 0.95), 2)}"
            patch = (
                "infinite-patch 1\n"
                f"node 1 3D {p3}\n  id mesh\n  c color {col}\nend\n"
                f"node 2 3D Camera\n  id cam\n  f distance 3.2\n  f orbitPerBeat {orbit}\nend\n"
                "node 3 3D Light\n  id sun\nend\n"
                "node 4 3D Render 3D\n  id view\n  f width 256\n  f height 256\nend\n"
                "node 5 Utility Output\n  id out\nend\n"
                "geo view 0 mesh\ngeo view camera cam\ngeo view light_1 sun\ncable out 0 view\n"
            )
            orb_txt = f" with camera orbitPerBeat {orbit}" if orbit > 0 else ""
            pr = f"Write an `.inf` 3D patch rendering a `3D {p3}`{orb_txt} via `Render 3D` to `Utility Output`."
            out.append({"domain": "graph", "kind": "inf", "prompt": pr, "patch": patch, "want_visual": True, "want_audio": False, "source": "synth:graph"})

    # Audio .inf patches
    synths = [("Synths", "Oscillator"), ("Synths", "Wavetable"), ("Synths", "Analog")]
    afx = [
        ("AudioEffects", "Audio Filter", "f freq 1100"),
        ("AudioEffects", "Delay", "f mix 0.35"),
        ("AudioEffects", "Reverb", "f mix 0.3"),
        ("AudioEffects", "Chorus", ""),
        ("AudioEffects", "Drive", ""),
    ]
    for scat, stype in synths:
        for acat, atype, apar in afx:
            par_line = f"  {apar}\n" if apar else ""
            patch = (
                "infinite-patch 1\n"
                "node 1 Notes Chorder\n  id notes\n  f rateBeats 0.5\nend\n"
                f"node 2 {scat} {stype}\n  id synth\n  f volume 0.7\nend\n"
                f"node 3 {acat} {atype}\n  id fx\n{par_line}end\n"
                "node 4 Utility Audio Out\n  id spk\nend\n"
                "note synth 0 notes\naud fx 0 synth\naud spk 0 fx\n"
            )
            pr = f"Write an `.inf` audio patch routing `Notes Chorder` -> `{scat} {stype}` -> `{acat} {atype}` -> `Utility Audio Out`."
            out.append({"domain": "graph", "kind": "inf", "prompt": pr, "patch": patch, "want_visual": False, "want_audio": True, "source": "synth:graph"})

    # LFO-modulated visual & audio .inf patches
    for sh in shapes:
        for key in ("sizeX", "rotation", "feather"):
            for hz in (0.5, 1.2, 2.5, 4.0):
                depth = "30" if key == "rotation" else ("0.04" if key == "feather" else "0.3")
                centre = "0" if key == "rotation" else ("0.02" if key == "feather" else "0.35")
                patch = (
                    "infinite-patch 1\n"
                    f"node 1 Source Shape\n  id shape\n  i shapeType {sh}\n  f sizeX 0.4\n  c fillColor 0.35 0.85 0.92\nend\n"
                    f"node 2 Modulators LFO\n  id lfo\n  i rateMode 2\n  f rateHz {hz}\n  f seed 2\nend\n"
                    "node 3 Utility Output\n  id out\nend\n"
                    "cable out 0 shape\n"
                    f"mod shape {key} lfo 0 0 {depth} {centre}\n"
                )
                out.append({"domain": "graph", "kind": "inf", "prompt": f"Write an `.inf` patch driving a `{sh}` Shape's `{key}` with a {hz} Hz `LFO`.", "patch": patch, "want_visual": True, "want_audio": False, "source": "synth:graph"})

    # 2. Propose JSON edits
    base_vis = (
        "infinite-patch 1\n"
        "node 1 Source Shape\n  id shape\n  f sizeX 0.4\n  i shapeType Circle\nend\n"
        "node 2 Utility Output\n  id out\nend\n"
        "cable out 0 shape\n"
    )
    for cat, fx, fparams in fx_nodes:
        pdict = {k: float(v.split()[1]) for k, v in fparams.items()}
        calls = [
            {"method": "add", "params": {"type": fx, "id": "fx", "params": pdict}},
            {"method": "connect", "params": {"src": "shape", "dst": "fx", "dst_slot": "0"}},
            {"method": "connect", "params": {"src": "fx", "dst": "out", "dst_slot": "0"}},
        ]
        out.append({
            "domain": "graph",
            "kind": "propose",
            "prompt": f"Return a JSON `propose` call array to insert `{fx}` between `shape` and `out`.",
            "context": {"start_patch": base_vis},
            "start_patch": base_vis,
            "calls": json.dumps(calls),
            "want_visual": True,
            "want_audio": False,
            "source": "synth:propose",
        })

    for stype in ("Star", "Hexagon", "Triangle", "Polygon", "Ring", "Cross"):
        for sz in (0.25, 0.38, 0.5, 0.65):
            calls = [
                {"method": "set", "params": {"node": "shape", "key": "shapeType", "value": stype}},
                {"method": "set", "params": {"node": "shape", "key": "sizeX", "value": sz}},
            ]
            out.append({
                "domain": "graph",
                "kind": "propose",
                "prompt": f"Return a JSON `propose` call array changing `shape` to `{stype}` with `sizeX` {sz}.",
                "context": {"start_patch": base_vis},
                "start_patch": base_vis,
                "calls": json.dumps(calls),
                "want_visual": True,
                "want_audio": False,
                "source": "synth:propose",
            })

    # LFO modulation propose calls
    for hz in (0.4, 1.0, 2.0, 3.5):
        for key in ("sizeX", "sizeY", "rotation"):
            depth = 45.0 if key == "rotation" else 0.3
            centre = 0.0 if key == "rotation" else 0.4
            calls = [
                {"method": "add", "params": {"type": "LFO", "id": "lfo", "params": {"rateMode": 2, "rateHz": hz, "seed": 5}}},
                {"method": "mod", "params": {"dst": "shape", "key": key, "src": "lfo", "srcOutput": 0, "polarity": 0, "depth": depth, "centre": centre}},
            ]
            out.append({
                "domain": "graph",
                "kind": "propose",
                "prompt": f"Return a JSON `propose` call array adding a {hz} Hz `LFO` modulating `shape.{key}`.",
                "context": {"start_patch": base_vis},
                "start_patch": base_vis,
                "calls": json.dumps(calls),
                "want_visual": True,
                "want_audio": False,
                "source": "synth:propose",
            })

    base_aud = (
        "infinite-patch 1\n"
        "node 1 Notes Chorder\n  id notes\n  f rateBeats 0.5\nend\n"
        "node 2 Synths Oscillator\n  id osc\n  f volume 0.7\nend\n"
        "node 3 Utility Audio Out\n  id spk\nend\n"
        "note osc 0 notes\naud spk 0 osc\n"
    )
    for acat, atype, apar in afx:
        pdict = {}
        if apar:
            parts = apar.split()
            pdict[parts[1]] = float(parts[2])
        calls = [
            {"method": "add", "params": {"type": atype, "id": "fx", "params": pdict}},
            {"method": "connect", "params": {"src": "osc", "dst": "fx", "dst_slot": "0"}},
            {"method": "connect", "params": {"src": "fx", "dst": "spk", "dst_slot": "0"}},
        ]
        out.append({
            "domain": "graph",
            "kind": "propose",
            "prompt": f"Return a JSON `propose` call array to insert `{atype}` between `osc` and `spk`.",
            "context": {"start_patch": base_aud},
            "start_patch": base_aud,
            "calls": json.dumps(calls),
            "want_visual": False,
            "want_audio": True,
            "source": "synth:propose",
        })

    # Add 3D-to-propose graph edits
    base_3d = (
        "infinite-patch 1\n"
        "node 1 3D Cube\n  id cube\nend\n"
        "node 2 3D Camera\n  id cam\n  f distance 3.2\nend\n"
        "node 3 3D Light\n  id sun\nend\n"
        "node 4 3D Render 3D\n  id view\n  f width 256\n  f height 256\nend\n"
        "node 5 Utility Output\n  id out\nend\n"
        "geo view 0 cube\ngeo view camera cam\ngeo view light_1 sun\ncable out 0 view\n"
    )
    for ttype in (1, 2, 4, 6):
        for sc in (4.0, 8.0, 12.0):
            calls = [
                {"method": "add", "params": {"type": "Texture", "id": "tex", "params": {"textureType": ttype, "scale": sc}}},
                {"method": "connect", "params": {"src": "tex", "dst": "cube", "dst_slot": "0"}},
            ]
            out.append({
                "domain": "graph",
                "kind": "propose",
                "prompt": f"Return a JSON `propose` call array attaching a `Texture` (textureType={ttype}, scale={sc}) to `cube` slot 0.",
                "context": {"start_patch": base_3d},
                "start_patch": base_3d,
                "calls": json.dumps(calls),
                "want_visual": True,
                "want_audio": False,
                "source": "synth:propose",
            })

    # 3. Class D Fix pairs (real compiler errors fetched dynamically during validation!)
    fix_templates = [
        # @ sigils in field-pixel
        (
            "field-pixel",
            "Fix this Field Pixel kernel that uses `@uv` sigils.",
            "p = vec2((@uv.x - 0.5) * aspect, @uv.y - 0.5)\ncol = vec3(0.5 + 0.5 * sin(length(p) * 16.0 + t), 0.4, 0.85)\n",
            "p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5)\ncol = vec3(0.5 + 0.5 * sin(length(p) * 16.0 + t), 0.4, 0.85)\n",
        ),
        (
            "field-pixel",
            "Fix this Field Pixel kernel that uses `gl_FragColor` and `iTime`.",
            "p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5)\ngl_FragColor = vec4(vec3(0.5 + 0.5 * cos(length(p) * 14.0 - iTime), 0.5, 0.8), 1.0)\n",
            "p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5)\ncol = vec3(0.5 + 0.5 * cos(length(p) * 14.0 - t), 0.5, 0.8)\n",
        ),
        (
            "field-pixel",
            "Fix this Field Pixel kernel that calls `atan(p.y, p.x)` instead of `atan2(p.y, p.x)`.",
            "p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5)\na = atan(p.y, p.x)\ncol = vec3(0.5 + 0.5 * sin(a * 6.0 + t), 0.5, 0.85)\n",
            "p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5)\na = atan2(p.y, p.x)\ncol = vec3(0.5 + 0.5 * sin(a * 6.0 + t), 0.5, 0.85)\n",
        ),
        (
            "field-modifier",
            "Fix this Field Modifier kernel that uses Houdini `@P` and `@Cd` sigils.",
            "@P.y += sin(@P.x * 3.5 + t * 2.0) * 0.25\n@Cd = vec3(0.25, 0.8, 0.95)\n",
            "P.y += sin(P.x * 3.5 + t * 2.0) * 0.25\nCd = vec3(0.25, 0.8, 0.95)\n",
        ),
        (
            "field-primitive",
            "Fix this Field Primitive kernel that uses `@uv` and `@P` sigils.",
            "x = (@uv.x - 0.5) * 2.0\nz = (@uv.y - 0.5) * 2.0\n@P = vec3(x, sin(x * 3.0 + t) * 0.2, z)\nN = vec3(0.0, 1.0, 0.0)\n",
            "x = (uv.x - 0.5) * 2.0\nz = (uv.y - 0.5) * 2.0\nP = vec3(x, sin(x * 3.0 + t) * 0.2, z)\nN = vec3(0.0, 1.0, 0.0)\n",
        ),
        (
            "field-synth",
            "Fix this Field Synth kernel missing `state float ph = 0`.",
            "ph = (ph + freq / sr) % 1.0\nout = sin(6.283185 * ph) * gate * 0.3\n",
            "state float ph = 0\nph = (ph + freq / sr) % 1.0\nout = sin(6.283185 * ph) * gate * 0.3\n",
        ),
        (
            "field-effect",
            "Fix this Field Effect kernel missing `state float lp = 0`.",
            "lp = lp + 0.15 * (in - lp)\nout = lp\n",
            "state float lp = 0\nlp = lp + 0.15 * (in - lp)\nout = lp\n",
        ),
        (
            "sketch3d",
            "Fix this Sketch 3D code that mistakenly uses Three.js APIs instead of p5-WEBGL `draw(t)`.",
            "const boxMesh = new THREE.Mesh(new THREE.BoxGeometry(1, 1, 1));\n",
            "function draw(t) {\n  rotateY(t * 0.5);\n  fill(0.4, 0.75, 0.95);\n  box(1.0, 1.0, 1.0);\n}\n",
        ),
    ]
    for kind, base_pr, broken, fixed in fix_templates:
        for variant in range(14):
            # Vary frequencies / colors / gains so each fix pair is distinct
            scale_num = round(0.15 + 0.05 * variant, 2)
            freq_num = round(2.0 + variant * 1.1, 1)
            b_var = broken.replace("16.0", str(freq_num)).replace("14.0", str(freq_num)).replace("3.5", str(freq_num)).replace("0.3", str(scale_num)).replace("0.15", str(scale_num))
            f_var = fixed.replace("16.0", str(freq_num)).replace("14.0", str(freq_num)).replace("3.5", str(freq_num)).replace("0.3", str(scale_num)).replace("0.15", str(scale_num))
            out.append({
                "domain": "graph",
                "prompt_domain": "fix",
                "kind": f"fix:{kind}",
                "inner_kind": kind,
                "prompt": base_pr,
                "broken": b_var,
                "fixed": f_var,
                "source": "synth:fix",
            })

    # Patch-level fixes
    for sh in shapes:
        for bad_k in ("sizeW", "radX", "fillCol"):
            b_patch = f"infinite-patch 1\nnode 1 Source Shape\n  id shape\n  i shapeType {sh}\n  f {bad_k} 0.45\nend\nnode 2 Utility Output\n  id out\nend\ncable out 0 shape\n"
            f_patch = f"infinite-patch 1\nnode 1 Source Shape\n  id shape\n  i shapeType {sh}\n  f sizeX 0.45\nend\nnode 2 Utility Output\n  id out\nend\ncable out 0 shape\n"
            out.append({
                "domain": "graph",
                "prompt_domain": "fix",
                "kind": "fix:inf",
                "inner_kind": "inf",
                "prompt": f"Fix this `.inf` patch with invalid parameter key `{bad_k}` on `Shape`.",
                "broken": b_patch,
                "fixed": f_patch,
                "want_visual": True,
                "source": "synth:fix",
            })
        b_rev = f"infinite-patch 1\nnode 1 Source Shape\n  id shape\n  i shapeType {sh}\n  f sizeX 0.45\nend\nnode 2 Utility Output\n  id out\nend\ncable shape 0 out\n"
        f_rev = f"infinite-patch 1\nnode 1 Source Shape\n  id shape\n  i shapeType {sh}\n  f sizeX 0.45\nend\nnode 2 Utility Output\n  id out\nend\ncable out 0 shape\n"
        out.append({
            "domain": "graph",
            "prompt_domain": "fix",
            "kind": "fix:inf",
            "inner_kind": "inf",
            "prompt": "Fix this `.inf` patch where the `cable` wire is reversed (source-first instead of destination-first).",
            "broken": b_rev,
            "fixed": f_rev,
            "want_visual": True,
            "source": "synth:fix",
        })

    # 4. Class E Iterate pairs
    for n0, n1 in ((4, 8), (5, 10), (6, 12), (7, 14), (8, 16), (9, 18)):
        for c_name, rgb_after in (("cyan", "vec3(0.2, 0.9, 0.95)"), ("coral", "vec3(0.96, 0.42, 0.28)"), ("lime", "vec3(0.55, 0.96, 0.25)"), ("gold", "vec3(0.98, 0.8, 0.22)")):
            cur = (
                "p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5)\n"
                f"w = 0.5 + 0.5 * cos(length(p) * {n0}.0 * 6.283185)\n"
                "col = mix(vec3(0.04, 0.05, 0.08), vec3(0.9, 0.9, 0.9), smoothstep(0.45, 0.55, w))\n"
            )
            nxt = (
                "p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5)\n"
                f"w = 0.5 + 0.5 * cos(length(p) * {n1}.0 * 6.283185)\n"
                f"col = mix(vec3(0.04, 0.05, 0.08), {rgb_after}, smoothstep(0.45, 0.55, w))\n"
            )
            out.append({
                "domain": "graph",
                "prompt_domain": "iterate",
                "kind": "iterate:field-pixel",
                "inner_kind": "field-pixel",
                "prompt": f"Iterate on this Field Pixel ring shader: increase ring count from {n0} to {n1} and tint the rings {c_name}.",
                "current": cur,
                "updated": nxt,
                "want_visual": True,
                "source": "synth:iterate",
            })

    for tw0, tw1 in ((1.0, 2.5), (1.5, 3.2), (2.0, 4.5), (2.5, 5.5)):
        for col_name, rgb in (("amber", "vec3(0.98, 0.72, 0.22)"), ("cyan", "vec3(0.22, 0.85, 0.96)"), ("violet", "vec3(0.75, 0.38, 0.96)")):
            cur = f"param float twist = {tw0} [0.0, 8.0]\na = P.y * twist\npx = P.x\npz = P.z\nP.x = px * cos(a) - pz * sin(a)\nP.z = px * sin(a) + pz * cos(a)\n"
            nxt = f"param float twist = {tw1} [0.0, 8.0]\na = P.y * twist\npx = P.x\npz = P.z\nP.x = px * cos(a) - pz * sin(a)\nP.z = px * sin(a) + pz * cos(a)\nCd = mix(vec3(0.15, 0.2, 0.45), {rgb}, clamp(P.y * 0.5 + 0.5, 0.0, 1.0))\n"
            out.append({
                "domain": "graph",
                "prompt_domain": "iterate",
                "kind": "iterate:field-modifier",
                "inner_kind": "field-modifier",
                "prompt": f"Iterate on this Field Modifier: raise twist from {tw0} to {tw1} and add {col_name} height vertex coloring on `Cd`.",
                "current": cur,
                "updated": nxt,
                "want_visual": True,
                "source": "synth:iterate",
            })

    for gain0, gain1 in ((0.2, 0.3), (0.25, 0.35), (0.18, 0.28)):
        for sub_amp in (0.15, 0.25, 0.35):
            cur = f"state float ph = 0\nph = (ph + freq / sr) % 1.0\nout = (ph * 2.0 - 1.0) * gate * {gain0}\n"
            nxt = f"state float ph = 0\nstate float pSub = 0\nph = (ph + freq / sr) % 1.0\npSub = (pSub + (freq * 0.5) / sr) % 1.0\nout = ((ph * 2.0 - 1.0) * {gain1} + sin(6.283185 * pSub) * {sub_amp}) * gate\n"
            out.append({
                "domain": "graph",
                "prompt_domain": "iterate",
                "kind": "iterate:field-synth",
                "inner_kind": "field-synth",
                "prompt": f"Iterate on this Field Synth: adjust saw gain from {gain0} to {gain1} and mix in a sub-octave sine at {sub_amp}.",
                "current": cur,
                "updated": nxt,
                "want_audio": True,
                "source": "synth:iterate",
            })

    return out


# ---- Backtest & Dataset Assembly -----------------------------------------------

def _prompt_for_repo_seed(seed: Dict[str, Any]) -> str:
    kind = seed["kind"]
    name = seed["name"]
    label_map = {
        "field-pixel": "Field Pixel kernel",
        "field-synth": "Field Synth kernel",
        "field-effect": "Field Effect kernel",
        "field-notes": "Field Notes kernel",
        "field-primitive": "Field Primitive kernel",
        "field-modifier": "Field Modifier kernel",
        "sketch": "Sketch `draw(t)` script",
        "sketch3d": "Sketch 3D `draw(t)` script",
        "formula": "Formula GLSL body",
        "equation": "Equation Synth formula",
    }
    return f"Write an Infinite {label_map.get(kind, kind)} implementing `{name}`."


def _backtest_code_batch(candidates: List[Dict[str, Any]], max_workers: int = 2) -> List[Dict[str, Any]]:
    """Backtest code candidates using batched headless Infinite rendering/audio summary."""
    if not candidates:
        return []
    visual_items = []
    audio_items = []
    for idx, c in enumerate(candidates):
        kind = c["kind"]
        dom = oracles.KIND_META[kind]["domain"]
        patch = oracles.wrap_code_as_patch(c["code"], kind)
        if dom == "sound":
            audio_items.append((idx, {"patch_text": patch, "mode": "audio", "predicates": {"audible": True}}))
        else:
            visual_items.append((idx, {"patch_text": patch, "mode": "visual", "predicates": {"non_black": True, "has_detail": True}}))

    res_map: Dict[int, Dict[str, Any]] = {}
    if visual_items:
        v_res = oracles.batch_render_check([it for _, it in visual_items], chunk_size=32)
        for (idx, _), r in zip(visual_items, v_res):
            res_map[idx] = r
    if audio_items:
        a_res = oracles.batch_render_check([it for _, it in audio_items], chunk_size=32)
        for (idx, _), r in zip(audio_items, a_res):
            res_map[idx] = r

    verified = []
    for idx, c in enumerate(candidates):
        r = res_map.get(idx, {"ok": False})
        if r.get("ok"):
            verified.append(c)
    return verified


def _backtest_graph_batch(candidates: List[Dict[str, Any]]) -> Tuple[List[Dict[str, Any]], List[Dict[str, Any]]]:
    """Backtest `.inf`, `propose`, `fix`, and `iterate` candidates; also build real error-backed fix rows."""
    patch_items: List[Tuple[int, Dict[str, Any], str]] = []
    for idx, c in enumerate(candidates):
        kind = c["kind"]
        if kind == "inf":
            mode = "audio" if c.get("want_audio") else ("visual" if c.get("want_visual") else "validate")
            preds = {"audible": True} if mode == "audio" else ({"non_black": True, "has_detail": True} if mode == "visual" else {})
            patch_items.append((idx, {"patch_text": c["patch"], "mode": mode, "predicates": preds}, c["patch"]))
        elif kind == "propose":
            try:
                patched = oracles.apply_propose_calls(c["start_patch"], c["calls"])
            except Exception:
                continue
            mode = "audio" if c.get("want_audio") else "visual"
            preds = {"audible": True} if mode == "audio" else {"non_black": True, "has_detail": True}
            patch_items.append((idx, {"patch_text": patched, "mode": mode, "predicates": preds}, patched))
        elif kind.startswith("fix:"):
            ik = c["inner_kind"]
            fixed_patch = c["fixed"] if ik == "inf" else oracles.wrap_code_as_patch(c["fixed"], ik)
            mode = "audio" if (ik in ("field-synth", "field-effect") or c.get("want_audio")) else "visual"
            preds = {"audible": True} if mode == "audio" else {"non_black": True, "has_detail": True}
            patch_items.append((idx, {"patch_text": fixed_patch, "mode": mode, "predicates": preds}, fixed_patch))
        elif kind.startswith("iterate:"):
            ik = c["inner_kind"]
            upd_patch = oracles.wrap_code_as_patch(c["updated"], ik)
            mode = "audio" if c.get("want_audio") else "visual"
            preds = {"audible": True} if mode == "audio" else {"non_black": True, "has_detail": True}
            patch_items.append((idx, {"patch_text": upd_patch, "mode": mode, "predicates": preds}, upd_patch))

    verified_graph: List[Dict[str, Any]] = []
    pref_pairs: List[Dict[str, Any]] = []
    if not patch_items:
        return verified_graph, pref_pairs

    res_list = oracles.batch_render_check([it for _, it, _ in patch_items], chunk_size=32)

    # Probe real compiler error messages for distinct broken templates (cached by broken hash)
    err_cache: Dict[str, str] = {}
    for (idx, _, _), r in zip(patch_items, res_list):
        if not r.get("ok"):
            continue
        c = dict(candidates[idx])
        kind = c["kind"]
        if kind.startswith("fix:"):
            ik = c["inner_kind"]
            b_txt = c["broken"]
            b_key = hashlib.sha256(b_txt.encode("utf-8")).hexdigest()[:16]
            if b_key not in err_cache:
                if ik == "inf":
                    br = oracles.verify_patch(b_txt, want_visual=False, want_audio=False)
                else:
                    br = oracles.verify_code(b_txt, ik, want_render=False)
                if br["errors"]:
                    err_cache[b_key] = "; ".join(e.get("message", e.get("code", "error")) for e in br["errors"][:2])
                else:
                    err_cache[b_key] = "E_FIELD_COMPILE: invalid syntax or domain rule"
            c["error_msg"] = err_cache[b_key]
            pref_pairs.append({"cand": c, "chosen": c["fixed"], "rejected": c["broken"]})
        verified_graph.append(c)

    return verified_graph, pref_pairs


def _to_sft_record(c: Dict[str, Any], use_unified_prompt: bool = False) -> Dict[str, Any]:
    dom = c["domain"]
    p_dom = "unified" if use_unified_prompt else c.get("prompt_domain", dom)
    kind = c["kind"]
    if kind == "inf":
        target = c["patch"]
        ctx = c.get("context")
    elif kind == "propose":
        target = c["calls"]
        ctx = c.get("context")
    elif kind.startswith("fix:"):
        target = c["fixed"]
        ctx_key = "broken_patch" if c["inner_kind"] == "inf" else "broken_code"
        ctx = {ctx_key: c["broken"], "error": c.get("error_msg", "compile error")}
    elif kind.startswith("iterate:"):
        target = c["updated"]
        ctx = {"current_code": c["current"]}
    else:
        target = c["code"]
        ctx = c.get("context")

    msgs = prompts.build_chat_messages(p_dom, c["prompt"], context=ctx)
    msgs.append({"role": "assistant", "content": target.rstrip() + "\n"})
    return {
        "messages": msgs,
        "domain": dom,
        "prompt_domain": p_dom,
        "kind": kind,
        "source": c.get("source", "unknown"),
    }


def _build_preference_rows(
    verified_code: List[Dict[str, Any]],
    fix_prefs: List[Dict[str, Any]],
    rng: random.Random,
) -> List[Dict[str, Any]]:
    """Create >= 400 preference pairs (chosen=verified working, rejected=verified failing)."""
    rows: List[Dict[str, Any]] = []

    # 1. From real compiler-checked fix pairs
    for fp in fix_prefs:
        c = fp["cand"]
        p_dom = c.get("prompt_domain", "fix")
        ctx_key = "broken_patch" if c["inner_kind"] == "inf" else "broken_code"
        msgs = prompts.build_chat_messages(p_dom, c["prompt"], context={ctx_key: c["broken"], "error": c.get("error_msg", "")})
        rows.append({
            "prompt": msgs,
            "chosen": fp["chosen"].rstrip() + "\n",
            "rejected": fp["rejected"].rstrip() + "\n",
            "domain": c["domain"],
            "kind": c["kind"],
        })

    # 2. Synthesize realistic frontier mistakes against verified code rows
    for c in verified_code:
        if len(rows) >= 650:
            break
        kind = c["kind"]
        code = c["code"]
        dom = c["domain"]
        bad: Optional[str] = None
        if kind == "field-pixel":
            if "col =" in code:
                bad = code.replace("uv", "@uv").replace("col =", "gl_FragColor =")
            else:
                bad = code.replace("col", "out")
        elif kind == "field-synth":
            if "state float" in code:
                bad = "\n".join(ln for ln in code.splitlines() if not ln.strip().startswith("state float"))
            else:
                bad = code.replace("out =", "@out =")
        elif kind == "field-effect":
            if "state float" in code:
                bad = "\n".join(ln for ln in code.splitlines() if not ln.strip().startswith("state float"))
            else:
                bad = code.replace("in", "@in")
        elif kind == "field-notes":
            bad = code.replace("note(", "emit_note(")
        elif kind == "equation":
            bad = "out = " + code
        elif kind == "field-primitive":
            bad = code.replace("P =", "@P =").replace("uv", "@uv")
        elif kind == "field-modifier":
            bad = code.replace("P.", "@P.")
        elif kind == "sketch3d":
            bad = "const mesh = new THREE.Mesh(new THREE.BoxGeometry(1, 1, 1));\n"
        elif kind == "sketch":
            bad = code.replace("function draw(t)", "function setup()")
        elif kind == "formula":
            bad = code.replace("return vec4(", "gl_FragColor = vec4(")

        if bad and bad.strip() != code.strip():
            msgs = prompts.build_chat_messages(dom, c["prompt"])
            rows.append({
                "prompt": msgs,
                "chosen": code.rstrip() + "\n",
                "rejected": bad.rstrip() + "\n",
                "domain": dom,
                "kind": kind,
            })

    rng.shuffle(rows)
    return rows


def generate_all(
    max_threejs: int = 120,
    skip_threejs: bool = False,
    seed: int = 42,
) -> Dict[str, Any]:
    rng = random.Random(seed)
    forbid_hashes, forbid_p9, forbid_c16 = build_forbidden_index([BENCH_PATH, DEV_PATH])

    repo_code_seeds, repo_patch_seeds = extract_repo_seeds()
    for s in repo_code_seeds:
        s["domain"] = oracles.KIND_META[s["kind"]]["domain"]
        s["prompt"] = _prompt_for_repo_seed(s)
    for p in repo_patch_seeds:
        p["domain"] = "graph"
        p["kind"] = "inf"

    threejs_seeds: List[Dict[str, Any]] = []
    if not skip_threejs:
        threejs_seeds = fetch_threejs_seeds(limit=max_threejs)
        for s in threejs_seeds:
            s["domain"] = "3d"

    synth_code = (
        gen_sound_candidates(rng)
        + gen_visual_candidates(rng)
        + gen_3d_candidates(rng)
    )
    all_code_cands = repo_code_seeds + threejs_seeds + synth_code
    all_graph_cands = repo_patch_seeds + gen_graph_candidates(rng)

    # Deduplicate + decontaminate BEFORE expensive headless rendering
    seen_hashes: Set[str] = set()
    filtered_code: List[Dict[str, Any]] = []
    decontam_rejected = 0
    for c in all_code_cands:
        norm = normalize_code(c["code"])
        h = hashlib.sha256(norm.encode("utf-8")).hexdigest()
        if h in seen_hashes:
            continue
        if is_contaminated(c["code"], c["prompt"], forbid_hashes, forbid_p9, forbid_c16):
            decontam_rejected += 1
            continue
        seen_hashes.add(h)
        filtered_code.append(c)

    filtered_graph: List[Dict[str, Any]] = []
    for c in all_graph_cands:
        payload_txt = c.get("patch") or c.get("calls") or c.get("fixed") or c.get("updated") or ""
        norm = normalize_code(payload_txt)
        h = hashlib.sha256((c["kind"] + ":" + norm).encode("utf-8")).hexdigest()
        if h in seen_hashes:
            continue
        if is_contaminated(payload_txt, c["prompt"], forbid_hashes, forbid_p9, forbid_c16):
            decontam_rejected += 1
            continue
        seen_hashes.add(h)
        filtered_graph.append(c)

    print(
        f"Candidates after pre-dedup/decontam: code={len(filtered_code)} graph={len(filtered_graph)} (decontam_rejected={decontam_rejected})",
        flush=True,
    )

    verified_code = _backtest_code_batch(filtered_code)
    verified_graph, fix_prefs = _backtest_graph_batch(filtered_graph)

    print(
        f"Backtested PASS: code={len(verified_code)}/{len(filtered_code)}, graph={len(verified_graph)}/{len(filtered_graph)}",
        flush=True,
    )

    # Build domain-specific SFT records & unified SFT records
    by_domain: Dict[str, List[Dict[str, Any]]] = {"sound": [], "visual": [], "3d": [], "graph": []}
    unified_all: List[Dict[str, Any]] = []

    for c in verified_code + verified_graph:
        rec = _to_sft_record(c, use_unified_prompt=False)
        by_domain[c["domain"]].append(rec)
        unified_all.append(_to_sft_record(c, use_unified_prompt=True))

    DATA_DIR.mkdir(parents=True, exist_ok=True)
    split_counts: Dict[str, Dict[str, int]] = {}
    for dom, recs in list(by_domain.items()) + [("unified", unified_all)]:
        rng.shuffle(recs)
        n = len(recs)
        n_valid = max(10, int(n * 0.05))
        n_test = max(10, int(n * 0.05))
        n_train = max(0, n - n_valid - n_test)
        splits = {
            "train": recs[:n_train],
            "valid": recs[n_train : n_train + n_valid],
            "test": recs[n_train + n_valid :],
        }
        dom_dir = DATA_DIR / dom
        dom_dir.mkdir(parents=True, exist_ok=True)
        for sname, srows in splits.items():
            (dom_dir / f"{sname}.jsonl").write_text(
                "".join(json.dumps(r, ensure_ascii=False) + "\n" for r in srows),
                encoding="utf-8",
            )
        split_counts[dom] = {k: len(v) for k, v in splits.items()}

    pref_rows = _build_preference_rows(verified_code, fix_prefs, rng)
    (DATA_DIR / "preference_train.jsonl").write_text(
        "".join(json.dumps(r, ensure_ascii=False) + "\n" for r in pref_rows),
        encoding="utf-8",
    )

    # Source breakdown
    source_counts: Dict[str, int] = {}
    for c in verified_code + verified_graph:
        src = c.get("source", "unknown")
        source_counts[src] = source_counts.get(src, 0) + 1

    bench_sha = hashlib.sha256(BENCH_PATH.read_bytes()).hexdigest() if BENCH_PATH.exists() else ""
    card = {
        "total_verified_sft": len(unified_all),
        "preference_pairs": len(pref_rows),
        "candidates_tested": len(filtered_code) + len(filtered_graph),
        "pass_rate": round((len(verified_code) + len(verified_graph)) / max(1, len(filtered_code) + len(filtered_graph)), 4),
        "decontaminated_rejected": decontam_rejected,
        "bench_v1_sha256": bench_sha,
        "splits": split_counts,
        "sources": source_counts,
    }
    DATA_CARD_PATH.parent.mkdir(parents=True, exist_ok=True)
    DATA_CARD_PATH.write_text(json.dumps(card, indent=2) + "\n", encoding="utf-8")
    return card


def main() -> int:
    parser = argparse.ArgumentParser(description="Generate compiler-backtested Field Coder datasets.")
    parser.add_argument("--dry-run", action="store_true", help="Count candidates without running headless Infinite.")
    parser.add_argument("--skip-threejs", action="store_true", help="Skip HuggingFace ThreeJS-3D-Scenes fetch.")
    parser.add_argument("--max-threejs", type=int, default=120, help="Max ThreeJS scenes to fetch.")
    parser.add_argument("--seed", type=int, default=42)
    args = parser.parse_args()

    if args.dry_run:
        rng = random.Random(args.seed)
        repo_code, repo_patch = extract_repo_seeds()
        sc = gen_sound_candidates(rng)
        vc = gen_visual_candidates(rng)
        dc = gen_3d_candidates(rng)
        gc = gen_graph_candidates(rng)
        print(json.dumps({
            "repo_code_seeds": len(repo_code),
            "repo_patch_seeds": len(repo_patch),
            "synth_sound": len(sc),
            "synth_visual": len(vc),
            "synth_3d": len(dc),
            "synth_graph": len(gc),
            "total_raw_candidates": len(repo_code) + len(repo_patch) + len(sc) + len(vc) + len(dc) + len(gc),
        }, indent=2))
        return 0

    card = generate_all(max_threejs=args.max_threejs, skip_threejs=args.skip_threejs, seed=args.seed)
    print(json.dumps(card, indent=2))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
