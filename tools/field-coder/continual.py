#!/usr/bin/env python3
"""Compiler-verified continual learning buffer & orthogonal LoRA grafting.

Collects verified user/repair completions into an append-only deduplicated JSONL
experience buffer, re-validates them against Infinite's headless oracle, and
grafts newly trained deltas into base adapters via `wsp.compose_ortho` to avoid
catastrophic forgetting.

Infinite, by Naman Soni (n1m21n), https://infinitedevices.org
"""
from __future__ import annotations

import argparse
import hashlib
import json
import re
import sys
from datetime import datetime, timezone
from pathlib import Path
from typing import Any, Dict, List, Optional

TOOL_DIR = Path(__file__).resolve().parent
REPO_ROOT = TOOL_DIR.parent.parent
BUILD_DIR = REPO_ROOT / "build" / "field-coder"
DEFAULT_BUFFER = BUILD_DIR / "data" / "continual_buffer.jsonl"

if str(TOOL_DIR) not in sys.path:
    sys.path.insert(0, str(TOOL_DIR))

import oracles  # noqa: E402
import prompts  # noqa: E402
import wsp  # noqa: E402


def _norm_hash(text: str) -> str:
    norm = re.sub(r"\s+", " ", (text or "").strip())
    return hashlib.sha256(norm.encode("utf-8")).hexdigest()


def _existing_hashes(buffer_path: Path) -> set[str]:
    hashes: set[str] = set()
    if not buffer_path.exists():
        return hashes
    with buffer_path.open("r", encoding="utf-8") as fh:
        for line in fh:
            line = line.strip()
            if not line:
                continue
            try:
                row = json.loads(line)
                h = row.get("code_sha256")
                if h:
                    hashes.add(str(h))
            except Exception:
                continue
    return hashes


def record_verified_sample(
    prompt: str,
    domain: str,
    kind: str,
    output: str,
    oracle_result: Dict[str, Any],
    buffer_path: Path = DEFAULT_BUFFER,
) -> Dict[str, Any]:
    """Append a compiler- & oracle-verified example to the continual learning buffer."""
    if not oracle_result.get("compiled") or not oracle_result.get("oracle_ok"):
        return {"recorded": False, "reason": "oracle_not_passed"}
    clean_out = (output or "").strip()
    if not clean_out:
        return {"recorded": False, "reason": "empty_output"}

    code_hash = _norm_hash(clean_out)
    buffer_path.parent.mkdir(parents=True, exist_ok=True)
    if code_hash in _existing_hashes(buffer_path):
        return {"recorded": False, "reason": "duplicate", "code_sha256": code_hash}

    messages = prompts.build_chat_messages(domain, prompt) + [
        {"role": "assistant", "content": clean_out}
    ]
    entry = {
        "timestamp_utc": datetime.now(timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ"),
        "domain": domain,
        "kind": kind,
        "prompt": prompt,
        "code": clean_out,
        "code_sha256": code_hash,
        "messages": messages,
    }
    with buffer_path.open("a", encoding="utf-8") as fh:
        fh.write(json.dumps(entry, ensure_ascii=False) + "\n")
    return {"recorded": True, "code_sha256": code_hash, "buffer_path": str(buffer_path)}


def load_buffer(buffer_path: Path = DEFAULT_BUFFER) -> List[Dict[str, Any]]:
    rows: List[Dict[str, Any]] = []
    if not buffer_path.exists():
        return rows
    with buffer_path.open("r", encoding="utf-8") as fh:
        for line in fh:
            line = line.strip()
            if line:
                rows.append(json.loads(line))
    return rows


def buffer_stats(buffer_path: Path = DEFAULT_BUFFER) -> Dict[str, Any]:
    rows = load_buffer(buffer_path)
    by_domain: Dict[str, int] = {}
    by_kind: Dict[str, int] = {}
    for r in rows:
        d = str(r.get("domain", "unknown"))
        k = str(r.get("kind", "unknown"))
        by_domain[d] = by_domain.get(d, 0) + 1
        by_kind[k] = by_kind.get(k, 0) + 1
    return {
        "buffer_path": str(buffer_path),
        "total": len(rows),
        "by_domain": by_domain,
        "by_kind": by_kind,
    }


def verify_buffer(buffer_path: Path = DEFAULT_BUFFER, bin_path: Optional[str] = None) -> Dict[str, Any]:
    """Re-verify every buffered sample against Infinite's headless compiler/oracle."""
    rows = load_buffer(buffer_path)
    resolved_bin = bin_path or oracles.DEFAULT_BIN
    passed = 0
    failed = 0
    for r in rows:
        kind = str(r.get("kind", "field-pixel"))
        code = str(r.get("code", ""))
        if kind in ("patch", "inf"):
            res = oracles.verify_patch(code, bin_path=resolved_bin)
        elif kind == "propose":
            try:
                calls = json.loads(code)
            except Exception:
                calls = []
            res = oracles.verify_propose("", calls if isinstance(calls, list) else [], bin_path=resolved_bin)
        else:
            res = oracles.verify_code(code, kind, bin_path=resolved_bin)
        ok = bool(res.get("compiled", res.get("ok", False)))
        if ok:
            passed += 1
        else:
            failed += 1
    return {"total": len(rows), "passed": passed, "failed": failed}


def graft_adapter(
    base_adapter_dir: Path,
    new_delta_dir: Path,
    out_dir: Path,
    target_rank: int = 64,
    weight: float = 0.5,
) -> Dict[str, Any]:
    """Graft `new_delta_dir` orthogonally onto `base_adapter_dir` without forgetting."""
    return wsp.compose_ortho(
        [(base_adapter_dir, 1.0), (new_delta_dir, float(weight))],
        target_rank=target_rank,
        out_dir=out_dir,
    )


def main(argv: Optional[List[str]] = None) -> int:
    p = argparse.ArgumentParser(description="Field Coder continual learning & orthogonal grafting")
    sub = p.add_subparsers(dest="cmd", required=True)

    p_st = sub.add_parser("stats", help="Show continual learning buffer counts")
    p_st.add_argument("--buffer", default=str(DEFAULT_BUFFER))

    p_vf = sub.add_parser("verify", help="Re-verify all buffered samples against Infinite headless engine")
    p_vf.add_argument("--buffer", default=str(DEFAULT_BUFFER))
    p_vf.add_argument("--bin", default=None)

    p_gr = sub.add_parser("graft", help="Orthogonally graft a new delta adapter onto an existing adapter")
    p_gr.add_argument("--base", required=True)
    p_gr.add_argument("--delta", required=True)
    p_gr.add_argument("--out", required=True)
    p_gr.add_argument("--rank", type=int, default=64)
    p_gr.add_argument("--weight", type=float, default=0.5)

    args = p.parse_args(argv)
    if args.cmd == "stats":
        out = buffer_stats(Path(args.buffer))
    elif args.cmd == "verify":
        out = verify_buffer(Path(args.buffer), bin_path=args.bin)
    elif args.cmd == "graft":
        out = graft_adapter(
            Path(args.base),
            Path(args.delta),
            Path(args.out),
            target_rank=args.rank,
            weight=args.weight,
        )
    else:
        raise ValueError(args.cmd)
    print(json.dumps(out, indent=2))
    return 0


if __name__ == "__main__":
    sys.exit(main())
