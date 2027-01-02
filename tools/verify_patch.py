#!/usr/bin/env python3
"""verify_patch.py - fast static + structural verifier for Infinite .inf patches.

Designed for AI patch agents, CI checks, and human scripts so broken patches
(syntax errors, dangling wires, disconnected sinks, NaN params, stacked layout)
are caught in <20 ms before spinning up the full GUI/headless binary.

Usage:
    python3 tools/verify_patch.py <patch.inf> [--json] [--fix-layout] [--live]
    python3 tools/verify_patch.py --all <dir> [--json]
"""

from __future__ import annotations

import argparse
import glob
import json
import math
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path
from typing import Any

WIRE_TAGS = ("cable", "geo", "aud", "note")
SINK_TYPES = {"Output", "Audio Out", "Syphon Out", "Projection", "Viewport", "Field Graph"}
NODE_HEADER_RE = re.compile(r"^node\s+(\S+)\s+(\S+)\s+(.+?)\s*$")
FLOAT_PARAM_RE = re.compile(r"^\s+f\s+(\S+)\s+(\S+)\s*$")
POS_RE = re.compile(r"^\s+pos\s+(\S+)\s+(\S+)\s*$")
ID_RE = re.compile(r"^\s+id\s+(\S+)\s*$")


def _parse_float(token: str) -> float | None:
    try:
        return float(token)
    except ValueError:
        return None


