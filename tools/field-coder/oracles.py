"""Headless Infinite compiler & render/audio oracles for Field Coder."""

from __future__ import annotations

import copy
import json
import math
import os
import re
import contextvars
import subprocess
import tempfile
import time
from pathlib import Path
from typing import Any, Dict, List, Optional, Sequence, Tuple, Union

# In-loop fast check (plan Block 1): skip the separate --validate launch when a
# render or audio run follows (both report the same compile errors), and render
# one early frame. Grading leaves this off, so pass/fail stays comparable.
# A ContextVar so concurrent server requests don't leak the setting.
FAST_CHECK: "contextvars.ContextVar[bool]" = contextvars.ContextVar("fc_fast_check", default=False)
FAST_FRAME_TIMES = "0.2"

REPO_ROOT = Path(__file__).resolve().parents[2]
_CANDIDATE_BINS = (
    os.environ.get("INFINITE_BIN", ""),
    str(REPO_ROOT / "build-dev" / "Infinite.app" / "Contents" / "MacOS" / "Infinite"),
    str(REPO_ROOT / "build" / "Infinite.app" / "Contents" / "MacOS" / "Infinite"),
    str(Path.home() / "Desktop" / "Infinite.app" / "Contents" / "MacOS" / "Infinite"),
    "/Applications/Infinite.app/Contents/MacOS/Infinite",
)
DEFAULT_BIN = next((p for p in _CANDIDATE_BINS if p and os.path.exists(p)), _CANDIDATE_BINS[-1])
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

KIND_META: Dict[str, Dict[str, str]] = {
    "field-pixel": {"category": "Source", "type": "FieldPixel", "key": "code", "ext": ".field", "domain": "visual"},
    "field-synth": {"category": "Synths", "type": "Field Synth", "key": "code", "ext": ".synth.field", "domain": "sound"},
    "field-effect": {"category": "AudioEffects", "type": "Field Effect", "key": "code", "ext": ".effect.field", "domain": "sound"},
    "field-notes": {"category": "Notes", "type": "Field Notes", "key": "code", "ext": ".notes.field", "domain": "sound"},
    "field-primitive": {"category": "3D", "type": "Field Primitive", "key": "code", "ext": ".primitive.field", "domain": "3d"},
    "field-modifier": {"category": "3D", "type": "Field Modifier", "key": "code", "ext": ".modifier.field", "domain": "3d"},
    "spectral-field": {"category": "AudioEffects", "type": "Spectral Field", "key": "code", "ext": ".spectral.field", "domain": "sound"},
    "field-graph": {"category": "Utility", "type": "Field Graph", "key": "code", "ext": ".graph.field", "domain": "graph"},
    "sketch": {"category": "Source", "type": "Sketch", "key": "code", "ext": ".sketch.js", "domain": "visual"},
    "sketch3d": {"category": "3D", "type": "Sketch 3D", "key": "code", "ext": ".sketch3d.js", "domain": "3d"},
    "shadertoy": {"category": "Source", "type": "Shadertoy", "key": "stImage", "ext": ".glsl", "domain": "visual"},
    "formula": {"category": "Source", "type": "Formula", "key": "formula", "ext": ".formula", "domain": "visual"},
    "equation": {"category": "Synths", "type": "Equation Synth", "key": "formula", "ext": ".equation", "domain": "sound"},
}

CLI_CODE_CHECK_KINDS = {
    "field-pixel",
    "field-synth",
    "field-modifier",
    "field-primitive",
    "sketch",
    "sketch3d",
    "shadertoy",
    "formula",
    "equation",
}

_SCHEMA_CACHE: Optional[Dict[str, Dict[str, Any]]] = None
_SCHEMA_LOWER: Dict[str, str] = {}


def _load_schema() -> Dict[str, Dict[str, Any]]:
    global _SCHEMA_CACHE, _SCHEMA_LOWER
    if _SCHEMA_CACHE is not None:
        return _SCHEMA_CACHE
    schema: Dict[str, Dict[str, Any]] = {}
    lower_map: Dict[str, str] = {}
    if not DESCRIBE_JSON.exists() and os.path.exists(DEFAULT_BIN):
        # The node registry lives under build/, which a disk clean removes: ask the app again (~70 s) instead of
        # grading every `add` call as an unknown node.
        DESCRIBE_JSON.parent.mkdir(parents=True, exist_ok=True)
        subprocess.run([DEFAULT_BIN, "--describe", "--json", str(DESCRIBE_JSON)], capture_output=True, timeout=300)
    if DESCRIBE_JSON.exists():
        try:
            data = json.loads(DESCRIBE_JSON.read_text(encoding="utf-8"))
            for t in data.get("types", []):
                params = {p["key"]: p["tag"] for p in t.get("params", [])}
                inputs = {i["name"]: i for i in t.get("inputs", [])}
                inputs_by_slot = {str(i["slot"]): i for i in t.get("inputs", [])}
                outputs = {str(o["output"]): o for o in t.get("outputs", [])}
                schema[t["type"]] = {
                    "category": t["category"],
                    "params": params,
                    "inputs": inputs,
                    "inputs_by_slot": inputs_by_slot,
                    "outputs": outputs,
                }
                lower_map[t["type"].lower()] = t["type"]
        except Exception:
            schema = {}
            lower_map = {}
    _SCHEMA_CACHE = schema
    _SCHEMA_LOWER = lower_map
    return schema


def escape_inf_str(value: str) -> str:
    """Escape a multiline string for `.inf` `s <key> ...` lines."""
    return value.replace("\\", "\\\\").replace("\r", "").replace("\n", "\\n")


def unescape_inf_str(value: str) -> str:
    """Unescape an `.inf` `s <key> ...` value."""
    out: List[str] = []
    i = 0
    while i < len(value):
        if value[i] == "\\" and i + 1 < len(value):
            nxt = value[i + 1]
            if nxt == "n":
                out.append("\n")
                i += 2
                continue
            if nxt == "\\":
                out.append("\\")
                i += 2
                continue
        out.append(value[i])
        i += 1
    return "".join(out)


