#!/usr/bin/env python3
"""Extract shipped Field Pixel presets (Corpus P) from src/nodes/FieldPixelNode.cpp.

Tags each preset for Scope (Section 3 of README.md):
  - uses_time: references t, dt, frame, or age
  - uses_state: declares pixel `state` (out of scope)
  - uses_image_input: declares `input pixel image` (out of scope)
  - in_scope: uses_time and not uses_state and not uses_image_input
"""
import json
import os
import re
import sys

SCRIPT_DIR = os.path.dirname(os.path.abspath(__file__))
STUDY_DIR = os.path.dirname(SCRIPT_DIR)
REPO_ROOT = os.path.abspath(os.path.join(STUDY_DIR, "..", "..", ".."))
SRC_FILE = os.path.join(REPO_ROOT, "src", "nodes", "FieldPixelNode.cpp")
OUT_FILE = os.path.join(STUDY_DIR, "corpus", "P.json")


def decode_cpp_string(raw):
    # Join adjacent C++ string literals inside one expression.
    parts = re.findall(r'"((?:[^"\\]|\\.)*)"', raw)
    joined = "".join(parts)
    return (
        joined.replace("\\n", "\n")
        .replace("\\t", "\t")
        .replace('\\"', '"')
        .replace("\\\\", "\\")
    )


def strip_comments(code):
    return "\n".join(line.split("#", 1)[0] for line in code.splitlines())


def extract_presets(src_text):
    m = re.search(
        r"const std::vector<FieldPixelNode::Preset>& FieldPixelNode::Presets\(\)\s*\{\s*"
        r"static const std::vector<Preset> kPresets = \{(.*?)\n\s*\};\s*return kPresets;",
        src_text,
        re.DOTALL,
    )
    if not m:
        raise RuntimeError("Could not locate FieldPixelNode::Presets() in FieldPixelNode.cpp")
    body = m.group(1)

    # Match each { "Name", "code..." } entry at top level of kPresets.
    entries = []
    i = 0
    n = len(body)
    while i < n:
        start = body.find("{", i)
        if start == -1:
            break
        # Find matching } outside quotes.
        depth = 0
        in_str = False
        esc = False
        j = start
        while j < n:
            ch = body[j]
            if in_str:
                if esc:
                    esc = False
                elif ch == "\\":
                    esc = True
                elif ch == '"':
                    in_str = False
            else:
                if ch == '"':
                    in_str = True
                elif ch == "{":
                    depth += 1
                elif ch == "}":
                    depth -= 1
                    if depth == 0:
                        break
            j += 1
        chunk = body[start + 1 : j].strip()
        i = j + 1
        # Split first string literal (name) from the remaining string literal(s) (code).
        m_name = re.match(r'^"((?:[^"\\]|\\.)*)"\s*,\s*(.+)$', chunk, re.DOTALL)
        if not m_name:
            continue
        name = decode_cpp_string('"' + m_name.group(1) + '"')
        code = decode_cpp_string(m_name.group(2))
        uncommented = strip_comments(code)
        uses_time = bool(re.search(r"\b(t|dt|frame|age)\b", uncommented))
        uses_state = bool(re.search(r"\bstate\s+", uncommented))
        uses_image_input = bool(re.search(r"\binput\s+pixel\s+image\b", uncommented))
        entries.append({
            "id": f"P-{len(entries):02d}",
            "name": name,
            "uses_time": uses_time,
            "uses_state": uses_state,
            "uses_image_input": uses_image_input,
            "in_scope": uses_time and not uses_state and not uses_image_input,
            "code": code,
        })
    return entries


def main():
    text = open(SRC_FILE, encoding="utf-8").read()
    presets = extract_presets(text)
    os.makedirs(os.path.dirname(OUT_FILE), exist_ok=True)
    with open(OUT_FILE, "w", encoding="utf-8") as f:
        json.dump(presets, f, indent=2)
        f.write("\n")
    in_scope = [p for p in presets if p["in_scope"]]
    print(
        f"Extracted {len(presets)} shipped Field Pixel presets -> {OUT_FILE} "
        f"({len(in_scope)} in scope: uses_time, no state, no image input; "
        f"{sum(p['uses_state'] for p in presets)} state, "
        f"{sum(p['uses_image_input'] for p in presets)} image-input, "
        f"{sum(not p['uses_time'] for p in presets)} static)"
    )
    return 0


if __name__ == "__main__":
    sys.exit(main())
