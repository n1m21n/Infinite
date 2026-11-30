#!/usr/bin/env python3
"""Mark parity-map.tsv rows out, with the reason.

    python3 tools/3dview_parity_out.py "reason" KEY...
"""
import os
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
def _plan_dir(root):
    """The 3D View plan: docs/plans/3d-view moved to the private internal/plans/3d-view (git-ignored). A worktree has
    no internal/, so the main checkout's copy (next to the shared .git) is used."""
    import subprocess as _sp
    cands = [os.path.join(root, "internal", "plans", "3d-view")]
    try:
        common = _sp.run(["git", "-C", root, "rev-parse", "--git-common-dir"], capture_output=True, text=True).stdout.strip()
        if common:
            cands.append(os.path.join(os.path.dirname(os.path.abspath(os.path.join(root, common))), "internal", "plans", "3d-view"))
    except Exception:
        pass
    cands.append(os.path.join(root, "docs", "plans", "3d-view"))
    return next((c for c in cands if os.path.exists(os.path.join(c, "parity-map.tsv"))), cands[-1])


MAP = os.path.join(_plan_dir(ROOT), "parity-map.tsv")


def main():
    if len(sys.argv) < 3:
        sys.exit(__doc__)
    why, keys = sys.argv[1], set(sys.argv[2:])
    rows, hit = open(MAP).read().split("\n"), set()
    for i, r in enumerate(rows):
        f = r.split("\t")
        if f[0] in keys:
            rows[i] = f"{f[0]}\tout\t{why}"
            hit.add(f[0])
    if keys - hit:
        sys.exit(f"not in map: {sorted(keys - hit)}")
    open(MAP, "w").write("\n".join(rows))
    print(f"{len(hit)} rows -> out")


main()
