#!/usr/bin/env python3
"""On-Policy DPO Preference Miner for Field Coder v5+.

Takes a trained model + LoRA adapter (e.g., `stage23_sft_dpo/adapter_sft_sys2`),
generates `K=4` sampled rollouts per prompt, grades EVERY candidate with either:
  - live headless Infinite binary (`--infinite-bin` via `oracles.verify_code`), OR
  - `colab_train_v4.score_field_rollout` deterministic rule scorer,
and writes real contrastive `(prompt, chosen, rejected)` pairs into `dpo_v5_onpolicy.jsonl`
— where `rejected` is a **genuine mistake made by your own model**, NOT a stale synthetic pair!

Run on Colab Pro (L4/A100) after Stage 2 SFT, then feed straight into Stage 3 DPO!

Infinite, by Naman Soni (n1m21n), https://infinitedevices.org
"""
from __future__ import annotations

import argparse
import json
import random
import sys
from pathlib import Path
from typing import Any, Dict, List, Optional

THIS_DIR = Path(__file__).resolve().parent
FC_DIR = THIS_DIR.parent
V4_DIR = FC_DIR / "v4"
for p in (str(V4_DIR), str(FC_DIR)):
    if p not in sys.path:
        sys.path.insert(0, p)

import colab_train_v4 as ct4  # noqa: E402


def mine_pairs(
    base_model: str,
    adapter_dir: Optional[Path],
    prompts_path: Path,
    out_path: Path,
    *,
    num_prompts: int = 400,
    samples_per_prompt: int = 4,
    max_new_tokens: int = 384,
    temperature: float = 0.85,
    infinite_bin: Optional[str] = None,
    min_gap: float = 0.15,
    seed: int = 42,
) -> Dict[str, Any]:
    import torch
    from peft import PeftModel
    from transformers import AutoModelForCausalLM, AutoTokenizer

    random.seed(seed)
    torch.manual_seed(seed)
    dtype = ct4.select_dtype()

    tok = AutoTokenizer.from_pretrained(base_model, trust_remote_code=True)
    if tok.pad_token_id is None:
        tok.pad_token_id = tok.eos_token_id
    model = AutoModelForCausalLM.from_pretrained(base_model, torch_dtype=dtype, device_map="auto", trust_remote_code=True)
    if adapter_dir and adapter_dir.exists():
        model = PeftModel.from_pretrained(model, str(adapter_dir))
    model.eval()
    device = next(model.parameters()).device

    rows = ct4.load_jsonl(prompts_path)
    random.shuffle(rows)
    rows = rows[:num_prompts]

    pairs: List[Dict[str, Any]] = []
    out_path.parent.mkdir(parents=True, exist_ok=True)
    with open(out_path, "w", encoding="utf-8") as f:
        for idx, row in enumerate(rows, 1):
            msgs = row.get("messages") or []
            if len(msgs) < 2:
                continue
            domain = str(row.get("domain", "pixel"))
            prompt_msgs = msgs[:-1]
            gold = str(msgs[-1].get("content", ""))
            p_ids = ct4._chat_ids_with_thinking(tok, prompt_msgs, add_gen_prompt=True)
            p_txt = tok.decode(p_ids, skip_special_tokens=False)
            p_t = torch.tensor([p_ids], dtype=torch.long, device=device)
            p_m = torch.ones_like(p_t)

            with torch.no_grad():
                gens = model.generate(
                    p_t.expand(samples_per_prompt, -1),
                    attention_mask=p_m.expand(samples_per_prompt, -1),
                    max_new_tokens=max_new_tokens,
                    do_sample=True,
                    temperature=temperature,
                    top_p=0.95,
                    pad_token_id=tok.pad_token_id,
                )
            scored = []
            for g in gens:
                txt = tok.decode(g[len(p_ids) :], skip_special_tokens=True).strip()
                if not txt:
                    continue
                s = ct4.score_field_rollout(domain, txt, infinite_bin=infinite_bin)
                scored.append((s, txt))
            if not scored:
                continue
            scored.sort(key=lambda x: x[0])
            worst_s, worst_txt = scored[0]
            best_s, best_txt = scored[-1]

            # Pair best rollout vs worst rollout if clearly separated; else gold vs worst rollout!
            chosen_txt, chosen_s, origin = (best_txt, best_s, "onpolicy_win_vs_fail") if (best_s - worst_s) >= min_gap else (gold, 1.0, "gold_vs_onpolicy_fail")
            if (chosen_s - worst_s) >= min_gap and chosen_txt.strip() != worst_txt.strip():
                rec = {
                    "prompt": p_txt,
                    "chosen": chosen_txt,
                    "rejected": worst_txt,
                    "domain": domain,
                    "score_chosen": round(chosen_s, 4),
                    "score_rejected": round(worst_s, 4),
                    "source": origin,
                }
                pairs.append(rec)
                f.write(json.dumps(rec, ensure_ascii=False) + "\n")

            if idx % 25 == 0 or idx == len(rows):
                f.flush()
                print(f"[DPO-MINE] {idx}/{len(rows)} prompts -> {len(pairs)} pairs", flush=True)

    return {"prompts_seen": len(rows), "pairs_mined": len(pairs), "out_path": str(out_path)}


def main(argv: Optional[List[str]] = None) -> int:
    ap = argparse.ArgumentParser(description="Mine on-policy DPO preference pairs from Field Coder")
    ap.add_argument("--base-model", default=ct4.DEFAULT_BASE_MODEL)
    ap.add_argument("--adapter-dir", type=Path, default=None)
    ap.add_argument("--prompts-jsonl", type=Path, required=True)
    ap.add_argument("--out-jsonl", type=Path, default=Path("dpo_v5_onpolicy.jsonl"))
    ap.add_argument("--num-prompts", type=int, default=400)
    ap.add_argument("--samples", type=int, default=4)
    ap.add_argument("--infinite-bin", default=None)
    args = ap.parse_args(argv)
    stats = mine_pairs(
        args.base_model, args.adapter_dir, args.prompts_jsonl, args.out_jsonl,
        num_prompts=args.num_prompts, samples_per_prompt=args.samples, infinite_bin=args.infinite_bin,
    )
    print(json.dumps(stats, indent=2))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