def wrap_code_as_patch(code: str, kind: str) -> str:
    """Wrap any of the 11 Infinite code kinds into a minimal valid `.inf` patch."""
    if kind not in KIND_META:
        raise ValueError(f"Unknown code kind {kind!r}; expected one of {sorted(KIND_META)}")
    esc = escape_inf_str(code.rstrip("\n"))

    if kind == "field-pixel":
        return (
            "infinite-patch 1\n"
            "node 1 Source FieldPixel\n"
            "  id src\n"
            "  f width 256\n"
            "  f height 256\n"
            f"  s code {esc}\n"
            "end\n"
            "node 2 Utility Output\n"
            "  id out\n"
            "end\n"
            "cable out 0 src\n"
        )
    if kind == "sketch":
        return (
            "infinite-patch 1\n"
            "node 1 Source Sketch\n"
            "  id src\n"
            "  f width 256\n"
            "  f height 256\n"
            f"  s code {esc}\n"
            "end\n"
            "node 2 Utility Output\n"
            "  id out\n"
            "end\n"
            "cable out 0 src\n"
        )
    if kind == "formula":
        return (
            "infinite-patch 1\n"
            "node 1 Source Formula\n"
            "  id src\n"
            "  i mode 0\n"
            "  f width 256\n"
            "  f height 256\n"
            f"  s formula {esc}\n"
            "end\n"
            "node 2 Utility Output\n"
            "  id out\n"
            "end\n"
            "cable out 0 src\n"
        )
    if kind == "shadertoy":
        return (
            "infinite-patch 1\n"
            "node 1 Source Shadertoy\n"
            "  id src\n"
            "  i mode 1\n"
            "  f width 256\n"
            "  f height 256\n"
            f"  s stImage {esc}\n"
            "end\n"
            "node 2 Utility Output\n"
            "  id out\n"
            "end\n"
            "cable out 0 src\n"
        )
    if kind == "field-synth":
        return (
            "infinite-patch 1\n"
            "node 1 Notes Chorder\n"
            "  id notes\n"
            "  i chordSize 1\n"
            "  f rateBeats 0.5\n"
            "end\n"
            "node 2 Synths Field Synth\n"
            "  id synth\n"
            f"  s code {esc}\n"
            "end\n"
            "node 3 Utility Audio Out\n"
            "  id spk\n"
            "end\n"
            "note synth 0 notes\n"
            "aud spk 0 synth\n"
        )
    if kind == "equation":
        return (
            "infinite-patch 1\n"
            "node 1 Notes Chorder\n"
            "  id notes\n"
            "  i chordSize 1\n"
            "  f rateBeats 0.5\n"
            "end\n"
            "node 2 Synths Equation Synth\n"
            "  id synth\n"
            "  f volume 0.55\n"
            f"  s formula {esc}\n"
            "end\n"
            "node 3 Utility Audio Out\n"
            "  id spk\n"
            "end\n"
            "note synth 0 notes\n"
            "aud spk 0 synth\n"
        )
    if kind == "spectral-field":
        return (
            "infinite-patch 1\n"
            "node 1 Notes Chorder\n"
            "  id notes\n"
            "  i chordSize 1\n"
            "  f rateBeats 0.5\n"
            "end\n"
            "node 2 Synths Oscillator\n"
            "  id osc\n"
            "  f volume 0.65\n"
            "end\n"
            "node 3 AudioEffects Spectral Field\n"
            "  id spec\n"
            f"  s code {esc}\n"
            "end\n"
            "node 4 Utility Audio Out\n"
            "  id spk\n"
            "end\n"
            "note osc 0 notes\n"
            "aud spec 0 osc\n"
            "aud spk 0 spec\n"
        )
    if kind == "field-graph":
        return (
            "infinite-patch 1\n"
            "node 1 Utility Field Graph\n"
            "  id fg\n"
            f"  s code {esc}\n"
            "end\n"
        )
    if kind == "field-effect":
        return (
            "infinite-patch 1\n"
            "node 1 Notes Chorder\n"
            "  id notes\n"
            "  i chordSize 1\n"
            "  f rateBeats 0.5\n"
            "end\n"
            "node 2 Synths Oscillator\n"
            "  id osc\n"
            "  f volume 0.65\n"
            "end\n"
            "node 3 AudioEffects Field Effect\n"
            "  id fx\n"
            f"  s code {esc}\n"
            "end\n"
            "node 4 Utility Audio Out\n"
            "  id spk\n"
            "end\n"
            "note osc 0 notes\n"
            "aud fx 0 osc\n"
            "aud spk 0 fx\n"
        )
    if kind == "field-notes":
        return (
            "infinite-patch 1\n"
            "node 1 Notes Field Notes\n"
            "  id notes\n"
            f"  s code {esc}\n"
            "end\n"
            "node 2 Synths Oscillator\n"
            "  id osc\n"
            "  f volume 0.65\n"
            "  f ampAttack 2\n"
            "  f ampDecay 55\n"
            "  f ampSustain 0.2\n"
            "  f ampRelease 35\n"
            "end\n"
            "node 3 Utility Audio Out\n"
            "  id spk\n"
            "end\n"
            "note osc 0 notes\n"
            "aud spk 0 osc\n"
        )
    if kind in ("field-primitive", "sketch3d"):
        meta = KIND_META[kind]
        return (
            "infinite-patch 1\n"
            f"node 1 {meta['category']} {meta['type']}\n"
            "  id geo_src\n"
            f"  s {meta['key']} {esc}\n"
            "end\n"
            "node 2 3D Camera\n"
            "  id cam\n"
            "  f distance 3.2\n"
            "end\n"
            "node 3 3D Light\n"
            "  id sun\n"
            "  f intensity 1.4\n"
            "end\n"
            "node 4 3D Render 3D\n"
            "  id view\n"
            "  f width 256\n"
            "  f height 256\n"
            "end\n"
            "node 5 Utility Output\n"
            "  id out\n"
            "end\n"
            "geo view 0 geo_src\n"
            "geo view camera cam\n"
            "geo view light_1 sun\n"
            "cable out 0 view\n"
        )
    # field-modifier
    return (
        "infinite-patch 1\n"
        "node 1 3D Sphere\n"
        "  id mesh\n"
        "  i detail 24\n"
        "  i sides 16\n"
        "end\n"
        "node 2 3D Field Modifier\n"
        "  id mod\n"
        f"  s code {esc}\n"
        "end\n"
        "node 3 3D Camera\n"
        "  id cam\n"
        "  f distance 3.2\n"
        "end\n"
        "node 4 3D Light\n"
        "  id sun\n"
        "  f intensity 1.4\n"
        "end\n"
        "node 5 3D Render 3D\n"
        "  id view\n"
        "  f width 256\n"
        "  f height 256\n"
        "end\n"
        "node 6 Utility Output\n"
        "  id out\n"
        "end\n"
        "geo mod 0 mesh\n"
        "geo view 0 mod\n"
        "geo view camera cam\n"
        "geo view light_1 sun\n"
        "cable out 0 view\n"
    )


def _last_json_line(text: str) -> Dict[str, Any]:
    for line in reversed(text.splitlines()):
        s = line.strip()
        if s.startswith("{") and s.endswith("}"):
            try:
                return json.loads(s)
            except Exception:
                continue
    return {}


def _run_cmd(args: List[str], timeout: float = 30.0) -> Tuple[int, str, str]:
    # A slow software renderer (CI's llvmpipe) can need longer than the default for one render; that is
    # not the answer's fault. INFINITE_ORACLE_TIMEOUT_SCALE stretches every limit without changing local runs.
    timeout *= float(os.environ.get("INFINITE_ORACLE_TIMEOUT_SCALE", "1") or 1)
    try:
        proc = subprocess.run(
            args,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            text=True,
            timeout=timeout,
            check=False,
        )
        return proc.returncode, proc.stdout, proc.stderr
    except subprocess.TimeoutExpired:
        return 6, "", "timeout"


def _png_pixel_diff(path_a: str, path_b: str) -> float:
    """Mean normalized absolute pixel difference in [0, 1] between two PNG files."""
    try:
        from PIL import Image, ImageChops
        import numpy as np

        with Image.open(path_a) as im_a, Image.open(path_b) as im_b:
            a = np.asarray(im_a.convert("RGB"), dtype=np.float32)
            b = np.asarray(im_b.convert("RGB"), dtype=np.float32)
            if a.shape != b.shape or a.size == 0:
                return 0.0
            return float(np.mean(np.abs(a - b)) / 255.0)
    except Exception:
        return 0.0



# ---- bench_v3 attribute checks ---------------------------------------------------

# Predicates that need the rendered picture itself, not only the frame summary.
IMAGE_PREDICATES = ("hue_range", "brighter_side", "center_brighter", "coverage_range", "min_saturation", "max_saturation", "max_coloured_fraction")
# Every predicate key the checks read; a card's `accept` may use only these (a typo must not pass silently).
KNOWN_PREDICATES = IMAGE_PREDICATES + (
    "non_black", "has_detail", "motion_changes", "min_luma_above", "max_luma_below",
    "audible", "min_onsets", "max_onsets", "rms_range", "bpm_range", "loudest_band_range", "max_silence_ratio",
    "must_contain", "must_not_contain", "contains_any", "has_nodes", "has_wires", "has_wire", "node_count_max",
    "param_default", "param_equals", "param_tol",
)


