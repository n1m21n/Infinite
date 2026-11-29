#!/usr/bin/env python3
"""Every hand-drawn shape / text call left outside a `// ui-content-begin` region, with the function it sits in.
B3 of docs/plans/one-kit: what this prints is interface chrome still drawn by hand (to move onto kit parts), or
canvas content not yet tagged.

    python3 tools/design/hand_draw_map.py                      # per-file counts, worst first
    python3 tools/design/hand_draw_map.py src/app/panels/ChatPanel.cpp   # every hit: line, function, call
"""
import re
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import kit          # noqa: E402
import ratchet      # noqa: E402

ROOT = Path(__file__).resolve().parents[2]
RX = {k: ratchet.LINTS["ctl_" + k][0] for k in ("hand_shapes", "hand_text")}
FUNC = re.compile(r"^[ \t]*(?:static\s+|inline\s+)*[\w:<>*&,\s]+?\b([A-Za-z_]\w*)\s*\([^;{}]*\)\s*(?:const\s*)?\{?\s*$")


def hits(rel):
    text = kit.content_out((ROOT / rel).read_text(errors="ignore"))
    lines = text.split("\n")
    func = "?"
    out = []
    for i, ln in enumerate(lines, 1):
        m = FUNC.match(ln)
        if m and m.group(1) not in ("if", "for", "while", "switch", "return"):
            func = m.group(1)
        for kind, rx in RX.items():
            for _ in rx.finditer(ln):
                out.append((i, func, kind, ln.strip()))
    return out


def main():
    if len(sys.argv) > 1:
        for rel in sys.argv[1:]:
            for i, func, kind, src in hits(rel):
                print(f"{rel}:{i}\t{func}\t{kind[5:]}\t{src[:140]}")
        return
    rows = []
    for f in sorted((ROOT / "src/app").rglob("*")):
        if f.suffix not in (".cpp", ".h", ".mm"):
            continue
        rel = str(f.relative_to(ROOT))
        if any(rel.startswith(a) for a in ratchet.LINTS["ctl_hand_shapes"][1]):
            continue
        h = hits(rel)
        if h:
            rows.append((len(h), rel, sum(1 for x in h if x[2] == "hand_shapes"), sum(1 for x in h if x[2] == "hand_text")))
    for n, rel, s, t in sorted(rows, reverse=True):
        print(f"{n:4d}  shapes {s:3d}  text {t:3d}  {rel}")


if __name__ == "__main__":
    main()
