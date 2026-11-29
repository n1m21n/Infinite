#!/usr/bin/env python3
"""Dedent function bodies the View2D split left one level deep.

split_view2d.py moves each function out of a namespace block, so its signature lands at column 0 while its
body keeps the old 3-space indent. For every column-0 signature followed by a "   {" line, this shifts the
lines up to the matching "   }" left by 3. A function holding a raw string literal is left alone, so
only whitespace outside string literals ever changes.

Usage: python3 tools/refactor/dedent_split.py src/app/panels/View2D*.cpp src/app/panels/View2DInternal.h
"""
import re
import sys

SIG = re.compile(r"^[A-Za-z_][^;]*\)\s*(const)?\s*$")


def dedent(lines):
    out, i, n = [], 0, 0
    while i < len(lines):
        line = lines[i]
        if SIG.match(line) and i + 1 < len(lines) and lines[i + 1] == "   {":
            end = next((j for j in range(i + 2, len(lines)) if lines[j] == "   }"), None)
            body = lines[i + 1:end + 1] if end else []
            if end and not any('R"' in b for b in body):
                out.append(line)
                out += [b[3:] if b.startswith("   ") else b for b in body]
                i, n = end + 1, n + 1
                continue
        out.append(line)
        i += 1
    return out, n


for path in sys.argv[1:]:
    text = open(path, encoding="utf-8").read()
    lines, n = dedent(text.split("\n"))
    open(path, "w", encoding="utf-8").write("\n".join(lines))
    print(f"{path}: {n} function(s) dedented")
