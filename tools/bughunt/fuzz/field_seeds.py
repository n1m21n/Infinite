#!/usr/bin/env python3
"""Seed corpus for fuzz_field: every shipped Field preset, prefixed with the
harness host byte (0 pixel, 1 element, 2 sample, 3 notes, 4 spectral), plus
the expression corpus as one-line sample kernels.

  field_seeds.py ROOT OUT_DIR
"""
import ast
import os
import sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "..", "tools"))
from field_patcher_presets import entries, table_text  # noqa: E402

HOSTS = {"FieldPixelNode": 0, "FieldElementNode": 1, "FieldPrimitiveNode": 1, "FieldSampleNode": 2,
         "FieldSynthNode": 2, "FieldNotesNode": 3, "SpectralFieldNode": 4}


def literal(group):
    """Adjacent C string literals -> one Python string (the presets use only simple escapes)."""
    out = ""
    for tok in group.split('" "'):
        tok = tok if tok.startswith('"') else '"' + tok
        tok = tok if tok.endswith('"') else tok + '"'
        out += ast.literal_eval(tok)
    return out


def main():
    root, out = sys.argv[1], sys.argv[2]
    os.makedirs(out, exist_ok=True)
    n = 0
    for stem, host in HOSTS.items():
        path = os.path.join(root, "src", "nodes", stem + ".cpp")
        src = open(path, encoding="utf-8").read()
        for i, (_, code) in enumerate(entries(table_text(src, path), path)):
            try:
                text = literal(code)
            except (ValueError, SyntaxError):
                continue
            open(os.path.join(out, f"seed_{stem}_{i}"), "wb").write(bytes([host]) + text.encode())
            n += 1
    corpus = os.path.join(root, "tests", "field", "corpus.txt")
    if os.path.exists(corpus):
        for i, ln in enumerate(open(corpus, encoding="utf-8")):
            if ln.startswith("#") or "|" not in ln:
                continue
            expr = ln.split("|")[0].strip()
            if expr:
                open(os.path.join(out, f"seed_expr_{i}"), "wb").write(b"\x02" + f"out = {expr}\n".encode())
                n += 1
    print(f"field_seeds: {n} seeds -> {out}")


if __name__ == "__main__":
    main()