def verify_patch_text(text: str, path: str = "<memory>") -> dict[str, Any]:
    lines = text.splitlines()
    errors: list[dict[str, Any]] = []
    warnings: list[dict[str, Any]] = []
    repairs: list[str] = []

    if not lines or not lines[0].strip().startswith("infinite-patch"):
        errors.append({
            "code": "E_HEADER",
            "line": 1,
            "message": "missing 'infinite-patch <version>' header on line 1",
        })
        repairs.append("Add 'infinite-patch 1' as the first line.")

    nodes: list[dict[str, Any]] = []
    by_ref: dict[str, dict[str, Any]] = {}
    seen_indices: set[str] = set()
    seen_ids: set[str] = set()

    in_node: dict[str, Any] | None = None
    wire_lines: list[tuple[int, str, list[str]]] = []

    for lineno, raw in enumerate(lines, start=1):
        stripped = raw.strip()
        if not stripped or stripped.startswith("#"):
            continue

        if in_node is not None:
            if stripped == "end":
                nodes.append(in_node)
                in_node = None
                continue

            if stripped.startswith("node "):
                errors.append({
                    "code": "E_UNCLOSED_NODE",
                    "line": in_node["line"],
                    "message": f"node '{in_node['index']}' ({in_node['type']}) missing 'end' before line {lineno}",
                })
                repairs.append(f"Add missing 'end' for node {in_node['index']} before line {lineno}.")
                nodes.append(in_node)
                in_node = None
                # fall through to parse this node line
            else:
                m_id = ID_RE.match(raw)
                if m_id:
                    nid = m_id.group(1)
                    if nid in seen_ids:
                        errors.append({
                            "code": "E_DUP_ID",
                            "line": lineno,
                            "message": f"duplicate symbolic id '{nid}'",
                        })
                        repairs.append(f"Rename duplicate node id '{nid}' so every id is unique.")
                    seen_ids.add(nid)
                    in_node["id"] = nid
                    by_ref[nid] = in_node
                    continue

                m_pos = POS_RE.match(raw)
                if m_pos:
                    px = _parse_float(m_pos.group(1))
                    py = _parse_float(m_pos.group(2))
                    if px is None or py is None or not (math.isfinite(px) and math.isfinite(py)):
                        errors.append({
                            "code": "E_NONFINITE_POS",
                            "line": lineno,
                            "message": f"non-finite pos on node '{in_node['index']}'",
                        })
                        repairs.append(f"Replace non-finite pos on node '{in_node['index']}' or run patch-layout.py.")
                    else:
                        in_node["pos"] = (px, py)
                    continue

                m_f = FLOAT_PARAM_RE.match(raw)
                if m_f:
                    pname, pval_s = m_f.group(1), m_f.group(2)
                    pval = _parse_float(pval_s)
                    if pval is None or not math.isfinite(pval):
                        errors.append({
                            "code": "E_NONFINITE_PARAM",
                            "line": lineno,
                            "node": in_node["index"],
                            "param": pname,
                            "message": f"non-finite float param '{pname}' = '{pval_s}' on node '{in_node['index']}'",
                        })
                        repairs.append(f"Set param '{pname}' on node '{in_node['index']}' to a finite number.")
                continue

        if stripped.startswith("infinite-patch"):
            continue

        if stripped == "end":
            errors.append({
                "code": "E_STRAY_END",
                "line": lineno,
                "message": "stray 'end' outside a node block",
            })
            repairs.append(f"Remove stray 'end' on line {lineno}.")
            continue

        if stripped.startswith("node "):
            m = NODE_HEADER_RE.match(stripped)
            if not m:
                errors.append({
                    "code": "E_MALFORMED_NODE",
                    "line": lineno,
                    "message": f"malformed node header: {stripped}",
                })
                repairs.append(f"Fix node header syntax on line {lineno}: 'node <index> <category> <type>'.")
                continue
            idx, cat, typ = m.group(1), m.group(2), m.group(3)
            if idx in seen_indices:
                errors.append({
                    "code": "E_DUP_INDEX",
                    "line": lineno,
                    "message": f"duplicate node index '{idx}'",
                })
                repairs.append(f"Assign a unique index instead of duplicate '{idx}'.")
            seen_indices.add(idx)
            in_node = {
                "index": idx,
                "id": None,
                "category": cat,
                "type": typ,
                "line": lineno,
                "pos": None,
            }
            by_ref[idx] = in_node
            continue

        parts = stripped.split()
        tag = parts[0]
        if tag in WIRE_TAGS or tag in ("mod", "expr"):
            wire_lines.append((lineno, tag, parts))

    if in_node is not None:
        errors.append({
            "code": "E_UNCLOSED_NODE",
            "line": in_node["line"],
            "message": f"node '{in_node['index']}' ({in_node['type']}) missing closing 'end' at EOF",
        })
        repairs.append(f"Add closing 'end' for node '{in_node['index']}' at end of file.")
        nodes.append(in_node)

    # Validate wires and build reverse adjacency (dst -> [src]) for reachability.
    feeders: dict[str, list[str]] = {n["index"]: [] for n in nodes}
    wire_count = 0
    for lineno, tag, parts in wire_lines:
        if tag in WIRE_TAGS:
            # dst slot src [output]
            if len(parts) < 4:
                errors.append({
                    "code": "E_MALFORMED_WIRE",
                    "line": lineno,
                    "message": f"malformed '{tag}' wire (expected '{tag} <dst> <slot> <src> [out]')",
                })
                continue
            dst_ref, src_ref = parts[1], parts[3]
            if dst_ref not in by_ref:
                errors.append({
                    "code": "E_DANGLING_WIRE",
                    "line": lineno,
                    "message": f"'{tag}' wire references unknown destination node '{dst_ref}'",
                })
                repairs.append(f"Fix or remove '{tag}' wire on line {lineno} referencing missing node '{dst_ref}'.")
            if src_ref not in by_ref:
                errors.append({
                    "code": "E_DANGLING_WIRE",
                    "line": lineno,
                    "message": f"'{tag}' wire references unknown source node '{src_ref}'",
                })
                repairs.append(f"Fix or remove '{tag}' wire on line {lineno} referencing missing node '{src_ref}'.")
            if dst_ref in by_ref and src_ref in by_ref:
                feeders[by_ref[dst_ref]["index"]].append(by_ref[src_ref]["index"])
                wire_count += 1
        elif tag == "mod":
            # mod dst param src [amount ...]
            if len(parts) < 4:
                errors.append({
                    "code": "E_MALFORMED_WIRE",
                    "line": lineno,
                    "message": "malformed 'mod' wire (expected 'mod <dst> <param> <src> ...')",
                })
                continue
            dst_ref, src_ref = parts[1], parts[3]
            if dst_ref not in by_ref:
                errors.append({
                    "code": "E_DANGLING_WIRE",
                    "line": lineno,
                    "message": f"'mod' wire references unknown destination node '{dst_ref}'",
                })
            if src_ref not in by_ref:
                errors.append({
                    "code": "E_DANGLING_WIRE",
                    "line": lineno,
                    "message": f"'mod' wire references unknown source node '{src_ref}'",
                })
            if dst_ref in by_ref and src_ref in by_ref:
                feeders[by_ref[dst_ref]["index"]].append(by_ref[src_ref]["index"])
                wire_count += 1
        elif tag == "expr":
            # expr dst param <formula...>
            if len(parts) >= 2 and parts[1] not in by_ref:
                errors.append({
                    "code": "E_DANGLING_WIRE",
                    "line": lineno,
                    "message": f"'expr' references unknown destination node '{parts[1]}'",
                })

    # Sink & reachability check (mirrors PatchReach::UnreachableNodes).
    non_comment = [n for n in nodes if n["type"] != "Comment"]
    sinks = [n for n in non_comment if n["type"] in SINK_TYPES]
    if non_comment and not sinks:
        warnings.append({
            "code": "W_NO_SINK",
            "message": "patch has no Output or Audio Out sink node",
        })
        repairs.append("Add an 'Utility Output' or 'Utility Audio Out' node and wire the signal chain into it.")

    reached: set[str] = set()
    stack = [s["index"] for s in sinks]
    while stack:
        cur = stack.pop()
        if cur in reached:
            continue
        reached.add(cur)
        for src_idx in feeders.get(cur, ()):
            if src_idx not in reached:
                stack.append(src_idx)

    unreachable = [
        {"node": n["index"], "id": n["id"], "type": n["type"]}
        for n in non_comment
        if n["index"] not in reached
    ]
    if sinks and unreachable:
        warnings.append({
            "code": "W_UNREACHABLE",
            "count": len(unreachable),
            "nodes": unreachable,
            "message": f"{len(unreachable)} node(s) do not reach any output sink",
        })
        repairs.append("Wire unreachable nodes into the signal chain or remove unused nodes.")

    # Layout checks: missing pos or multiple non-comment nodes stacked at the exact same coordinates.
    missing_pos = [n["index"] for n in non_comment if n["pos"] is None]
    pos_buckets: dict[tuple[float, float], list[str]] = {}
    for n in non_comment:
        if n["pos"] is not None:
            pos_buckets.setdefault(n["pos"], []).append(n["index"])
    stacked = [ids for ids in pos_buckets.values() if len(ids) > 1]

    if missing_pos:
        warnings.append({
            "code": "W_MISSING_POS",
            "count": len(missing_pos),
            "nodes": missing_pos,
            "message": f"{len(missing_pos)} node(s) have no 'pos' coordinate",
        })
        repairs.append("Run 'python3 tools/patch-layout.py <patch.inf>' to assign clean positions.")
    if stacked:
        warnings.append({
            "code": "W_STACKED_POS",
            "groups": stacked,
            "message": f"{len(stacked)} group(s) of nodes share identical canvas coordinates",
        })
        repairs.append("Run 'python3 tools/patch-layout.py <patch.inf>' to separate stacked nodes.")

    return {
        "file": path,
        "ok": len(errors) == 0,
        "clean": len(errors) == 0 and len(warnings) == 0,
        "stats": {
            "nodes": len(non_comment),
            "comments": len(nodes) - len(non_comment),
            "wires": wire_count,
            "sinks": len(sinks),
            "unreachable": len(unreachable),
        },
        "errors": errors,
        "warnings": warnings,
        "repairs": repairs,
    }


