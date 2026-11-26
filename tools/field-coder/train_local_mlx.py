#!/usr/bin/env python3
"""Local Apple Silicon MLX Runner for Infinite Field Coder.

Implements three stages:
  1. ``sft``: Sequential memory-bounded MLX LoRA SFT across modular domain splits
     (`sound`, `visual`, `3d`, `graph`, `unified_sft`) with
     `batch_size=1`, `grad_accumulation_steps=4`, `grad_checkpoint=True`,
     `max_seq_length=1024`, `mask_prompt=True`, and `mx.clear_cache()` between runs.
  2. ``grpo``: Execution-feedback GRPO / RFT refinement using `oracles.py` on
     `dev_v1.json`. Samples `G=4` rollouts per prompt, evaluates Infinite oracle
     rewards, computes group-normalized advantages `(R_i - mu) / (std + 1e-6)`,
     and updates LoRA weights via `mlx.nn.value_and_grad` over completion token
     logprobs with KL penalty `beta=0.02` against pre-GRPO reference logprobs.
  3. ``fuse``: Packages an MLX model + composed/refined LoRA adapter via `mlx_lm.fuse`.
"""

from __future__ import annotations

import argparse
import importlib.util
import json
import math
import subprocess
import sys
import time
from pathlib import Path
from typing import Any, Callable, Dict, List, Optional, Sequence, Tuple

import mlx.core as mx
import mlx.nn as nn
import mlx.optimizers as optim
import numpy as np
from mlx.utils import tree_flatten


DOMAINS = ("sound", "visual", "3d", "graph")


# ---------------------------------------------------------------------------
# Stage 1: Sequential local MLX LoRA SFT
# ---------------------------------------------------------------------------

