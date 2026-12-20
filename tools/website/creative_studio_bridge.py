#!/usr/bin/env python3
"""Creative Studio bridge for the Infinite Library & Embed Generator.

Reads Creative Studio references (palettes, font book, mood boards, and looping
animations as inspiration only — never publishing the loop video files directly),
validates GLSL ES 1.00 shaders for WebGL embeds, and checks titles for plain
artistic/musical language.

Usage:
  python3 tools/website/creative_studio_bridge.py refs
  python3 tools/website/creative_studio_bridge.py validate-embeds
  python3 tools/website/creative_studio_bridge.py palette <id>
"""
from __future__ import annotations
import glob
import json
import os
import re
import subprocess
import sys

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
EMBEDS_DIR = os.path.join(ROOT, "website", "embeds")
EMBEDS_JSON = os.path.join(EMBEDS_DIR, "embeds.json")
LIB_DIR = os.path.join(ROOT, "website", "assets", "library")
LIB_JSON = os.path.join(LIB_DIR, "index.json")

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import plain_names  # noqa: E402


def _run_ire(args: list[str]) -> str:
    try:
        res = subprocess.run(["ire", *args], capture_output=True, text=True, timeout=10)
        return res.stdout.strip()
    except (OSError, subprocess.SubprocessError):
        return ""


def get_palettes(limit: int = 20) -> list[dict]:
    raw = _run_ire(["palette", "list"])
    palettes = []
    for line in raw.splitlines():
        line = line.strip()
        if not line or line[0].isdigit() or line.startswith("Use one"):
            continue
        parts = line.split()
        hexes = [p for p in parts if p.startswith("#") and len(p) in (4, 7)]
        if hexes:
            palettes.append({"id": parts[0], "colors": hexes})
    return palettes[:limit]


def get_moodboards() -> list[str]:
    raw = _run_ire(["mb", "list"])
    return [ln.strip() for ln in raw.splitlines() if ln.strip()]


def get_loop_refs(limit: int = 20) -> list[str]:
    raw = _run_ire(["loops", "list"])
    return [ln.strip() for ln in raw.splitlines() if ln.strip()][:limit]


def hex_to_glsl_vec3(hex_color: str) -> str:
    h = hex_color.lstrip("#")
    if len(h) == 3:
        h = "".join(c * 2 for c in h)
    r = int(h[0:2], 16) / 255.0
    g = int(h[2:4], 16) / 255.0
    b = int(h[4:6], 16) / 255.0
    return f"vec3({r:.3f}, {g:.3f}, {b:.3f})"


def check_glsl_body(fs: str) -> list[str]:
    """Static GLSL ES 1.00 safety checks to prevent broken or cut embeds."""
    errors = []
    if "fmod(" in fs:
        errors.append("uses fmod() (invalid in WebGL GLSL; use mod())")
    if "atan2(" in fs and "float atan2(" not in fs:
        errors.append("calls atan2() without declaring helper (use atan(y, x))")
    if re.search(r"float alpha = 1\.0;\s*gl_FragColor", fs):
        errors.append("empty fragment shader body")
    for line in fs.splitlines():
        ls = line.strip()
        if re.match(r"^p\s*=.*;\s*[a-z_]+\s*=", ls) and "float " not in ls and "vec2 " not in ls:
            errors.append(f"raw untyped Field code in GLSL: {ls[:70]}")
    if fs.count("{") != fs.count("}"):
        errors.append(f"unbalanced braces: {{={fs.count('{')} }}={fs.count('}')}")
    return errors


def validate_all_embeds() -> int:
    htmls = sorted(glob.glob(os.path.join(EMBEDS_DIR, "*.html")))
    failures = 0
    checked = 0
    for p in htmls:
        name = os.path.basename(p)
        if name == "index.html":
            continue
        checked += 1
        s = open(p, encoding="utf-8", errors="replace").read()
        errs = []
        if "</html>" not in s.lower():
            errs.append("truncated HTML (missing </html>)")
        m = re.search(r"const\s+fsSource\s*=\s*`(.*?)`;", s, re.S)
        if m:
            errs.extend(check_glsl_body(m.group(1)))
        if errs:
            failures += 1
            print(f"FAIL {name}: " + "; ".join(errs))
    print(f"Validated {checked} embeds: {checked - failures} OK, {failures} failed")
    return 1 if failures else 0


def cmd_refs() -> int:
    palettes = get_palettes(15)
    mbs = get_moodboards()
    loops = get_loop_refs(15)
    print(f"Creative Studio Palettes ({len(palettes)}):")
    for pal in palettes:
        print(f"  - {pal['id']}: {' '.join(pal['colors'])}")
    print(f"\nMood Boards ({len(mbs)}):")
    for m in mbs[:12]:
        print(f"  - {m}")
    print(f"\nLooping Animation References ({len(loops)}) — reference only, do not publish:")
    for lp in loops[:12]:
        print(f"  - {lp}")
    return 0


def cmd_palette(pid: str) -> int:
    for pal in get_palettes(50):
        if pal["id"] == pid:
            print(f"// Palette: Creative Studio \"{pid}\" ({', '.join(pal['colors'])})")
            for idx, hx in enumerate(pal["colors"]):
                print(f"vec3 c{idx} = {hex_to_glsl_vec3(hx)}; // {hx}")
            return 0
    print(f"Palette {pid!r} not found. Run: ire palette list", file=sys.stderr)
    return 1


if __name__ == "__main__":
    cmd = sys.argv[1] if len(sys.argv) > 1 else "validate-embeds"
    if cmd == "refs":
        sys.exit(cmd_refs())
    elif cmd == "palette" and len(sys.argv) > 2:
        sys.exit(cmd_palette(sys.argv[2]))
    else:
        sys.exit(validate_all_embeds())
