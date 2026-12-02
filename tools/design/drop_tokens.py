#!/usr/bin/env python3
"""Remove tokens nothing in src/ uses any more from surfaces.json / tokens.json, line by line (keeps the file's
own formatting), then rebuild Tokens.gen.h. A token still used anywhere in src/ is refused.

    python3 tools/design/drop_tokens.py mixer_pot_gap desk_tag_em ...
"""
import json
import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
FILES = [ROOT / "src/app/ui/design/surfaces.json", ROOT / "src/app/ui/design/tokens.json"]


def blocks(lines):
    """(name, first, last) for every '"name": {' object, by brace depth."""
    out = []
    for i, ln in enumerate(lines):
        m = re.match(r'\s*"(\w+)": \{', ln)
        if not m:
            continue
        depth = 0
        for j in range(i, len(lines)):
            depth += lines[j].count("{") - lines[j].count("}")
            if depth == 0:
                out.append((m.group(1), i, j))
                break
    return out


def used(tok):
    r = subprocess.run(["git", "grep", "-lw", tok, "--", "src"], cwd=ROOT, capture_output=True, text=True)
    return [f for f in r.stdout.split() if not f.endswith("Tokens.gen.h")]


def main():
    names = sys.argv[1:]
    for t in names:
        if used(t):
            sys.exit(f"{t} is still used: {used(t)}")
    text = {f: f.read_text().split("\n") for f in FILES}
    drops = {f: [] for f in FILES}
    for t in names:
        hits = []
        for f, L in text.items():
            for name, a, b in blocks(L):
                if not t.startswith(name + "_"):
                    continue
                key = t[len(name) + 1:]
                hits += [(f, i) for i in range(a + 1, b) if re.match(r'\s*"%s":' % re.escape(key), L[i])]
        hits = sorted(set(hits))
        if len(hits) != 1:
            sys.exit(f"{t}: {len(hits)} definitions found, expected 1")
        drops[hits[0][0]].append(hits[0][1])
    for f, idx in drops.items():
        L = text[f]
        for i in sorted(idx, reverse=True):
            if not L[i].rstrip().endswith(",") and L[i - 1].rstrip().endswith(","):
                L[i - 1] = L[i - 1].rstrip()[:-1]
            del L[i]
        s = "\n".join(L)
        json.loads(s)
        if idx:
            f.write_text(s)
    subprocess.run([sys.executable, str(ROOT / "tools/design/build_tokens.py")], check=True)
    print(f"dropped {len(names)} tokens")


if __name__ == "__main__":
    main()
