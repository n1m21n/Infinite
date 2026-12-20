#!/usr/bin/env python3
"""Build Field Coder v6 training mix (`sft_v6_{train,valid}.jsonl`).

Key upgrades over v5.1:
  1. Re-tags EVERY `v5.1` SFT row through the EXACT official `engine.build_messages(kind, ...)`
     contract — permanently eliminating the 47/120 untagged-kind format swap!
  2. Merges verified complex `v6` teacher traces (`teacher_traces_v6.jsonl`, if present)
     with adaptive compute (`<think>` math planning on complex builds, direct on tweaks).
  3. Injects explicit audio-headroom checks warning/filtering clipped raw samples where detectable.
  4. Strictly decontaminates against `bench_v1`, `dev_v1`, and all 120 `bench_v3` tasks.

Infinite, by Naman Soni (n1m21n), https://infinitedevices.org
"""
from __future__ import annotations

import argparse
import json
import random
import re
import sys
import tarfile
from collections import Counter
from pathlib import Path
from typing import Any, Dict, List, Set

THIS_DIR = Path(__file__).resolve().parent
FC_DIR = THIS_DIR.parent
REPO_ROOT = FC_DIR.parents[1] if len(FC_DIR.parents) >= 2 else THIS_DIR
if str(FC_DIR) not in sys.path:
    sys.path.insert(0, str(FC_DIR))

import engine  # noqa: E402

DEFAULT_V5_TAR = REPO_ROOT / "build" / "field-coder" / "field_coder_data_v5_1.tar.gz"
BENCH_FILES = [
    REPO_ROOT / "docs" / "research" / "field-coder" / "data" / "bench_v3.json",
    REPO_ROOT / "docs" / "research" / "field-coder" / "data" / "bench_v1.json",
    REPO_ROOT / "docs" / "research" / "field-coder" / "data" / "dev_v1.json",
]


def _norm(s: str) -> str:
    return re.sub(r"[^a-z0-9]+", " ", s.lower()).strip()


def load_blocked() -> Set[str]:
    blocked: Set[str] = set()
    for p in BENCH_FILES:
        if not p.exists():
            continue
        data = json.loads(p.read_text(encoding="utf-8"))
        tasks = data.get("tasks", data) if isinstance(data, dict) else data
        for t in tasks:
            if isinstance(t, dict) and t.get("prompt"):
                blocked.add(_norm(str(t["prompt"])))
    return blocked


def retag_row(row: Dict[str, Any]) -> Dict[str, Any] | None:
    msgs = row.get("messages") or []
    if len(msgs) < 3:
        return None
    kind = str(row.get("kind") or row.get("domain") or "field-pixel")
    base_kind = kind.split(":", 1)[1] if ":" in kind else kind
    user_txt = str(msgs[1].get("content", ""))
    asst_txt = str(msgs[2].get("content", ""))
    new_msgs = engine.build_messages(base_kind, user_txt)
    if len(new_msgs) >= 2:
        # Preserve original fix/iterate system prompt when explicitly marked
        if kind.startswith(("fix:", "iterate:")):
            new_msgs = [msgs[0], new_msgs[1]]
    return {
        "domain": row.get("domain", "visual"),
        "kind": kind,
        "mode": row.get("mode", "direct"),
        "source": row.get("source", "v5_1_retagged"),
        "messages": [new_msgs[0], new_msgs[1], {"role": "assistant", "content": asst_txt}],
    }


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--v5-tar", type=Path, default=DEFAULT_V5_TAR)
    ap.add_argument("--teacher-jsonl", type=Path, default=None)
    ap.add_argument("--teacher-repeat", type=int, default=2, help="Upsample verified complex teacher traces")
    ap.add_argument("--rebalance-thin", action="store_true", default=True, help="Upsample clean thin kinds (formula/sketch/equation/spectral-field)")
    ap.add_argument("--out-dir", type=Path, default=REPO_ROOT / "build" / "field-coder" / "v6")
    ap.add_argument("--seed", type=int, default=42)
    args = ap.parse_args()

    blocked = load_blocked()
    rows: List[Dict[str, Any]] = []
    dropped_overlap = 0
    dropped_clip = 0

    with tarfile.open(args.v5_tar, "r:gz") as tf:
        for member_name in ("sft_v5_1_train.jsonl", "sft_v5_1_valid.jsonl"):
            raw = tf.extractfile(member_name).read().decode("utf-8")
            for line in raw.splitlines():
                if not line.strip():
                    continue
                r = json.loads(line)
                user_raw = str((r.get("messages") or [{}, {}])[1].get("content", ""))
                if _norm(user_raw) in blocked:
                    dropped_overlap += 1
                    continue
                # Drop raw un-scaled field-synth rows that teach peak clipping (>0 dBFS)
                if r.get("kind") == "field-synth":
                    code_txt = str((r.get("messages") or [{}, {}, {}])[2].get("content", ""))
                    if not re.search(r"\b(?:tanh|softclip|atan|clamp)\s*\(", code_txt) and not re.search(r"\*\s*0?\.[1-6]\d*", code_txt):
                        dropped_clip += 1
                        continue
                rt = retag_row(r)
                if rt:
                    rows.append(rt)

    # Rebalance under-represented clean kinds so majority classes (field-pixel) don't bleed syntax!
    rebalanced_added = 0
    if args.rebalance_thin:
        thin_mult = {"formula": 2, "sketch": 2, "equation": 2, "spectral-field": 4, "field-graph": 3}
        extras: List[Dict[str, Any]] = []
        for r in rows:
            m = thin_mult.get(r["kind"], 1)
            if m > 1:
                for _ in range(m - 1):
                    extras.append(r)
        rows.extend(extras)
        rebalanced_added = len(extras)

    teacher_n = 0
    if args.teacher_jsonl and args.teacher_jsonl.exists():
        for line in args.teacher_jsonl.read_text(encoding="utf-8").splitlines():
            if not line.strip():
                continue
            r = json.loads(line)
            if _norm(str(r.get("raw_prompt", ""))) in blocked:
                dropped_overlap += 1
                continue
            rt = retag_row(r)
            if rt:
                for _ in range(max(1, args.teacher_repeat)):
                    rows.append(rt)
                teacher_n += 1

    rng = random.Random(args.seed)
    rng.shuffle(rows)
    n_val = max(250, min(400, int(len(rows) * 0.05)))
    val_rows = rows[:n_val]
    train_rows = rows[n_val:]

    args.out_dir.mkdir(parents=True, exist_ok=True)
    for fname, subset in (("sft_v6_train.jsonl", train_rows), ("sft_v6_valid.jsonl", val_rows)):
        p = args.out_dir / fname
        with open(p, "w", encoding="utf-8") as f:
            for r in subset:
                f.write(json.dumps(r, ensure_ascii=False) + "\n")

    print(f"Built v6 mix: train={len(train_rows)}, valid={len(val_rows)}, teacher_unique={teacher_n}, rebalanced_added={rebalanced_added}, dropped_clip={dropped_clip}, dropped_overlap={dropped_overlap}")
    print("Modes:", Counter(r["mode"] for r in train_rows))
    print("Top kinds:", Counter(r["kind"] for r in train_rows).most_common(15))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