def image_attrs(png_path: str) -> Dict[str, Any]:
    """Spatial facts about one rendered frame: thirds luma, centre vs border, hue, coverage."""
    try:
        from PIL import Image
        import numpy as np

        with Image.open(png_path) as im:
            a = np.asarray(im.convert("RGB"), dtype=np.float32) / 255.0
    except Exception:
        return {}
    if a.size == 0:
        return {}
    h, w, _ = a.shape
    luma = a @ np.array([0.2126, 0.7152, 0.0722], dtype=np.float32)
    t3, l3 = max(1, h // 3), max(1, w // 3)
    mx, mn = a.max(axis=2), a.min(axis=2)
    sat = np.where(mx > 1e-6, (mx - mn) / np.maximum(mx, 1e-6), 0.0)
    # Mean hue (degrees) over coloured pixels, averaged on the circle.
    r, g, b = a[..., 0], a[..., 1], a[..., 2]
    delta = np.maximum(mx - mn, 1e-6)
    hue = np.where(mx == r, ((g - b) / delta) % 6.0, np.where(mx == g, (b - r) / delta + 2.0, (r - g) / delta + 4.0)) * 60.0
    coloured = (sat > 0.25) & (mx > 0.25)
    if coloured.sum() > 0:
        rad = np.deg2rad(hue[coloured])
        w_ = sat[coloured]
        mean_hue = float(np.rad2deg(np.arctan2((np.sin(rad) * w_).sum(), (np.cos(rad) * w_).sum())) % 360.0)
    else:
        mean_hue = None
    border = np.concatenate([luma[:t3 // 2 + 1].ravel(), luma[-(t3 // 2 + 1):].ravel(), luma[:, :l3 // 2 + 1].ravel(), luma[:, -(l3 // 2 + 1):].ravel()])
    centre = luma[t3:2 * t3, l3:2 * l3]
    corners = np.stack([a[0, 0], a[0, -1], a[-1, 0], a[-1, -1]])
    bg = np.median(corners, axis=0)
    covered = np.abs(a - bg).max(axis=2) > 0.1
    return {
        "luma_top": float(luma[:t3].mean()),
        "luma_bottom": float(luma[-t3:].mean()),
        "luma_left": float(luma[:, :l3].mean()),
        "luma_right": float(luma[:, -l3:].mean()),
        "luma_centre": float(centre.mean()),
        "luma_border": float(border.mean()),
        "mean_hue": mean_hue,
        "coloured_fraction": float(coloured.mean()),
        "mean_saturation": float(sat.mean()),
        "coverage": float(covered.mean()),
    }


def _hue_in(h: float, lo: float, hi: float) -> bool:
    return lo <= h <= hi if lo <= hi else (h >= lo or h <= hi)


def _param_lookup(parsed: Dict[str, Any], ref: str) -> Optional[str]:
    """`Shape.sizeX` or `shape.sizeX`: node type substring or exact id, then param key."""
    node_ref, _, key = ref.rpartition(".")
    for node in parsed["nodes"]:
        if node.get("id") == node_ref or node_ref.lower() in node["type"].lower():
            for prm in node["params"]:
                if prm["key"] == key:
                    return prm["value"]
    return None


def _close(value: str, want: Any, tol: float) -> bool:
    if isinstance(want, (int, float)) and not isinstance(want, bool):
        try:
            got = [float(x) for x in str(value).split()]
        except ValueError:
            return False
        return len(got) == 1 and abs(got[0] - float(want)) <= tol
    if isinstance(want, (list, tuple)):
        try:
            got = [float(x) for x in str(value).split()]
        except ValueError:
            return False
        return len(got) == len(want) and all(abs(g - float(w)) <= tol for g, w in zip(got, want))
    return str(value).strip().lower() == str(want).strip().lower()


def _attribute_failures(
    patch_text: str,
    audio_summary: Optional[Dict[str, Any]],
    attrs: Optional[Dict[str, Any]],
    pred: Dict[str, Any],
) -> List[str]:
    fails: List[str] = []
    a = attrs or {}
    need_img = [k for k in IMAGE_PREDICATES if k in pred]
    if need_img and not a:
        return [f"{k}: no picture to measure" for k in need_img]

    if "hue_range" in pred:
        lo, hi = pred["hue_range"]
        h = a.get("mean_hue")
        if h is None or a.get("coloured_fraction", 0.0) < 0.05:
            fails.append(f"hue_range: picture has no colour (coloured {a.get('coloured_fraction', 0):.3f})")
        elif not _hue_in(h, float(lo), float(hi)):
            fails.append(f"hue_range: mean hue {h:.0f} not in [{lo}, {hi}]")
    if "min_saturation" in pred and a.get("mean_saturation", 0.0) < float(pred["min_saturation"]):
        fails.append(f"min_saturation: {a.get('mean_saturation', 0):.3f} < {pred['min_saturation']}")
    if "max_saturation" in pred and a.get("mean_saturation", 1.0) > float(pred["max_saturation"]):
        fails.append(f"max_saturation: {a.get('mean_saturation', 1):.3f} > {pred['max_saturation']}")
    if "max_coloured_fraction" in pred and a.get("coloured_fraction", 1.0) > float(pred["max_coloured_fraction"]):
        fails.append(f"max_coloured_fraction: {a.get('coloured_fraction', 1):.3f} > {pred['max_coloured_fraction']} (picture should be white/grey)")
    if "brighter_side" in pred:
        side = pred["brighter_side"]
        opp = {"top": "bottom", "bottom": "top", "left": "right", "right": "left"}[side]
        d = a[f"luma_{side}"] - a[f"luma_{opp}"]
        if d < 0.05:
            fails.append(f"brighter_side: {side} minus {opp} luma = {d:.3f} < 0.05")
    if pred.get("center_brighter"):
        d = a["luma_centre"] - a["luma_border"]
        if d < 0.05:
            fails.append(f"center_brighter: centre minus border luma = {d:.3f} < 0.05")
    if "coverage_range" in pred:
        lo, hi = pred["coverage_range"]
        c = a["coverage"]
        if not (float(lo) <= c <= float(hi)):
            fails.append(f"coverage_range: {c:.3f} not in [{lo}, {hi}]")

    if "param_equals" in pred:
        parsed = parse_patch(patch_text)
        tol = float(pred.get("param_tol", 1e-3))
        for ref, want in pred["param_equals"].items():
            got = _param_lookup(parsed, ref)
            if got is None:
                fails.append(f"param_equals: {ref} not set")
            elif not _close(got, want, tol):
                fails.append(f"param_equals: {ref} = {got!r}, want {want!r}")
    if "param_default" in pred:
        text = unescape_inf_str(patch_text)
        for name, want in pred["param_default"].items():
            m = re.search(r"param\s+\w+\s+" + re.escape(name) + r"\s*=\s*([-+0-9.eE]+)", text)
            if not m:
                fails.append(f"param_default: no `param ... {name} = ...`")
            elif abs(float(m.group(1)) - float(want)) > float(pred.get("param_tol", 1e-3)):
                fails.append(f"param_default: {name} = {m.group(1)}, want {want}")
    if "has_wire" in pred:
        parsed = parse_patch(patch_text)
        by_id = {n.get("id"): n for n in parsed["nodes"]}
        by_idx = {str(n["index"]): n for n in parsed["nodes"]}
        def node_of(r: str) -> Dict[str, Any]:
            r = str(r).split()[0] if str(r).strip() else str(r)
            return by_id.get(r) or by_idx.get(r) or {"type": "", "id": r}
        for src_t, dst_t in pred["has_wire"]:
            ok = any(
                src_t.lower() in node_of(w["src"])["type"].lower() and dst_t.lower() in node_of(w["dst"])["type"].lower()
                for w in parsed["wires"]
            )
            if not ok:
                fails.append(f"has_wire: no wire {src_t} -> {dst_t}")
    if "node_count_max" in pred:
        n = len(parse_patch(patch_text)["nodes"])
        if n > int(pred["node_count_max"]):
            fails.append(f"node_count_max: {n} > {pred['node_count_max']}")

    if audio_summary is not None:
        if "max_onsets" in pred:
            on = int(audio_summary.get("onset_count_estimate", 0) or 0)
            if on > int(pred["max_onsets"]):
                fails.append(f"max_onsets: got {on} > {pred['max_onsets']}")
        if "rms_range" in pred:
            lo, hi = pred["rms_range"]
            vals = [float(x) for x in (audio_summary.get("rms_dbfs") or []) if isinstance(x, (int, float)) and math.isfinite(x)]
            rms = max(vals) if vals else -120.0
            if not (float(lo) <= rms <= float(hi)):
                fails.append(f"rms_range: {rms:.1f} dBFS not in [{lo}, {hi}]")
        if "bpm_range" in pred:
            lo, hi = pred["bpm_range"]
            bpm = audio_summary.get("bpm_estimate")
            if not isinstance(bpm, (int, float)) or not (float(lo) <= float(bpm) <= float(hi)):
                fails.append(f"bpm_range: got {bpm}, expected [{lo}, {hi}]")
    elif any(k in pred for k in ("max_onsets", "rms_range", "bpm_range")):
        fails.append("audio attribute check: no audio_summary")
    return fails


def _evaluate_predicates(
    patch_text: str,
    frame_stats: List[Dict[str, Any]],
    audio_summary: Optional[Dict[str, Any]],
    pixel_diff: float,
    predicates: Optional[Union[Dict[str, Any], Sequence[str]]],
    attrs: Optional[Dict[str, Any]] = None,
    code_text: Optional[str] = None,
) -> Tuple[bool, List[str]]:
    if not predicates:
        return True, []
    if isinstance(predicates, (list, tuple, set)):
        pred_dict: Dict[str, Any] = {k: True for k in predicates}
    else:
        pred_dict = dict(predicates)

    failures: List[str] = []
    # Text checks read what the model wrote: the code for code kinds, the patch otherwise.
    text = code_text if code_text is not None else patch_text

    if "must_not_contain" in pred_dict:
        bad_items = pred_dict["must_not_contain"]
        if isinstance(bad_items, str):
            bad_items = [bad_items]
        for tok in bad_items:
            if tok in text:
                failures.append(f"must_not_contain violated: found {tok!r}")

    if "must_contain" in pred_dict:
        req_items = pred_dict["must_contain"]
        if isinstance(req_items, str):
            req_items = [req_items]
        for tok in req_items:
            if tok not in text:
                failures.append(f"must_contain violated: missing {tok!r}")

    if "contains_any" in pred_dict:
        opts = pred_dict["contains_any"]
        if isinstance(opts, str):
            opts = [opts]
        if not any(tok in text for tok in opts):
            failures.append(f"contains_any violated: none of {list(opts)!r}")

    if "has_nodes" in pred_dict:
        req = pred_dict["has_nodes"]
        parsed = parse_patch(patch_text)
        node_types = [n["type"] for n in parsed["nodes"]]
        if isinstance(req, int):
            if len(node_types) < req:
                failures.append(f"has_nodes: expected >= {req}, got {len(node_types)}")
        elif isinstance(req, (list, tuple, set)):
            for nt in req:
                if nt not in node_types:
                    failures.append(f"has_nodes: missing node type {nt!r}")
        elif req:
            if len(node_types) == 0:
                failures.append("has_nodes: patch has 0 nodes")

    if pred_dict.get("has_wires"):
        parsed = parse_patch(patch_text)
        min_w = int(pred_dict["has_wires"]) if isinstance(pred_dict["has_wires"], int) and not isinstance(pred_dict["has_wires"], bool) else 1
        if len(parsed["wires"]) < min_w:
            failures.append(f"has_wires: expected >= {min_w} wires, got {len(parsed['wires'])}")

    if pred_dict.get("non_black"):
        if not frame_stats:
            failures.append("non_black: no frame_stats available")
        else:
            max_mean = max(float(f.get("mean_luma", 0.0) or 0.0) for f in frame_stats)
            if max_mean <= 0.012:
                failures.append(f"non_black: max mean_luma={max_mean:.4f} <= 0.012")

    if pred_dict.get("has_detail"):
        if not frame_stats:
            failures.append("has_detail: no frame_stats available")
        else:
            best_rng = max(
                float(f.get("max_luma", 0.0) or 0.0) - float(f.get("min_luma", 0.0) or 0.0)
                for f in frame_stats
            )
            if best_rng <= 0.04:
                failures.append(f"has_detail: luma range={best_rng:.4f} <= 0.04")

    if pred_dict.get("motion_changes"):
        if len(frame_stats) < 2:
            failures.append("motion_changes: need >= 2 frames")
        else:
            l0 = float(frame_stats[0].get("mean_luma", 0.0) or 0.0)
            l1 = float(frame_stats[-1].get("mean_luma", 0.0) or 0.0)
            rgb0 = frame_stats[0].get("mean_rgb", [0, 0, 0])
            rgb1 = frame_stats[-1].get("mean_rgb", [0, 0, 0])
            rgb_diff = sum(abs(float(a) - float(b)) for a, b in zip(rgb0, rgb1))
            if abs(l1 - l0) <= 0.002 and rgb_diff <= 0.004 and pixel_diff <= 0.003:
                failures.append(
                    f"motion_changes: static frames (dluma={abs(l1-l0):.5f}, drgb={rgb_diff:.5f}, pdiff={pixel_diff:.5f})"
                )

    if "max_luma_below" in pred_dict and frame_stats:
        thr = float(pred_dict["max_luma_below"])
        mean_l = sum(float(f.get("mean_luma", 0.0) or 0.0) for f in frame_stats) / len(frame_stats)
        if mean_l >= thr:
            failures.append(f"max_luma_below: mean_luma={mean_l:.4f} >= {thr}")

    if "min_luma_above" in pred_dict and frame_stats:
        thr = float(pred_dict["min_luma_above"])
        mean_l = sum(float(f.get("mean_luma", 0.0) or 0.0) for f in frame_stats) / len(frame_stats)
        if mean_l <= thr:
            failures.append(f"min_luma_above: mean_luma={mean_l:.4f} <= {thr}")

    if pred_dict.get("audible"):
        if not audio_summary:
            failures.append("audible: no audio_summary available")
        else:
            rms_list = audio_summary.get("rms_dbfs") or [None, None]
            valid_rms = [float(x) for x in rms_list if isinstance(x, (int, float)) and math.isfinite(x)]
            rms_db = max(valid_rms) if valid_rms else -120.0
            peak_val = audio_summary.get("sample_peak_dbfs")
            peak_db = float(peak_val) if isinstance(peak_val, (int, float)) and math.isfinite(peak_val) else -120.0
            silence_ratio = float(audio_summary.get("silence_ratio", 1.0) or 0.0)
            non_finite = int(audio_summary.get("non_finite_frames", 0) or 0)
            is_silent = silence_ratio >= 0.99 or valid_rms == []
            if non_finite > 0:
                failures.append(f"audible: non_finite_frames={non_finite}")
            if is_silent or rms_db <= -55.0:
                failures.append(f"audible: rms_db={rms_db:.2f} <= -55 or silent (silence_ratio={silence_ratio})")
            if peak_db > 0.5:
                failures.append(f"audible: clipping peak_db={peak_db:.2f} > 0.5")

    if "min_onsets" in pred_dict:
        if not audio_summary:
            failures.append("min_onsets: no audio_summary")
        else:
            onsets = int(audio_summary.get("onset_count_estimate", 0) or 0)
            if onsets < int(pred_dict["min_onsets"]):
                failures.append(f"min_onsets: got {onsets} < {pred_dict['min_onsets']}")

    if "max_silence_ratio" in pred_dict and audio_summary:
        sr_val = float(audio_summary.get("silence_ratio", 1.0) or 0.0)
        if sr_val > float(pred_dict["max_silence_ratio"]):
            failures.append(f"max_silence_ratio: {sr_val:.3f} > {pred_dict['max_silence_ratio']}")

    if "loudest_band_range" in pred_dict and audio_summary:
        lo, hi = pred_dict["loudest_band_range"]
        band = audio_summary.get("loudest_band_hz")
        if not isinstance(band, (int, float)) or not (lo <= float(band) <= hi):
            failures.append(f"loudest_band_range: got {band}, expected [{lo}, {hi}]")

    failures.extend(_attribute_failures(patch_text, audio_summary, attrs, pred_dict))
    return len(failures) == 0, failures


def verify_patch(
    patch_text: str,
    want_visual: bool = False,
    want_audio: bool = False,
    predicates: Optional[Union[Dict[str, Any], Sequence[str]]] = None,
    bin_path: str = DEFAULT_BIN,
    frame_times: str = "0.2,1.0",
    audio_duration: float = 1.2,
    code_text: Optional[str] = None,
) -> Dict[str, Any]:
    """Validate and optionally render/measure an `.inf` patch with Infinite."""
    t0 = time.monotonic()
    errors: List[Dict[str, Any]] = []
    warnings: List[Dict[str, Any]] = []
    frame_stats: List[Dict[str, Any]] = []
    audio_summary: Optional[Dict[str, Any]] = None
    compiled = False
    oracle_ok = True
    pixel_diff = 0.0
    attrs: Dict[str, Any] = {}

    with tempfile.TemporaryDirectory(prefix="fc_oracle_") as tmpdir:
        tmp = Path(tmpdir)
        patch_path = tmp / "patch.inf"
        patch_path.write_text(patch_text, encoding="utf-8")

        fast = FAST_CHECK.get()
        if fast and (want_visual or want_audio):
            # The media run below reports compile errors itself.
            rc, rep = 0, {"ok": True}
            frame_times = FAST_FRAME_TIMES
        else:
            rc, out, err = _run_cmd([bin_path, "--validate", str(patch_path), "--isolated"])
            rep = _last_json_line(out)
            warnings.extend(rep.get("warnings", []))
        if rc == 0 and rep.get("ok", False):
            compiled = True
        else:
            errors.extend(rep.get("errors", []))
            if not errors:
                errors.append({"code": f"E_EXIT_{rc}", "message": err.strip() or out.strip() or "validation failed"})

        if compiled and want_visual:
            frames_dir = tmp / "frames"
            frames_dir.mkdir(parents=True, exist_ok=True)
            rc_f, out_f, err_f = _run_cmd(
                [bin_path, "--frame", str(patch_path), frame_times, str(frames_dir) + "/", "--size", "128x128", "--isolated"]
            )
            rep_f = _last_json_line(out_f)
            warnings.extend(rep_f.get("warnings", []))
            if rc_f == 0 and rep_f.get("ok", False):
                frame_stats = rep_f.get("frame_stats", [])
                files = rep_f.get("files", [])
                if len(files) >= 2 and os.path.exists(files[0]) and os.path.exists(files[-1]):
                    pixel_diff = _png_pixel_diff(files[0], files[-1])
                pred_keys = predicates if isinstance(predicates, (list, tuple, set)) else (predicates or {})
                if files and os.path.exists(files[0]) and any(k in pred_keys for k in IMAGE_PREDICATES):
                    attrs = image_attrs(files[0])
            else:
                compiled = False
                errors.extend(rep_f.get("errors", []))
                if not rep_f.get("errors"):
                    errors.append({"code": "E_FRAME", "message": err_f.strip() or out_f.strip() or "frame render failed"})

        if compiled and want_audio:
            audio_json = tmp / "audio.json"
            rc_a, out_a, err_a = _run_cmd(
                [bin_path, "--audio-summary", str(patch_path), str(audio_json), "--duration", str(audio_duration), "--isolated"]
            )
            rep_a = _last_json_line(out_a)
            warnings.extend(rep_a.get("warnings", []))
            if rc_a == 0 and rep_a.get("ok", False):
                audio_summary = rep_a.get("audio_summary")
                if audio_summary is None and audio_json.exists():
                    try:
                        audio_summary = json.loads(audio_json.read_text(encoding="utf-8"))
                    except Exception:
                        pass
            else:
                compiled = False
                errors.extend(rep_a.get("errors", []))
                if not rep_a.get("errors"):
                    errors.append({"code": "E_AUDIO", "message": err_a.strip() or out_a.strip() or "audio summary failed"})

        if compiled and predicates:
            oracle_ok, pred_failures = _evaluate_predicates(
                patch_text, frame_stats, audio_summary, pixel_diff, predicates, attrs, code_text
            )
            for msg in pred_failures:
                errors.append({"code": "E_ORACLE", "message": msg})

    elapsed_ms = int((time.monotonic() - t0) * 1000)
    ok = compiled and oracle_ok
    return {
        "ok": ok,
        "compiled": compiled,
        "oracle_ok": oracle_ok,
        "errors": errors,
        "warnings": warnings,
        "frame_stats": frame_stats,
        "audio_summary": audio_summary,
        "pixel_diff": round(pixel_diff, 5),
        "image_attrs": attrs,
        "elapsed_ms": elapsed_ms,
    }


def verify_code(
    code: str,
    kind: str,
    want_render: bool = False,
    predicates: Optional[Union[Dict[str, Any], Sequence[str]]] = None,
    bin_path: str = DEFAULT_BIN,
) -> Dict[str, Any]:
    """Check standalone node code (all 11 kinds) with Infinite compiler + optional render/audio oracle."""
    if kind not in KIND_META:
        raise ValueError(f"Unknown code kind {kind!r}; expected one of {sorted(KIND_META)}")
    meta = KIND_META[kind]

    if not want_render and not predicates and kind in CLI_CODE_CHECK_KINDS:
        t0 = time.monotonic()
        with tempfile.TemporaryDirectory(prefix="fc_code_") as tmpdir:
            code_path = Path(tmpdir) / ("snippet" + meta["ext"])
            code_path.write_text(code, encoding="utf-8")
            rc, out, err = _run_cmd(
                [bin_path, "--cli", "code", "check", str(code_path), "--type", kind, "--isolated"]
            )
            rep = _last_json_line(out)
            compiled = rc == 0 and bool(rep.get("ok", False))
            errors = rep.get("errors", [])
            if not compiled and not errors:
                errors = [{"code": f"E_EXIT_{rc}", "message": err.strip() or out.strip() or "code check failed"}]
            frame_stats = rep.get("frame_stats", [])
            # Clean up any temporary PNG created by `code check` for gpuOnly kinds
            png_file = rep.get("file")
            if png_file and os.path.exists(png_file):
                try:
                    os.remove(png_file)
                except OSError:
                    pass
        return {
            "ok": compiled,
            "compiled": compiled,
            "oracle_ok": True,
            "errors": errors,
            "warnings": [],
            "frame_stats": frame_stats,
            "audio_summary": None,
            "pixel_diff": 0.0,
            "elapsed_ms": int((time.monotonic() - t0) * 1000),
        }

    patch_text = wrap_code_as_patch(code, kind)
    is_audio = meta["domain"] == "sound"
    return verify_patch(
        patch_text,
        want_visual=want_render and not is_audio,
        want_audio=want_render and is_audio,
        predicates=predicates,
        bin_path=bin_path,
        code_text=code,
    )


# ---- .inf parsing, serialization & propose ops ---------------------------------

_WIRE_KINDS = ("cable", "aud", "note", "geo")


def _split_tokens(line: str) -> List[str]:
    return line.strip().split()


def parse_patch(patch_text: str) -> Dict[str, Any]:
    """Parse `.inf` patch text into a structured mutable representation."""
    header = "infinite-patch 1"
    rev: Optional[int] = None
    globals_lines: List[Tuple[str, str]] = []
    nodes: List[Dict[str, Any]] = []
    wires: List[Dict[str, str]] = []
    mods: List[Dict[str, str]] = []
    exprs: List[Dict[str, str]] = []
    extra_lines: List[str] = []

    cur: Optional[Dict[str, Any]] = None
    for raw_line in patch_text.splitlines():
        s = raw_line.strip()
        if not s or s.startswith("#"):
            continue
        if cur is not None:
            if s == "end":
                nodes.append(cur)
                cur = None
            elif s.startswith("id "):
                cur["id"] = s[3:].strip()
            elif s.startswith("pos "):
                cur["pos"] = s[4:].strip()
            elif s.startswith("flags "):
                cur["flags"] = s[6:].strip()
            else:
                parts = s.split(None, 2)
                if len(parts) >= 2 and parts[0] in ("f", "i", "b", "c", "s"):
                    tag = parts[0]
                    key = parts[1]
                    val = parts[2] if len(parts) > 2 else ""
                    cur["params"].append({"tag": tag, "key": key, "value": val})
                else:
                    cur["other"].append(s)
            continue

        if s.startswith("infinite-patch "):
            header = s
        elif s.startswith("rev "):
            try:
                rev = int(s.split()[1])
            except Exception:
                pass
        elif s.startswith("node "):
            parts = s.split(None, 3)
            if len(parts) >= 4:
                cur = {
                    "index": int(parts[1]),
                    "category": parts[2],
                    "type": parts[3],
                    "id": "",
                    "pos": "",
                    "flags": "",
                    "params": [],
                    "other": [],
                }
        elif s.startswith("glob "):
            parts = s.split(None, 2)
            if len(parts) == 3:
                globals_lines.append((parts[1], parts[2]))
        elif s.startswith(("cable ", "aud ", "note ", "geo ")):
            parts = s.split(None, 3)
            if len(parts) == 4:
                wires.append({"kind": parts[0], "dst": parts[1], "slot": parts[2], "src": parts[3]})
        elif s.startswith("mod "):
            parts = s.split(None, 7)
            if len(parts) >= 4:
                mods.append({
                    "dst": parts[1],
                    "key": parts[2],
                    "src": parts[3],
                    "srcOutput": parts[4] if len(parts) > 4 else "0",
                    "polarity": parts[5] if len(parts) > 5 else "0",
                    "depth": parts[6] if len(parts) > 6 else "1",
                    "centre": parts[7] if len(parts) > 7 else "0.5",
                })
        elif s.startswith("expr "):
            parts = s.split(None, 3)
            if len(parts) == 4:
                exprs.append({"dst": parts[1], "key": parts[2], "expr": parts[3]})
        else:
            extra_lines.append(s)

    if cur is not None:
        nodes.append(cur)

    return {
        "header": header,
        "rev": rev,
        "globals": globals_lines,
        "nodes": nodes,
        "wires": wires,
        "mods": mods,
        "exprs": exprs,
        "extra": extra_lines,
    }


def serialize_patch(parsed: Dict[str, Any]) -> str:
    """Serialize structured patch back into canonical `.inf` text."""
    lines: List[str] = [parsed.get("header", "infinite-patch 1")]
    if parsed.get("rev") is not None:
        lines.append(f"rev {parsed['rev']}")
    for gname, gexpr in parsed.get("globals", []):
        lines.append(f"glob {gname} {gexpr}")
    for n in parsed.get("nodes", []):
        lines.append(f"node {n['index']} {n['category']} {n['type']}")
        if n.get("id"):
            lines.append(f"  id {n['id']}")
        if n.get("pos"):
            lines.append(f"  pos {n['pos']}")
        if n.get("flags"):
            lines.append(f"  flags {n['flags']}")
        for p in n.get("params", []):
            lines.append(f"  {p['tag']} {p['key']} {p['value']}")
        for o in n.get("other", []):
            lines.append(f"  {o}")
        lines.append("end")
    for w in parsed.get("wires", []):
        lines.append(f"{w['kind']} {w['dst']} {w['slot']} {w['src']}")
    for m in parsed.get("mods", []):
        lines.append(
            f"mod {m['dst']} {m['key']} {m['src']} {m.get('srcOutput', '0')} "
            f"{m.get('polarity', '0')} {m.get('depth', '1')} {m.get('centre', '0.5')}"
        )
    for e in parsed.get("exprs", []):
        lines.append(f"expr {e['dst']} {e['key']} {e['expr']}")
    for ex in parsed.get("extra", []):
        lines.append(ex)
    return "\n".join(lines) + "\n"


def _resolve_node(parsed: Dict[str, Any], ref: Any, results: List[Dict[str, Any]]) -> Dict[str, Any]:
    if isinstance(ref, str) and ref.startswith("$") and "." in ref:
        idx_str, field = ref[1:].split(".", 1)
        call_idx = int(idx_str)
        if 0 <= call_idx < len(results) and field in results[call_idx]:
            ref = results[call_idx][field]
    ref_str = str(ref)
    for n in parsed["nodes"]:
        if str(n["index"]) == ref_str or (n.get("id") and n["id"] == ref_str):
            return n
    matches = [n for n in parsed["nodes"] if n["type"].lower() == ref_str.lower()]
    if len(matches) == 1:
        return matches[0]
    raise ValueError(f"Unknown node reference {ref!r}")


def _target(params: Dict[str, Any], *first: str) -> Any:
    """The node a call acts on, under any of the spellings the app accepts (ai-engine C2): `node` is the taught
    name; `index`, `id` and `dst` are aliases, as in Rpc.cpp agentargs::Canon."""
    for k in (*first, "node", "index", "id", "dst"):
        if params.get(k) is not None:
            return params[k]
    return None


def _node_token(node: Dict[str, Any]) -> str:
    return node["id"] if node.get("id") else str(node["index"])


def _matches_node(tok: str, node: Dict[str, Any]) -> bool:
    return tok == str(node["index"]) or (bool(node.get("id")) and tok == node["id"])


def _infer_wire_kind(src_node: Dict[str, Any], dst_node: Dict[str, Any], slot: str, schema: Dict[str, Any]) -> str:
    dst_info = schema.get(dst_node["type"], {})
    slot_info = dst_info.get("inputs", {}).get(slot) or dst_info.get("inputs_by_slot", {}).get(str(slot))
    if slot_info:
        k = slot_info.get("kind", "")
        if k == "audio":
            return "aud"
        if k == "note":
            return "note"
        if k in ("geometry", "camera", "light", "environment"):
            return "geo"
        if k == "image":
            return "cable"
    src_cat = src_node.get("category", "")
    dst_cat = dst_node.get("category", "")
    if src_cat == "Notes":
        return "note"
    if src_cat in ("Synths", "AudioEffects") or dst_node.get("type") == "Audio Out":
        return "aud"
    if src_cat == "3D" and dst_node.get("type") in ("Render 3D", "Field Modifier", "Transform"):
        return "geo"
    return "cable"


def _infer_param_tag(node: Dict[str, Any], key: str, value: Any, explicit_tag: Optional[str], schema: Dict[str, Any]) -> str:
    if explicit_tag in ("f", "i", "b", "c", "s"):
        return explicit_tag
    for p in node.get("params", []):
        if p["key"] == key:
            return p["tag"]
    t_info = schema.get(node["type"], {})
    if key in t_info.get("params", {}):
        return t_info["params"][key]
    if isinstance(value, bool):
        return "b"
    if isinstance(value, int):
        return "i"
    if isinstance(value, float):
        return "f"
    s = str(value).strip()
    if key in ("code", "formula", "stImage", "text", "path", "folder"):
        return "s"
    if re.fullmatch(r"[-+]?\d+(\.\d+)?\s+[-+]?\d+(\.\d+)?\s+[-+]?\d+(\.\d+)?", s):
        return "c"
    if re.fullmatch(r"[-+]?\d+", s):
        return "i"
    if re.fullmatch(r"[-+]?(\d+\.?\d*|\.\d+)([eE][-+]?\d+)?", s):
        return "f"
    return "s"


def apply_propose_calls(
    start_patch: str,
    calls: Union[str, List[Dict[str, Any]], Dict[str, Any]],
) -> str:
    """Apply JSON `propose` calls onto `.inf` text and return the modified `.inf` text."""
    if isinstance(calls, str):
        calls = json.loads(calls)
    if isinstance(calls, dict) and "calls" in calls:
        calls = calls["calls"]
    if not isinstance(calls, list):
        raise ValueError("calls must be a list of {method, params} objects")

    schema = _load_schema()
    parsed = parse_patch(start_patch)
    results: List[Dict[str, Any]] = []

    for call in calls:
        method = str(call.get("method", "")).strip()
        params = call.get("params") or {}
        if method in ("add", "create_node"):
            raw_type = params.get("type") or params.get("typeName") or ""
            if not raw_type:
                raise ValueError("add requires params.type or params.typeName")
            type_name = raw_type if raw_type in schema else _SCHEMA_LOWER.get(raw_type.lower(), raw_type)
            if type_name not in schema:
                # The app's loose match (Rpc.cpp agentargs::ResolveType): case, spaces, `_` and `-` ignored.
                sq = re.sub(r"[\s_-]", "", raw_type.lower())
                type_name = next((t for t in schema if re.sub(r"[\s_-]", "", t.lower()) == sq), type_name)
            if type_name not in schema and " " in raw_type.strip():
                # Accept "<Category> <type>" (as printed in the node map), e.g. "AudioEffects Delay".
                parts = raw_type.strip().split(None, 1)
                cand_cat, cand_type = parts[0], parts[1]
                sq = re.sub(r"[\s_-]", "", cand_type.lower())
                hit = next((t for t in schema if re.sub(r"[\s_-]", "", t.lower()) == sq), None)
                if hit and schema[hit].get("category", "").lower() == cand_cat.lower():
                    type_name = hit
            cat = params.get("category") or schema.get(type_name, {}).get("category", "")
            if not cat:
                raise ValueError(f"Unknown category for node type {raw_type!r}")
            next_idx = max([n["index"] for n in parsed["nodes"]], default=0) + 1
            nid = params.get("id", "")
            node_dict: Dict[str, Any] = {
                "index": next_idx,
                "category": cat,
                "type": type_name,
                "id": nid,
                "pos": f"{params['x']} {params['y']}" if "x" in params and "y" in params else "",
                "flags": "",
                "params": [],
                "other": [],
            }
            for pk, pv in (params.get("params") or {}).items():
                tag = _infer_param_tag(node_dict, pk, pv, None, schema)
                val_str = escape_inf_str(str(pv)) if tag == "s" else ("1" if pv is True else ("0" if pv is False else str(pv)))
                node_dict["params"].append({"tag": tag, "key": pk, "value": val_str})
            parsed["nodes"].append(node_dict)
            results.append({"index": next_idx, "id": nid or str(next_idx)})

        elif method in ("remove", "delete_node"):
            target = _resolve_node(parsed, _target(params), results)
            parsed["nodes"] = [n for n in parsed["nodes"] if n["index"] != target["index"]]
            parsed["wires"] = [
                w for w in parsed["wires"]
                if not (_matches_node(w["dst"], target) or _matches_node(w["src"], target))
            ]
            parsed["mods"] = [
                m for m in parsed["mods"]
                if not (_matches_node(m["dst"], target) or _matches_node(m["src"], target))
            ]
            parsed["exprs"] = [e for e in parsed["exprs"] if not _matches_node(e["dst"], target)]
            results.append({"removed": target["index"]})

        elif method == "connect":
            src = _resolve_node(parsed, params.get("src", params.get("srcIndex")), results)
            dst = _resolve_node(parsed, params.get("dst", params.get("dstIndex")), results)
            slot = str(params.get("dst_slot", params.get("dstSlot", params.get("slot", "0"))))
            wkind = params.get("kind") or _infer_wire_kind(src, dst, slot, schema)
            dst_tok = _node_token(dst)
            src_tok = _node_token(src)
            # Replace existing wire to same dst+slot
            parsed["wires"] = [
                w for w in parsed["wires"]
                if not (_matches_node(w["dst"], dst) and str(w["slot"]) == slot)
            ]
            parsed["wires"].append({"kind": wkind, "dst": dst_tok, "slot": slot, "src": src_tok})
            results.append({"connected": True})

        elif method == "disconnect":
            dst_ref = params.get("dst", params.get("dstIndex"))
            slot = params.get("dst_slot", params.get("dstSlot", params.get("slot")))
            if dst_ref is not None:
                dst = _resolve_node(parsed, dst_ref, results)
                parsed["wires"] = [
                    w for w in parsed["wires"]
                    if not (_matches_node(w["dst"], dst) and (slot is None or str(w["slot"]) == str(slot)))
                ]
            results.append({"disconnected": True})

        elif method in ("set", "set_param"):
            node = _resolve_node(parsed, _target(params), results)
            key = str(params.get("key", params.get("name", "")))
            val = params.get("value")
            explicit = params.get("tag")
            if len(key) > 2 and key[1] == " " and key[0] in "fibcs":  # "f size": the .inf tag written in front
                explicit, key = explicit or key[0], key[2:]
            tag = _infer_param_tag(node, key, val, explicit, schema)
            if tag == "b" and isinstance(val, bool):
                val_str = "1" if val else "0"
            elif tag == "s":
                val_str = escape_inf_str(str(val))
            elif isinstance(val, (list, tuple)):
                val_str = " ".join(str(v) for v in val)
            elif isinstance(val, bool):
                val_str = "1" if val else "0"
            else:
                val_str = str(val)
            replaced = False
            for p in node["params"]:
                if p["key"] == key:
                    p["tag"] = tag
                    p["value"] = val_str
                    replaced = True
                    break
            if not replaced:
                node["params"].append({"tag": tag, "key": key, "value": val_str})
            results.append({"index": node["index"], "key": key})

        elif method in ("mod", "bind_mod"):
            dst = _resolve_node(parsed, _target(params, "dst", "dstIndex"), results)
            src = _resolve_node(parsed, params.get("src", params.get("srcIndex", params.get("source"))), results)
            key = str(params.get("key", params.get("param", params.get("paramName", ""))))
            entry = {
                "dst": _node_token(dst),
                "key": key,
                "src": _node_token(src),
                "srcOutput": str(params.get("src_output", params.get("srcOutput", 0))),
                "polarity": str(params.get("polarity", 0)),
                "depth": str(params.get("depth", 1)),
                "centre": str(params.get("centre", params.get("center", 0.5))),
            }
            parsed["mods"] = [
                m for m in parsed["mods"] if not (_matches_node(m["dst"], dst) and m["key"] == key)
            ]
            parsed["mods"].append(entry)
            results.append({"mod": True})

        elif method in ("mod_clear", "unbind_mod"):
            dst = _resolve_node(parsed, _target(params, "dst", "dstIndex"), results)
            key = str(params.get("key", params.get("param", "")))
            parsed["mods"] = [
                m for m in parsed["mods"] if not (_matches_node(m["dst"], dst) and m["key"] == key)
            ]
            results.append({"mod_cleared": True})

        elif method in ("expr", "set_expr"):
            dst = _resolve_node(parsed, _target(params), results)
            key = str(params.get("key", params.get("param", "")))
            expr_txt = str(params.get("expr", params.get("text", params.get("expression", "")))).lstrip("=")
            parsed["exprs"] = [
                e for e in parsed["exprs"] if not (_matches_node(e["dst"], dst) and e["key"] == key)
            ]
            if expr_txt:
                parsed["exprs"].append({"dst": _node_token(dst), "key": key, "expr": expr_txt})
            results.append({"expr": True})

        elif method in ("bypass", "set_bypass"):
            node = _resolve_node(parsed, _target(params), results)
            bp = bool(params.get("bypassed", params.get("on", params.get("bypass", params.get("value", True)))))
            if parsed.get("rev") is None:
                parsed["rev"] = 2
            node["flags"] = "0 1 0 0" if bp else "0 0 0 0"
            results.append({"bypass": bp})

        else:
            raise ValueError(f"Unsupported propose method {method!r}")

    return serialize_patch(parsed)


# "python" applies propose calls with apply_propose_calls above; "app" sends them to the app itself
# (Infinite --edit, docs/headless/GUIDE.md), so the grade covers the same code the open window runs.
PROPOSE_ENGINE = os.environ.get("INFINITE_PROPOSE_ENGINE", "python")


def apply_propose_calls_app(
    start_patch: str,
    calls: Union[str, List[Dict[str, Any]], Dict[str, Any]],
    bin_path: str = DEFAULT_BIN,
) -> str:
    """Apply `propose` calls with the app's own RPC (Infinite --edit); raise with the app's error on failure."""
    if not isinstance(calls, str):
        calls = json.dumps(calls)
    json.loads(calls)  # not JSON at all: fail here, the same way the Python path does
    with tempfile.TemporaryDirectory(prefix="edit_") as d:
        src, cj, out = os.path.join(d, "in.inf"), os.path.join(d, "calls.json"), os.path.join(d, "out.inf")
        with open(src, "w", encoding="utf-8") as f:
            f.write(start_patch)
        with open(cj, "w", encoding="utf-8") as f:
            f.write(calls)
        _, stdout, stderr = _run_cmd([bin_path, "--edit", src, cj, out, "--lenient"])
        rep = _last_json_line(stdout)
        if not rep.get("ok") or not os.path.exists(out):
            errs = rep.get("errors") or [{"message": (stderr or stdout or "no status")[-300:]}]
            raise ValueError("; ".join(str(e.get("message", "")) for e in errs[:3]))
        with open(out, encoding="utf-8") as f:
            return f.read()


def apply_propose(start_patch, calls, bin_path: str = DEFAULT_BIN) -> str:
    if PROPOSE_ENGINE == "app":
        return apply_propose_calls_app(start_patch, calls, bin_path)
    return apply_propose_calls(start_patch, calls)


def verify_propose(
    start_patch: str,
    calls: Union[str, List[Dict[str, Any]], Dict[str, Any]],
    predicates: Optional[Union[Dict[str, Any], Sequence[str]]] = None,
    want_visual: bool = False,
    want_audio: bool = False,
    bin_path: str = DEFAULT_BIN,
) -> Dict[str, Any]:
    """Apply `propose` JSON calls to `start_patch` and verify the resulting `.inf` patch."""
    try:
        patched_text = apply_propose(start_patch, calls, bin_path)
    except Exception as exc:
        return {
            "ok": False,
            "compiled": False,
            "oracle_ok": False,
            "patched_text": "",
            "errors": [{"code": "E_PROPOSE_APPLY", "message": str(exc)}],
            "warnings": [],
            "frame_stats": [],
            "audio_summary": None,
            "pixel_diff": 0.0,
            "elapsed_ms": 0,
        }
    res = verify_patch(
        patched_text,
        want_visual=want_visual,
        want_audio=want_audio,
        predicates=predicates,
        bin_path=bin_path,
    )
    res["patched_text"] = patched_text
    return res


def batch_render_check(
    items: List[Dict[str, Any]],
    bin_path: str = DEFAULT_BIN,
    chunk_size: int = 32,
) -> List[Dict[str, Any]]:
    """Fast batched `--frame --batch` / `--audio-summary --batch` oracle over many patches.

    Each item is `{patch_text, mode: 'visual'|'audio'|'validate', predicates?: ...}`.
    Returns a list of result dicts aligned 1:1 with `items`. Temp files are deleted immediately.
    """
    results: List[Dict[str, Any]] = [
        {"ok": False, "compiled": False, "oracle_ok": False, "errors": [], "frame_stats": [], "audio_summary": None}
        for _ in items
    ]

    visual_idxs = [i for i, it in enumerate(items) if it.get("mode", "visual") == "visual"]
    audio_idxs = [i for i, it in enumerate(items) if it.get("mode") == "audio"]
    val_idxs = [i for i, it in enumerate(items) if it.get("mode") == "validate"]

    for idx in val_idxs:
        results[idx] = verify_patch(
            items[idx]["patch_text"],
            want_visual=False,
            want_audio=False,
            predicates=items[idx].get("predicates"),
            bin_path=bin_path,
        )

    # Batch visual items via `Infinite --frame ... --batch`
    for start in range(0, len(visual_idxs), chunk_size):
        chunk = visual_idxs[start : start + chunk_size]
        with tempfile.TemporaryDirectory(prefix="fc_batch_v_") as tmpdir:
            tmp = Path(tmpdir)
            first_idx = chunk[0]
            first_patch = tmp / f"p_{first_idx}.inf"
            first_patch.write_text(items[first_idx]["patch_text"], encoding="utf-8")
            first_dir = tmp / f"out_{first_idx}"
            first_dir.mkdir(parents=True, exist_ok=True)

            cmd = [
                bin_path,
                "--frame",
                str(first_patch),
                "0.2,1.0",
                str(first_dir) + "/",
                "--size",
                "128x128",
                "--isolated",
            ]
            batch_lines = []
            out_dirs = {first_idx: first_dir}
            patch_paths = {first_idx: first_patch}
            for idx in chunk[1:]:
                p = tmp / f"p_{idx}.inf"
                p.write_text(items[idx]["patch_text"], encoding="utf-8")
                od = tmp / f"out_{idx}"
                od.mkdir(parents=True, exist_ok=True)
                patch_paths[idx] = p
                out_dirs[idx] = od
                batch_lines.append(f"{p}\t{od}/")

            if batch_lines:
                list_file = tmp / "batch.txt"
                list_file.write_text("\n".join(batch_lines) + "\n", encoding="utf-8")
                cmd.extend(["--batch", str(list_file)])

            rc, out, err = _run_cmd(cmd, timeout=max(30.0, len(chunk) * 5.0))
            rep_first = _last_json_line(out)

            for idx in chunk:
                od = out_dirs[idx]
                pt = items[idx]["patch_text"]
                preds = items[idx].get("predicates")
                fstats: List[Dict[str, Any]] = []
                errs: List[Dict[str, Any]] = []
                compiled = False

                if idx == first_idx:
                    if rc == 0 and rep_first.get("ok", False):
                        compiled = True
                        fstats = rep_first.get("frame_stats", [])
                    else:
                        errs = rep_first.get("errors", [])
                else:
                    # `--batch` writes `<out_dir>.json` (or inside out_dir)
                    side_json = Path(str(od) + ".json")
                    if not side_json.exists():
                        side_json = od / "out.json"
                    if side_json.exists():
                        try:
                            j = json.loads(side_json.read_text(encoding="utf-8"))
                            if j.get("ok", False):
                                compiled = True
                                fstats = j.get("frame_stats", [])
                            else:
                                errs = j.get("errors", [])
                        except Exception as exc:
                            errs = [{"code": "E_JSON", "message": str(exc)}]
                    else:
                        # Fallback to individual verify_patch if batch sidecar missing
                        results[idx] = verify_patch(pt, want_visual=True, predicates=preds, bin_path=bin_path)
                        continue

                pdiff = 0.0
                if compiled and len(fstats) >= 2:
                    files = [fs.get("file", "") for fs in fstats]
                    if files[0] and files[-1] and os.path.exists(files[0]) and os.path.exists(files[-1]):
                        pdiff = _png_pixel_diff(files[0], files[-1])
                oracle_ok = True
                if compiled and preds:
                    oracle_ok, pfail = _evaluate_predicates(pt, fstats, None, pdiff, preds)
                    if not oracle_ok and any("motion_changes" in m for m in pfail):
                        # Re-verify in a fresh process in case `--batch` reused transport/LFO state
                        fresh = verify_patch(pt, want_visual=True, predicates=preds, bin_path=bin_path)
                        results[idx] = fresh
                        continue
                    for m in pfail:
                        errs.append({"code": "E_ORACLE", "message": m})
                results[idx] = {
                    "ok": compiled and oracle_ok,
                    "compiled": compiled,
                    "oracle_ok": oracle_ok,
                    "errors": errs,
                    "frame_stats": fstats,
                    "audio_summary": None,
                    "pixel_diff": round(pdiff, 5),
                }

    # Batch audio items via `Infinite --audio-summary ... --batch`
    for start in range(0, len(audio_idxs), chunk_size):
        chunk = audio_idxs[start : start + chunk_size]
        with tempfile.TemporaryDirectory(prefix="fc_batch_a_") as tmpdir:
            tmp = Path(tmpdir)
            first_idx = chunk[0]
            first_patch = tmp / f"p_{first_idx}.inf"
            first_patch.write_text(items[first_idx]["patch_text"], encoding="utf-8")
            first_json = tmp / f"a_{first_idx}.json"

            cmd = [
                bin_path,
                "--audio-summary",
                str(first_patch),
                str(first_json),
                "--duration",
                "1.2",
                "--isolated",
            ]
            batch_lines = []
            json_paths = {first_idx: first_json}
            for idx in chunk[1:]:
                p = tmp / f"p_{idx}.inf"
                p.write_text(items[idx]["patch_text"], encoding="utf-8")
                jp = tmp / f"a_{idx}.json"
                json_paths[idx] = jp
                batch_lines.append(f"{p}\t{jp}")

            if batch_lines:
                list_file = tmp / "batch.txt"
                list_file.write_text("\n".join(batch_lines) + "\n", encoding="utf-8")
                cmd.extend(["--batch", str(list_file)])

            rc, out, err = _run_cmd(cmd, timeout=max(30.0, len(chunk) * 5.0))
            rep_first = _last_json_line(out)

            for idx in chunk:
                jp = json_paths[idx]
                pt = items[idx]["patch_text"]
                preds = items[idx].get("predicates")
                asum: Optional[Dict[str, Any]] = None
                errs = []
                compiled = False

                if idx == first_idx:
                    if rc == 0 and rep_first.get("ok", False):
                        compiled = True
                        asum = rep_first.get("audio_summary")
                if not compiled and jp.exists():
                    try:
                        j = json.loads(jp.read_text(encoding="utf-8"))
                        if "audio_summary" in j:
                            compiled = j.get("ok", True)
                            asum = j.get("audio_summary")
                            errs = j.get("errors", [])
                        elif "sample_rate" in j:
                            compiled = True
                            asum = j
                        else:
                            errs = j.get("errors", [])
                    except Exception:
                        pass
                if not compiled and not errs:
                    results[idx] = verify_patch(pt, want_audio=True, predicates=preds, bin_path=bin_path)
                    continue

                oracle_ok = True
                if compiled and preds:
                    oracle_ok, pfail = _evaluate_predicates(pt, [], asum, 0.0, preds)
                    for m in pfail:
                        errs.append({"code": "E_ORACLE", "message": m})
                results[idx] = {
                    "ok": compiled and oracle_ok,
                    "compiled": compiled,
                    "oracle_ok": oracle_ok,
                    "errors": errs,
                    "frame_stats": [],
                    "audio_summary": asum,
                }

    return results


def compute_perceptual_reward(
    report: Dict[str, Any],
    domain: str = "visual",
    code: str = "",
) -> Dict[str, Any]:
    """Continuous graded perceptual reward in [0, 1] with anti-reward-hacking guards.

    R = 0.35 * R_compile + 0.25 * R_media + 0.20 * R_dynamics + 0.20 * R_headroom
        - 0.40 * R_clip_or_black - 0.30 * R_hack
    """
    compiled = bool(report.get("compiled", report.get("ok", False)))
    if not compiled:
        return {
            "reward": 0.0,
            "compiled": False,
            "oracle_ok": False,
            "components": {
                "r_compile": 0.0,
                "r_media": 0.0,
                "r_dynamics": 0.0,
                "r_headroom": 0.0,
                "r_clip_black": 0.0,
                "r_hack": 0.0,
            },
            "flags": ["compile_failed"],
        }

    oracle_ok = bool(report.get("oracle_ok", True))
    r_compile = 1.0 if oracle_ok else 0.65
    r_media = 0.0
    r_dynamics = 0.0
    r_headroom = 0.0
    r_clip_black = 0.0
    r_hack = 0.0
    flags: List[str] = []

    asum = report.get("audio_summary")
    fstats = report.get("frame_stats") or []
    pixel_diff = float(report.get("pixel_diff", 0.0) or 0.0)
    dom = (domain or "").lower()

    if asum:
        raw_rms = asum.get("rms_dbfs")
        rms_seq = raw_rms if isinstance(raw_rms, (list, tuple)) else ([raw_rms] if raw_rms is not None else [])
        rms_vals = [float(x) for x in rms_seq if isinstance(x, (int, float)) and math.isfinite(x)]
        rms_db = max(rms_vals) if rms_vals else -120.0
        peak_val = asum.get("sample_peak_dbfs")
        peak_db = float(peak_val) if isinstance(peak_val, (int, float)) and math.isfinite(peak_val) else -120.0
        silence_ratio = float(asum.get("silence_ratio", 1.0) or 0.0)
        non_finite = int(asum.get("non_finite_frames", 0) or 0)
        onsets = int(asum.get("onset_count_estimate", 0) or 0)
        crest_db = peak_db - rms_db

        # Audio presence + LUFS/RMS target zone [-26, -8]
        if silence_ratio <= 0.25 and rms_db > -55.0:
            dist = 0.0 if (-26.0 <= rms_db <= -8.0) else min(1.0, min(abs(rms_db + 26.0), abs(rms_db + 8.0)) / 18.0)
            r_media = max(0.0, (1.0 - 0.5 * dist) * (1.0 - min(1.0, silence_ratio)))
        else:
            flags.append(f"silent_or_quiet(rms={rms_db:.1f},silence={silence_ratio:.2f})")
            r_clip_black = max(r_clip_black, 1.0)

        # Dynamics & headroom
        r_dynamics = min(1.0, 0.35 + 0.15 * min(onsets, 4) + (0.25 if crest_db >= 2.0 else 0.0))
        if peak_db <= -0.5:
            r_headroom = 1.0 if peak_db >= -18.0 else 0.6
        else:
            r_clip_black = max(r_clip_black, min(1.0, (peak_db + 0.5) / 3.0 + 0.5))
            flags.append(f"audio_clipping(peak_db={peak_db:.2f})")

        # Anti-hack: non-finite samples or DC/constant square wall-of-sound (crest < 1.5 dB when loud)
        if non_finite > 0:
            r_hack = 1.0
            flags.append(f"non_finite_audio({non_finite})")
        elif rms_db > -20.0 and crest_db < 1.5:
            r_hack = 0.8
            flags.append(f"dc_or_wall_of_sound(crest_db={crest_db:.2f})")

    elif fstats:
        lumas = [float(f.get("mean_luma", 0.0) or 0.0) for f in fstats]
        mean_luma = sum(lumas) / max(1, len(lumas))
        best_rng = max(float(f.get("max_luma", 0.0) or 0.0) - float(f.get("min_luma", 0.0) or 0.0) for f in fstats)
        rgb0 = fstats[0].get("mean_rgb") or [0.0, 0.0, 0.0]
        rgb_spread = max(rgb0) - min(rgb0) if len(rgb0) == 3 else 0.0

        # Luminance window [14/255, 228/255] ~ [0.055, 0.894]
        if 0.055 <= mean_luma <= 0.894:
            center_score = 1.0 - min(1.0, abs(mean_luma - 0.38) / 0.55)
            r_media = max(0.3, center_score)
        else:
            r_clip_black = max(r_clip_black, 1.0)
            flags.append(f"black_or_blown_frame(mean_luma={mean_luma:.4f})")

        # Detail & chromatic range
        rng_score = min(1.0, best_rng / 0.45)
        chroma_score = min(1.0, rgb_spread / 0.12)
        r_dynamics = 0.7 * rng_score + 0.3 * chroma_score
        if best_rng <= 0.04:
            r_hack = max(r_hack, 0.6)
            flags.append(f"flat_frame(luma_range={best_rng:.4f})")

        # Motion delta headroom [0.005, 0.45]
        if len(fstats) >= 2:
            if 0.004 <= pixel_diff <= 0.45:
                r_headroom = 1.0
            elif pixel_diff > 0.55:
                r_hack = max(r_hack, 0.8)
                flags.append(f"noise_flicker_hack(pixel_diff={pixel_diff:.3f})")
            else:
                r_headroom = 0.4
        else:
            r_headroom = 0.7

        # Anti-hack: pure rand()/noise() without any spatial coordinate usage in Field kernels
        code_low = (code or "").strip()
        if code_low and dom in ("visual", "3d") and ("rand(" in code_low or "random(" in code_low):
            has_spatial = any(tok in code_low for tok in ("uv", "xy", " P", "P.", "sd", "sin(", "cos("))
            if not has_spatial:
                r_hack = max(r_hack, 1.0)
                flags.append("white_noise_reward_hack")
    else:
        # Graph/patch compile-only check without media telemetry
        r_media = 1.0 if oracle_ok else 0.4
        r_dynamics = 1.0 if oracle_ok else 0.4
        r_headroom = 1.0 if oracle_ok else 0.4

    raw = (
        0.35 * r_compile
        + 0.25 * r_media
        + 0.20 * r_dynamics
        + 0.20 * r_headroom
        - 0.40 * r_clip_black
        - 0.30 * r_hack
    )
    reward = round(max(0.0, min(1.0, raw)), 4)
    return {
        "reward": reward,
        "compiled": True,
        "oracle_ok": oracle_ok,
        "components": {
            "r_compile": round(r_compile, 4),
            "r_media": round(r_media, 4),
            "r_dynamics": round(r_dynamics, 4),
            "r_headroom": round(r_headroom, 4),
            "r_clip_black": round(r_clip_black, 4),
            "r_hack": round(r_hack, 4),
        },
        "flags": flags,
    }


def score_completion(task: Dict[str, Any], completion: str, bin_path: str = DEFAULT_BIN) -> Dict[str, Any]:
    """Unified GRPO/RLVR scorer combining headless Infinite oracles and perceptual reward."""
    code = completion.strip()
    kind = str(task.get("kind") or "")
    domain = str(task.get("domain") or KIND_META.get(kind, {}).get("domain", "visual"))
    predicates = task.get("predicates")
    want_render = bool(task.get("want_render") or task.get("want_visual") or domain in ("visual", "3d", "sound"))

    if kind == "propose" or task.get("start_patch"):
        rep = verify_propose(task.get("start_patch") or "", code, predicates=predicates, bin_path=bin_path)
    elif kind in KIND_META:
        rep = verify_code(code, kind=kind, want_render=want_render, predicates=predicates, bin_path=bin_path)
    else:
        rep = verify_patch(
            code,
            want_visual=(domain in ("visual", "3d")),
            want_audio=(domain == "sound"),
            predicates=predicates,
            bin_path=bin_path,
        )
    graded = compute_perceptual_reward(rep, domain=domain, code=code)
    return {**graded, "passed": bool(rep.get("ok")), "errors": rep.get("errors", [])}