def run_sequential_sft(
    model_id: str,
    data_root: Path,
    out_root: Path,
    *,
    splits: Sequence[str] = (*DOMAINS, "unified"),
    iters: int = 200,
    lr: float = 1e-4,
    rank: int = 32,
    alpha: float = 64.0,
    max_seq_length: int = 1024,
    batch_size: int = 1,
    grad_accumulation_steps: int = 4,
    seed: int = 42,
) -> Dict[str, Any]:
    """Run sequential `mlx_lm lora` training with strict 8-16GB RAM budget."""
    out_root.mkdir(parents=True, exist_ok=True)
    scale = float(alpha) / float(rank)
    results: List[Dict[str, Any]] = []

    for split in splits:
        adapter_name = "unified_sft" if split == "unified" else split
        split_dir = data_root / split
        if not (split_dir / "train.jsonl").exists():
            print(f"[SKIP] Missing {split_dir / 'train.jsonl'}")
            continue

        adapter_out = out_root / adapter_name
        adapter_out.mkdir(parents=True, exist_ok=True)

        # Write temporary mlx_lm config YAML/JSON so mask_prompt + lr_schedule + rank/scale match
        cfg = {
            "model": model_id,
            "train": True,
            "data": str(split_dir),
            "fine_tune_type": "lora",
            "optimizer": "adamw",
            "seed": seed,
            "num_layers": -1,
            "batch_size": batch_size,
            "iters": iters,
            "val_batches": 16,
            "learning_rate": lr,
            "steps_per_report": 10,
            "steps_per_eval": max(25, iters // 4),
            "save_every": max(50, iters // 2),
            "adapter_path": str(adapter_out),
            "max_seq_length": max_seq_length,
            "grad_checkpoint": True,
            "grad_accumulation_steps": grad_accumulation_steps,
            "mask_prompt": True,
            "lora_parameters": {
                "rank": rank,
                "dropout": 0.05,
                "scale": scale,
            },
            "lr_schedule": {
                "name": "cosine_decay",
                "warmup": max(5, iters // 20),
                "arguments": [lr, iters, lr * 0.1],
            },
        }
        cfg_path = adapter_out / "mlx_train_config.json"
        with open(cfg_path, "w", encoding="utf-8") as f:
            json.dump(cfg, f, indent=2)

        t0 = time.perf_counter()
        cmd = [sys.executable, "-m", "mlx_lm", "lora", "-c", str(cfg_path)]
        print(f"[MLX SFT] Running: {' '.join(cmd)}")
        proc = subprocess.run(cmd, check=False)
        elapsed_s = time.perf_counter() - t0
        mx.clear_cache()

        results.append(
            {
                "split": split,
                "adapter_name": adapter_name,
                "adapter_path": str(adapter_out),
                "returncode": proc.returncode,
                "elapsed_s": elapsed_s,
            }
        )
        if proc.returncode != 0:
            raise RuntimeError(f"mlx_lm lora failed for {split} (rc={proc.returncode})")

    return {"model": model_id, "runs": results}


# ---------------------------------------------------------------------------
# Stage 2: Execution-Feedback GRPO / RFT Refinement using oracles.py
# ---------------------------------------------------------------------------

def _strip_code_fence(text: str) -> str:
    """Extract first fenced code block if present, otherwise return stripped text."""
    stripped = text.strip()
    if "```" not in stripped:
        return stripped
    parts = stripped.split("```")
    if len(parts) >= 3:
        block = parts[1]
        lines = block.splitlines()
        if lines and not lines[0].strip().startswith(("{", "[", "#", "/", "node ", "wire ", "param ")):
            lines = lines[1:]
        return "\n".join(lines).strip()
    return stripped


def _load_oracle_scorer(oracles_path: Path) -> Callable[[Dict[str, Any], str], float]:
    """Load `oracles.py` dynamically and return a (task_dict, completion) -> reward [0, 1] fn."""
    spec = importlib.util.spec_from_file_location("field_coder_oracles", str(oracles_path))
    if spec is None or spec.loader is None:
        raise ImportError(f"Cannot load oracles module from {oracles_path}")
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)

    for fn_name in ("score_completion", "evaluate_completion", "evaluate_candidate", "grade_completion"):
        if hasattr(mod, fn_name):
            fn = getattr(mod, fn_name)
            def _wrapped(task: Dict[str, Any], text: str, _fn=fn) -> float:
                res = _fn(task, text)
                if isinstance(res, dict):
                    return float(res.get("reward", res.get("score", 1.0 if res.get("passed") else 0.0)))
                return float(res)
            return _wrapped

    if hasattr(mod, "verify_code") and hasattr(mod, "verify_patch"):
        def _oracle_reward(task: Dict[str, Any], text: str) -> float:
            code = _strip_code_fence(text)
            predicates = task.get("predicates")
            want_render = bool(task.get("want_render", False) or predicates)
            kind = task.get("kind")
            task_type = str(task.get("task_type", task.get("mode", ""))).lower()

            if task_type == "propose" or ("start_patch" in task and hasattr(mod, "verify_propose")):
                rep = mod.verify_propose(
                    task.get("start_patch", ""),
                    code,
                    predicates=predicates,
                    want_visual=bool(task.get("want_visual", False)),
                    want_audio=bool(task.get("want_audio", False)),
                )
            elif kind and hasattr(mod, "KIND_META") and kind in mod.KIND_META:
                rep = mod.verify_code(code, kind=kind, want_render=want_render, predicates=predicates)
            else:
                rep = mod.verify_patch(
                    code,
                    want_visual=bool(task.get("want_visual", want_render and task.get("domain") != "sound")),
                    want_audio=bool(task.get("want_audio", want_render and task.get("domain") == "sound")),
                    predicates=predicates,
                )
            if rep.get("ok"):
                return 1.0
            if rep.get("compiled"):
                return 0.5
            return 0.0

        return _oracle_reward

    raise AttributeError(
        f"{oracles_path} must expose verify_code/verify_patch or score_completion"
    )


def _extract_prompt_tokens(tokenizer: Any, item: Dict[str, Any]) -> Tuple[List[int], str]:
    if "messages" in item:
        msgs = [m for m in item["messages"] if m.get("role") != "assistant"]
        toks = tokenizer.apply_chat_template(msgs, tokenize=True, add_generation_prompt=True)
        prompt_str = tokenizer.apply_chat_template(msgs, tokenize=False, add_generation_prompt=True)
        return list(toks["input_ids"] if isinstance(toks, dict) else toks), prompt_str
    prompt_str = str(item.get("prompt", ""))
    msgs = [{"role": "user", "content": prompt_str}]
    toks = tokenizer.apply_chat_template(msgs, tokenize=True, add_generation_prompt=True)
    rendered = tokenizer.apply_chat_template(msgs, tokenize=False, add_generation_prompt=True)
    return list(toks["input_ids"] if isinstance(toks, dict) else toks), rendered


def _completion_token_logprobs(
    model: nn.Module,
    full_ids: mx.array,
    prompt_len: int,
) -> mx.array:
    """Compute per-token log-probabilities for completion tokens (shape ``(T_comp,)``)."""
    inputs = full_ids[:, :-1]
    targets = full_ids[:, 1:]
    logits = model(inputs)
    log_probs = nn.log_softmax(logits.astype(mx.float32), axis=-1)
    # Gather target token log-probs: shape (1, seq_len-1)
    gathered = mx.take_along_axis(log_probs, targets[:, :, None], axis=-1).squeeze(-1)
    # Answer tokens begin predicting at index (prompt_len - 1) in targets
    start = max(prompt_len - 1, 0)
    return gathered[0, start:]


def run_grpo_refinement(
    model_id: str,
    adapter_dir: Path,
    dev_path: Path,
    oracles_path: Path,
    out_dir: Path,
    *,
    group_size: int = 4,
    kl_beta: float = 0.02,
    lr: float = 1e-5,
    max_tokens: int = 512,
    max_seq_length: int = 1024,
    temperature: float = 0.8,
    epochs: int = 1,
    max_prompts: Optional[int] = None,
    seed: int = 42,
) -> Dict[str, Any]:
    """Refine an MLX LoRA adapter via Execution-Feedback GRPO on dev_v1.json."""
    from mlx_lm import load as mlx_load
    from mlx_lm.generate import generate
    from mlx_lm.sample_utils import make_sampler
    from mlx_lm.tuner.trainer import grad_checkpoint

    mx.random.seed(seed)
    np.random.seed(seed)

    with open(dev_path, "r", encoding="utf-8") as f:
        dev_items = json.load(f)
    if isinstance(dev_items, dict) and "tasks" in dev_items:
        dev_items = dev_items["tasks"]
    if max_prompts is not None:
        dev_items = dev_items[:max_prompts]

    score_fn = _load_oracle_scorer(oracles_path)

    model, tokenizer = mlx_load(model_id, adapter_path=str(adapter_dir))
    model.freeze()
    # Unfreeze only LoRA parameters
    for _, m in model.named_modules():
        if hasattr(m, "lora_a") and hasattr(m, "lora_b"):
            m.unfreeze(keys=["lora_a", "lora_b"], recurse=False)

    if hasattr(model, "layers") and len(model.layers) > 0:
        grad_checkpoint(model.layers[0])

    optimizer = optim.AdamW(learning_rate=lr, weight_decay=0.01)
    sampler = make_sampler(temp=temperature, top_p=0.95)

    # Snapshot pre-GRPO LoRA parameters for reference logprobs
    ref_lora_weights = [(k, mx.array(v)) for k, v in tree_flatten(model.trainable_parameters())]

    def _compute_ref_logprobs(full_ids: mx.array, prompt_len: int) -> mx.array:
        cur_weights = [(k, mx.array(v)) for k, v in tree_flatten(model.trainable_parameters())]
        model.load_weights(ref_lora_weights, strict=False)
        model.eval()
        ref_lp = _completion_token_logprobs(model, full_ids, prompt_len)
        mx.eval(ref_lp)
        model.load_weights(cur_weights, strict=False)
        return mx.stop_gradient(ref_lp)

    history: List[Dict[str, Any]] = []
    t0 = time.perf_counter()

    for ep in range(1, epochs + 1):
        ep_rewards: List[float] = []
        ep_kls: List[float] = []

        for idx, item in enumerate(dev_items):
            prompt_ids, prompt_str = _extract_prompt_tokens(tokenizer, item)
            if len(prompt_ids) >= max_seq_length - 16:
                continue

            rollouts: List[Tuple[mx.array, float, mx.array]] = []
            rewards: List[float] = []

            model.eval()
            for _ in range(group_size):
                comp_text = generate(
                    model,
                    tokenizer,
                    prompt=prompt_str,
                    max_tokens=min(max_tokens, max_seq_length - len(prompt_ids)),
                    sampler=sampler,
                    verbose=False,
                )
                comp_ids = tokenizer.encode(comp_text, add_special_tokens=False)
                if not comp_ids:
                    continue
                full_list = (prompt_ids + comp_ids)[:max_seq_length]
                full_arr = mx.array([full_list], dtype=mx.int32)
                rew = float(score_fn(item, comp_text))
                ref_lp = _compute_ref_logprobs(full_arr, len(prompt_ids))
                rollouts.append((full_arr, rew, ref_lp))
                rewards.append(rew)

            if len(rollouts) < 2:
                continue

            r_arr = np.array(rewards, dtype=np.float64)
            mu = float(np.mean(r_arr))
            std = float(np.std(r_arr))
            advantages = [(r - mu) / (std + 1e-6) for r in rewards]
            ep_rewards.extend(rewards)

            # Policy gradient + KL update over the G rollouts
            model.train()

            def grpo_loss_fn(m: nn.Module) -> Tuple[mx.array, mx.array]:
                total_loss = mx.array(0.0)
                total_kl = mx.array(0.0)
                for (full_arr, _, ref_lp), adv in zip(rollouts, advantages):
                    cur_lp = _completion_token_logprobs(m, full_arr, len(prompt_ids))
                    # Schulman k3 unbiased non-negative KL estimator
                    log_ratio = ref_lp - cur_lp
                    kl_tok = mx.exp(log_ratio) - log_ratio - 1.0
                    pg_loss = -mx.mean(cur_lp * adv)
                    kl_mean = mx.mean(kl_tok)
                    total_loss = total_loss + pg_loss + kl_beta * kl_mean
                    total_kl = total_kl + kl_mean
                denom = float(len(rollouts))
                return total_loss / denom, total_kl / denom

            (loss_val, kl_val), grads = nn.value_and_grad(model, grpo_loss_fn)(model)
            optimizer.update(model, grads)
            mx.eval(model.trainable_parameters(), optimizer.state, loss_val, kl_val)
            ep_kls.append(float(kl_val.item()))
            mx.clear_cache()

            if (idx + 1) % 5 == 0 or idx + 1 == len(dev_items):
                print(
                    f"[GRPO] ep {ep}/{epochs} prompt {idx+1}/{len(dev_items)} "
                    f"mean_reward={np.mean(ep_rewards):.3f} mean_kl={np.mean(ep_kls):.4f}"
                )

        history.append(
            {
                "epoch": ep,
                "mean_reward": float(np.mean(ep_rewards)) if ep_rewards else 0.0,
                "mean_kl": float(np.mean(ep_kls)) if ep_kls else 0.0,
                "rollouts": len(ep_rewards),
            }
        )

    out_dir.mkdir(parents=True, exist_ok=True)
    # Save refined LoRA parameters + adapter_config.json
    with open(Path(adapter_dir) / "adapter_config.json", "r", encoding="utf-8") as f:
        cfg = json.load(f)
    cfg["grpo_refined"] = True
    cfg["grpo_kl_beta"] = kl_beta
    cfg["grpo_group_size"] = group_size

    refined_tensors = dict(tree_flatten(model.trainable_parameters()))
    mx.save_safetensors(str(out_dir / "adapters.safetensors"), refined_tensors)
    with open(out_dir / "adapter_config.json", "w", encoding="utf-8") as f:
        json.dump(cfg, f, indent=2)

    metrics = {
        "model": model_id,
        "source_adapter": str(adapter_dir),
        "out_dir": str(out_dir),
        "group_size": group_size,
        "kl_beta": kl_beta,
        "lr": lr,
        "elapsed_s": time.perf_counter() - t0,
        "history": history,
    }
    with open(out_dir / "grpo_metrics.json", "w", encoding="utf-8") as f:
        json.dump(metrics, f, indent=2)
    return metrics


# ---------------------------------------------------------------------------
# Stage 3: Fuse packager
# ---------------------------------------------------------------------------

def fuse_adapter(
    model_id: str,
    adapter_dir: Path,
    save_path: Path,
    dequantize: bool = False,
) -> Dict[str, Any]:
    """Fuse MLX LoRA adapter into base model weights using `mlx_lm.fuse`."""
    save_path.mkdir(parents=True, exist_ok=True)
    cmd = [
        sys.executable,
        "-m",
        "mlx_lm",
        "fuse",
        "--model",
        model_id,
        "--adapter-path",
        str(adapter_dir),
        "--save-path",
        str(save_path),
    ]
    if dequantize:
        cmd.append("--dequantize")
    t0 = time.perf_counter()
    proc = subprocess.run(cmd, check=False)
    if proc.returncode != 0:
        raise RuntimeError(f"mlx_lm fuse failed (rc={proc.returncode})")
    return {
        "model": model_id,
        "adapter_dir": str(adapter_dir),
        "save_path": str(save_path),
        "elapsed_s": time.perf_counter() - t0,
    }


def build_parser() -> argparse.ArgumentParser:
    p = argparse.ArgumentParser(description="Local Apple Silicon MLX trainer & GRPO runner")
    sub = p.add_subparsers(dest="command", required=True)

    p_sft = sub.add_parser("sft", help="Sequential memory-bounded MLX LoRA SFT")
    p_sft.add_argument("--model", required=True)
    p_sft.add_argument("--data-root", required=True)
    p_sft.add_argument("--out-root", required=True)
    p_sft.add_argument("--iters", type=int, default=200)
    p_sft.add_argument("--lr", type=float, default=1e-4)
    p_sft.add_argument("--rank", type=int, default=32)
    p_sft.add_argument("--alpha", type=float, default=64.0)
    p_sft.add_argument("--max-seq-length", type=int, default=1024)
    p_sft.add_argument("--batch-size", type=int, default=1)
    p_sft.add_argument("--grad-accumulation-steps", type=int, default=4)

    p_grpo = sub.add_parser("grpo", help="Execution-feedback GRPO refinement via oracles.py")
    p_grpo.add_argument("--model", required=True)
    p_grpo.add_argument("--adapter-dir", required=True)
    p_grpo.add_argument("--dev-json", required=True)
    p_grpo.add_argument("--oracles", default=str(Path(__file__).resolve().parent / "oracles.py"))
    p_grpo.add_argument("--out-dir", required=True)
    p_grpo.add_argument("--group-size", type=int, default=4)
    p_grpo.add_argument("--kl-beta", type=float, default=0.02)
    p_grpo.add_argument("--lr", type=float, default=1e-5)
    p_grpo.add_argument("--epochs", type=int, default=1)
    p_grpo.add_argument("--max-prompts", type=int, default=None)

    p_fuse = sub.add_parser("fuse", help="Fuse MLX LoRA adapter into standalone model")
    p_fuse.add_argument("--model", required=True)
    p_fuse.add_argument("--adapter-dir", required=True)
    p_fuse.add_argument("--save-path", required=True)
    p_fuse.add_argument("--dequantize", action="store_true")
    return p


def main(argv: Optional[Sequence[str]] = None) -> int:
    args = build_parser().parse_args(argv)
    if args.command == "sft":
        res = run_sequential_sft(
            args.model,
            Path(args.data_root),
            Path(args.out_root),
            iters=args.iters,
            lr=args.lr,
            rank=args.rank,
            alpha=args.alpha,
            max_seq_length=args.max_seq_length,
            batch_size=args.batch_size,
            grad_accumulation_steps=args.grad_accumulation_steps,
        )
    elif args.command == "grpo":
        res = run_grpo_refinement(
            args.model,
            Path(args.adapter_dir),
            Path(args.dev_json),
            Path(args.oracles),
            Path(args.out_dir),
            group_size=args.group_size,
            kl_beta=args.kl_beta,
            lr=args.lr,
            epochs=args.epochs,
            max_prompts=args.max_prompts,
        )
    elif args.command == "fuse":
        res = fuse_adapter(
            args.model, Path(args.adapter_dir), Path(args.save_path), dequantize=args.dequantize
        )
    else:
        raise ValueError(f"Unknown command: {args.command}")
    print(json.dumps(res, indent=2))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
