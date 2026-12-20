#!/usr/bin/env python3
"""Field Coder v7 — Fast vLLM BF16 Teacher Distillation (Qwen/Qwen3-32B on A100-80GB).

Generates n=2 rich multi-line candidates per real-source translation seed in v7_distill_seeds.jsonl,
streaming checkpoints every 50 seeds straight to Google Drive so zero work is ever lost.

Infinite, by Naman Soni (n1m21n), https://infinitedevices.org
"""
from __future__ import annotations

import argparse
import json
import time
from pathlib import Path


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--seeds", required=True)
    ap.add_argument("--out", required=True)
    ap.add_argument("--model", default="Qwen/Qwen3-32B")
    ap.add_argument("--n", type=int, default=2)
    ap.add_argument("--max-tokens", type=int, default=2048)
    ap.add_argument("--temp", type=float, default=0.65)
    ap.add_argument("--batch-size", type=int, default=50)
    ap.add_argument("--max-seeds", type=int, default=0)
    args = ap.parse_args()

    seeds = [json.loads(l) for l in Path(args.seeds).read_text(encoding="utf-8").splitlines() if l.strip()]
    if args.max_seeds > 0:
        seeds = seeds[: args.max_seeds]

    out_path = Path(args.out)
    out_path.parent.mkdir(parents=True, exist_ok=True)
    done_ids = set()
    if out_path.is_file():
        for l in out_path.read_text(encoding="utf-8").splitlines():
            if l.strip():
                try:
                    done_ids.add(json.loads(l)["id"])
                except Exception:
                    pass
    todo = [s for s in seeds if s["id"] not in done_ids]
    print(f"[distill_v7] total={len(seeds)} done={len(done_ids)} todo={len(todo)} n={args.n}", flush=True)
    if not todo:
        return 0

    from transformers import AutoTokenizer
    from vllm import LLM, SamplingParams

    tok = AutoTokenizer.from_pretrained(args.model, trust_remote_code=False)
    t_load = time.time()
    llm = LLM(
        model=args.model,
        dtype="auto",
        max_model_len=4096,
        gpu_memory_utilization=0.92,
        enforce_eager=False,
    )
    print(f"[distill_v7] vLLM loaded in {time.time()-t_load:.1f}s", flush=True)

    sp = SamplingParams(
        n=args.n,
        temperature=args.temp,
        top_p=0.95,
        max_tokens=args.max_tokens,
        stop=["<|im_end|>", "<|endoftext|>"],
    )

    t0 = time.time()
    done_now = 0
    total_out_toks = 0
    with open(out_path, "a", encoding="utf-8") as fout:
        pass  # ensure file exists
    for i in range(0, len(todo), args.batch_size):
        batch = todo[i : i + args.batch_size]
        prompts = []
        for s in batch:
            try:
                p = tok.apply_chat_template(
                    s["messages"], tokenize=False, add_generation_prompt=True,
                    enable_thinking=bool(s.get("think", True)),
                )
            except TypeError:
                p = tok.apply_chat_template(s["messages"], tokenize=False, add_generation_prompt=True)
            prompts.append(p)
        outs = llm.generate(prompts, sp)
        lines_to_write = []
        for s, req_out in zip(batch, outs):
            cands = []
            for o in req_out.outputs:
                cands.append(o.text)
                total_out_toks += len(o.token_ids)
            rec = {
                "id": s["id"],
                "kind": s["kind"],
                "think": bool(s.get("think", True)),
                "source": s.get("source", ""),
                "prompt": s.get("prompt", ""),
                "candidates": cands,
            }
            lines_to_write.append(json.dumps(rec, ensure_ascii=False) + "\n")
        # Open -> append -> flush -> fsync -> close on EVERY batch so disconnects never lose rows!
        with open(out_path, "a", encoding="utf-8") as fout:
            fout.writelines(lines_to_write)
            fout.flush()
            try:
                import os
                os.fsync(fout.fileno())
            except OSError:
                pass
        done_now += len(batch)
        el = time.time() - t0
        tok_s = total_out_toks / max(el, 1e-3)
        eta_m = ((el / max(done_now, 1)) * (len(todo) - done_now)) / 60.0
        print(
            f"[distill_v7] {done_now}/{len(todo)} tok_out={total_out_toks} "
            f"tok/s={tok_s:.0f} elapsed={el/60:.1f}m eta={eta_m:.1f}m",
            flush=True,
        )

    print(f"[distill_v7] COMPLETE in {(time.time()-t0)/60:.1f}m ({total_out_toks} tokens)", flush=True)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