def _find_infinite_binary() -> str | None:
    candidates = [
        os.environ.get("INFINITE_BIN", ""),
        "/Applications/Infinite.app/Contents/MacOS/Infinite",
        str(Path(__file__).resolve().parent.parent / "build" / "Infinite.app" / "Contents" / "MacOS" / "Infinite"),
        str(Path(__file__).resolve().parent.parent / "build" / "Infinite"),
        shutil.which("infinite") or "",
    ]
    for c in candidates:
        if c and os.path.isfile(c) and os.access(c, os.X_OK):
            return c
    return None


def main(argv: list[str]) -> int:
    parser = argparse.ArgumentParser(description="Fast static + structural verifier for Infinite .inf patches.")
    parser.add_argument("target", help="Path to a .inf patch file, or directory when --all is set.")
    parser.add_argument("--all", action="store_true", help="Verify all *.inf files in target directory.")
    parser.add_argument("--json", action="store_true", help="Emit machine-readable JSON.")
    parser.add_argument("--strict", action="store_true", help="Treat warnings as failures.")
    parser.add_argument("--fix-layout", action="store_true", help="Run tools/patch-layout.py if layout warnings exist.")
    parser.add_argument("--live", action="store_true", help="Also run `infinite patch check` if binary is installed.")
    args = parser.parse_args(argv)

    if args.all:
        paths = sorted(glob.glob(os.path.join(args.target, "*.inf")))
        reports = [verify_patch_text(Path(p).read_text(encoding="utf-8"), p) for p in paths]
        n_err = sum(1 for r in reports if not r["ok"])
        n_warn = sum(1 for r in reports if r["warnings"])
        summary = {
            "total": len(reports),
            "ok": len(reports) - n_err,
            "failed": n_err,
            "with_warnings": n_warn,
            "failures": [r for r in reports if not r["ok"]],
        }
        if args.json:
            print(json.dumps(summary, indent=2))
        else:
            print(f"verify_patch: {summary['ok']}/{summary['total']} OK ({n_err} errors, {n_warn} with warnings)")
            for r in reports:
                if not r["ok"]:
                    print(f"  FAIL {r['file']}: {r['errors']}")
        return 1 if (n_err > 0 or (args.strict and n_warn > 0)) else 0

    patch_path = Path(args.target)
    report = verify_patch_text(patch_path.read_text(encoding="utf-8"), str(patch_path))

    if args.fix_layout and any(w["code"] in ("W_MISSING_POS", "W_STACKED_POS") for w in report["warnings"]):
        layout_tool = Path(__file__).resolve().parent / "patch-layout.py"
        if layout_tool.is_file():
            subprocess.run([sys.executable, str(layout_tool), str(patch_path)], check=True)
            report = verify_patch_text(patch_path.read_text(encoding="utf-8"), str(patch_path))
            report["layout_fixed"] = True

    if args.live and report["ok"]:
        bin_path = _find_infinite_binary()
        if bin_path:
            proc = subprocess.run([bin_path, "patch", "check", str(patch_path)], capture_output=True, text=True)
            report["live_check"] = {
                "exit_code": proc.returncode,
                "stdout": proc.stdout.strip(),
                "stderr": proc.stderr.strip(),
            }
            if proc.returncode != 0:
                report["ok"] = False
        else:
            report["live_check"] = {"skipped": True, "reason": "Infinite binary not found"}

    if args.json:
        print(json.dumps(report, indent=2))
    else:
        status = "OK" if report["ok"] else "FAIL"
        s = report["stats"]
        print(f"{status} {report['file']} ({s['nodes']} nodes, {s['wires']} wires, {s['sinks']} sinks, {len(report['errors'])} errors, {len(report['warnings'])} warnings)")
        for e in report["errors"]:
            print(f"  ERROR [{e['code']}] line {e.get('line', '?')}: {e['message']}")
        for w in report["warnings"]:
            print(f"  WARN  [{w['code']}]: {w['message']}")
        for r in report["repairs"]:
            print(f"  FIX:  {r}")

    if not report["ok"]:
        return 1
    if args.strict and report["warnings"]:
        return 2
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
