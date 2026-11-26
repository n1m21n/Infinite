#!/usr/bin/env python3
"""Standalone Google Colab CUDA GPU Trainer for Infinite Field Coder.

Trains:
  1. Four modular rank-32 (alpha=64) all-linear LoRAs (`sound`, `visual`, `3d`, `graph`)
     plus 1 `unified_sft` LoRA (3 epochs, cosine LR 2e-4, 5% warmup, masked prompt
     labels so loss is computed ONLY on assistant completion tokens, max_seq_len=1024,
     epoch-level eval).
  2. Stage 3 DPO / Contrastive Preference Tuning on `preference_train.jsonl`
     (`chosen` vs `rejected`, beta=0.1, lr=2e-5) using PEFT's `disable_adapter()`
     context manager so zero extra reference model copy is allocated in VRAM.

Supports `Qwen/Qwen2.5-Coder-1.5B-Instruct` and `Qwen/Qwen3.5-0.8B` (with graceful
try/except fallback if a Colab runtime has an older transformers build).
"""

from __future__ import annotations

import argparse
import json
import math
import os
import random
import shutil
import tarfile
import time
from pathlib import Path
from typing import Any, Dict, List, Optional, Sequence, Tuple

import torch
import torch.nn.functional as F
from torch.utils.data import DataLoader, Dataset
from transformers import AutoModelForCausalLM, AutoTokenizer, get_cosine_schedule_with_warmup
from peft import LoraConfig, PeftModel, TaskType, get_peft_model


DOMAINS = ("sound", "visual", "3d", "graph")
DEFAULT_MODELS = (
    "Qwen/Qwen2.5-Coder-1.5B-Instruct",
    "Qwen/Qwen3.5-0.8B",
)


def set_seed(seed: int) -> None:
    random.seed(seed)
    torch.manual_seed(seed)
    if torch.cuda.is_available():
        torch.cuda.manual_seed_all(seed)


def select_dtype() -> torch.dtype:
    """Use BF16 only on Ampere+ (sm_80+); pre-Ampere GPUs like Tesla T4 (sm_75) lack BF16 Tensor Cores."""
    if torch.cuda.is_available():
        major, _ = torch.cuda.get_device_capability(0)
        if major >= 8 and torch.cuda.is_bf16_supported():
            return torch.bfloat16
        return torch.float16
    return torch.float32


# ---------------------------------------------------------------------------
# Dataset loading & masked prompt tokenization
# ---------------------------------------------------------------------------

def _load_jsonl(path: Path) -> List[Dict[str, Any]]:
    rows: List[Dict[str, Any]] = []
    with open(path, "r", encoding="utf-8") as f:
        for line in f:
            line = line.strip()
            if line:
                rows.append(json.loads(line))
    return rows


def _extract_messages(row: Dict[str, Any]) -> List[Dict[str, str]]:
    if "messages" in row and isinstance(row["messages"], list):
        return row["messages"]
    if "prompt" in row and "completion" in row:
        msgs: List[Dict[str, str]] = []
        if row.get("system"):
            msgs.append({"role": "system", "content": str(row["system"])})
        msgs.append({"role": "user", "content": str(row["prompt"])})
        msgs.append({"role": "assistant", "content": str(row["completion"])})
        return msgs
    raise ValueError(f"Unsupported SFT row keys: {sorted(row.keys())}")


def _chat_to_ids(tokenizer: Any, messages: Sequence[Dict[str, str]], add_generation_prompt: bool) -> List[int]:
    """Render chat template to text and tokenize reliably across transformers v4/v5."""
    try:
        txt = tokenizer.apply_chat_template(
            list(messages),
            tokenize=False,
            add_generation_prompt=add_generation_prompt,
            enable_thinking=False,
        )
    except TypeError:
        txt = tokenizer.apply_chat_template(
            list(messages),
            tokenize=False,
            add_generation_prompt=add_generation_prompt,
        )
    enc = tokenizer(txt, add_special_tokens=False)
    ids = enc["input_ids"] if isinstance(enc, dict) or hasattr(enc, "__getitem__") else enc.input_ids
    if ids and isinstance(ids[0], list):
        ids = ids[0]
    return [int(x) for x in ids]


def _encode_sft_example(
    tokenizer: Any,
    messages: Sequence[Dict[str, str]],
    max_seq_len: int,
) -> Optional[Tuple[List[int], List[int]]]:
    """Encode chat example with -100 labels on all prompt tokens (completion-only loss)."""
    if len(messages) < 2 or messages[-1].get("role") != "assistant":
        return None

    prompt_msgs = list(messages[:-1])
    prompt_ids = _chat_to_ids(tokenizer, prompt_msgs, add_generation_prompt=True)
    full_ids = _chat_to_ids(tokenizer, list(messages), add_generation_prompt=False)
    if len(full_ids) <= len(prompt_ids):
        return None

    full_ids = full_ids[:max_seq_len]
    prompt_len = min(len(prompt_ids), len(full_ids))
    labels = [-100] * prompt_len + full_ids[prompt_len:]
    if all(x == -100 for x in labels):
        return None
    return full_ids, labels


class MaskedSFTDataset(Dataset):
    def __init__(self, rows: Sequence[Dict[str, Any]], tokenizer: Any, max_seq_len: int):
        self.samples: List[Tuple[List[int], List[int]]] = []
        for row in rows:
            enc = _encode_sft_example(tokenizer, _extract_messages(row), max_seq_len)
            if enc is not None:
                self.samples.append(enc)

    def __len__(self) -> int:
        return len(self.samples)

    def __getitem__(self, idx: int) -> Tuple[List[int], List[int]]:
        return self.samples[idx]


def make_sft_collate_fn(pad_token_id: int):
    def collate(batch: List[Tuple[List[int], List[int]]]) -> Dict[str, torch.Tensor]:
        max_len = max(len(x[0]) for x in batch)
        input_ids, attention_mask, labels = [], [], []
        for ids, lbls in batch:
            pad_n = max_len - len(ids)
            input_ids.append(ids + [pad_token_id] * pad_n)
            attention_mask.append([1] * len(ids) + [0] * pad_n)
            labels.append(lbls + [-100] * pad_n)
        return {
            "input_ids": torch.tensor(input_ids, dtype=torch.long),
            "attention_mask": torch.tensor(attention_mask, dtype=torch.long),
            "labels": torch.tensor(labels, dtype=torch.long),
        }

    return collate


def _resolve_split_files(data_dir: Path, split_name: str) -> Tuple[List[Dict[str, Any]], List[Dict[str, Any]]]:
    """Locate train & valid rows flexibly across common dataset_builder layouts."""
    candidates_train = [
        data_dir / f"{split_name}_train.jsonl",
        data_dir / f"train_{split_name}.jsonl",
        data_dir / f"sft_{split_name}_train.jsonl",
        data_dir / split_name / "train.jsonl",
    ]
    candidates_valid = [
        data_dir / f"{split_name}_valid.jsonl",
        data_dir / f"valid_{split_name}.jsonl",
        data_dir / f"sft_{split_name}_valid.jsonl",
        data_dir / split_name / "valid.jsonl",
    ]

    train_rows: List[Dict[str, Any]] = []
    valid_rows: List[Dict[str, Any]] = []

    for p in candidates_train:
        if p.exists():
            train_rows = _load_jsonl(p)
            break
    for p in candidates_valid:
        if p.exists():
            valid_rows = _load_jsonl(p)
            break

    # Fallback: filter unified train/valid jsonl by domain/kind tag
    if not train_rows:
        for unified_name in ("unified_train.jsonl", "train.jsonl"):
            up = data_dir / unified_name
            if up.exists():
                all_rows = _load_jsonl(up)
                if split_name == "unified":
                    train_rows = all_rows
                else:
                    train_rows = [
                        r for r in all_rows
                        if str(r.get("domain", r.get("kind", ""))).lower() == split_name
                    ]
                if train_rows:
                    break

    if not valid_rows:
        for unified_val in ("unified_valid.jsonl", "valid.jsonl"):
            vp = data_dir / unified_val
            if vp.exists():
                all_val = _load_jsonl(vp)
                if split_name == "unified":
                    valid_rows = all_val
                else:
                    filtered = [
                        r for r in all_val
                        if str(r.get("domain", r.get("kind", ""))).lower() == split_name
                    ]
                    valid_rows = filtered if filtered else all_val[: max(1, min(32, len(all_val)))]
                break

    if train_rows and not valid_rows:
        n_val = max(1, min(32, len(train_rows) // 10))
        valid_rows = train_rows[-n_val:]
        train_rows = train_rows[:-n_val] if len(train_rows) > n_val else train_rows

    return train_rows, valid_rows


# ---------------------------------------------------------------------------
# LoRA construction & SFT training
# ---------------------------------------------------------------------------

def _discover_linear_target_modules(model: torch.nn.Module) -> List[str]:
    """Discover all linear layer leaf names (excluding lm_head) for LoRA."""
    names = set()
    for full_name, mod in model.named_modules():
        if isinstance(mod, torch.nn.Linear):
            leaf = full_name.rsplit(".", 1)[-1]
            if leaf != "lm_head":
                names.add(leaf)
    return sorted(names)


def _load_base_model(model_id: str, dtype: torch.dtype, use_4bit: bool = False):
    tokenizer = AutoTokenizer.from_pretrained(model_id, trust_remote_code=True)
    if tokenizer.pad_token_id is None:
        tokenizer.pad_token_id = tokenizer.eos_token_id

    load_kwargs: Dict[str, Any] = {
        "trust_remote_code": True,
    }
    if use_4bit:
        from transformers import BitsAndBytesConfig

        load_kwargs["device_map"] = "auto" if torch.cuda.is_available() else None
        load_kwargs["quantization_config"] = BitsAndBytesConfig(
            load_in_4bit=True,
            bnb_4bit_compute_dtype=dtype,
            bnb_4bit_quant_type="nf4",
            bnb_4bit_use_double_quant=True,
        )
    else:
        load_kwargs["torch_dtype"] = dtype

    model = AutoModelForCausalLM.from_pretrained(model_id, **load_kwargs)
    if not use_4bit and torch.cuda.is_available():
        model = model.to("cuda")
    if hasattr(model.config, "use_cache"):
        model.config.use_cache = False
    return model, tokenizer


@torch.no_grad()
def _evaluate_sft(model: torch.nn.Module, val_loader: DataLoader, device: torch.device, dtype: torch.dtype) -> float:
    model.eval()
    total_loss = 0.0
    total_tokens = 0
    use_amp = device.type == "cuda" and dtype in (torch.float16, torch.bfloat16)
    for batch in val_loader:
        input_ids = batch["input_ids"].to(device)
        attention_mask = batch["attention_mask"].to(device)
        labels = batch["labels"].to(device)
        with torch.amp.autocast("cuda", dtype=dtype, enabled=use_amp):
            outputs = model(input_ids=input_ids, attention_mask=attention_mask, labels=labels)
        valid_toks = int((labels[:, 1:] != -100).sum().item())
        total_loss += float(outputs.loss.item()) * max(valid_toks, 1)
        total_tokens += max(valid_toks, 1)
    model.train()
    return total_loss / max(total_tokens, 1)


def train_sft_adapter(
    model_id: str,
    adapter_name: str,
    train_rows: Sequence[Dict[str, Any]],
    valid_rows: Sequence[Dict[str, Any]],
    out_dir: Path,
    *,
    epochs: int = 3,
    lr: float = 2e-4,
    warmup_ratio: float = 0.05,
    rank: int = 32,
    alpha: int = 64,
    max_seq_len: int = 1024,
    batch_size: int = 2,
    grad_accum: int = 8,
    use_4bit: bool = False,
    seed: int = 42,
) -> Dict[str, Any]:
    set_seed(seed)
    dtype = select_dtype()
    device = torch.device("cuda" if torch.cuda.is_available() else "cpu")

    base_model, tokenizer = _load_base_model(model_id, dtype=dtype, use_4bit=use_4bit)
    target_modules = _discover_linear_target_modules(base_model)
    lora_cfg = LoraConfig(
        task_type=TaskType.CAUSAL_LM,
        r=rank,
        lora_alpha=alpha,
        lora_dropout=0.05,
        bias="none",
        target_modules=target_modules,
    )
    model = get_peft_model(base_model, lora_cfg)
    for p in model.parameters():
        if p.requires_grad:
            p.data = p.data.float()
    model.enable_input_require_grads()
    model.gradient_checkpointing_enable()
    model.train()

    train_ds = MaskedSFTDataset(train_rows, tokenizer, max_seq_len)
    valid_ds = MaskedSFTDataset(valid_rows, tokenizer, max_seq_len)
    if len(train_ds) == 0:
        raise ValueError(f"Empty SFT dataset for {adapter_name}")

    collate = make_sft_collate_fn(tokenizer.pad_token_id)
    train_loader = DataLoader(train_ds, batch_size=batch_size, shuffle=True, collate_fn=collate)
    val_loader = DataLoader(valid_ds, batch_size=batch_size, shuffle=False, collate_fn=collate) if len(valid_ds) > 0 else None

    total_opt_steps = max(1, math.ceil(len(train_loader) / grad_accum) * epochs)
    warmup_steps = max(1, int(total_opt_steps * warmup_ratio))
    optimizer = torch.optim.AdamW(
        [p for p in model.parameters() if p.requires_grad],
        lr=lr,
        weight_decay=0.01,
    )
    scheduler = get_cosine_schedule_with_warmup(optimizer, warmup_steps, total_opt_steps)
    use_amp = device.type == "cuda" and dtype in (torch.float16, torch.bfloat16)
    scaler = torch.amp.GradScaler("cuda", enabled=(device.type == "cuda" and dtype == torch.float16))

    t0 = time.perf_counter()
    epoch_metrics: List[Dict[str, Any]] = []
    print(
        f"[{model_id} | {adapter_name}] start: train={len(train_ds)} valid={len(valid_ds)} "
        f"bs={batch_size} accum={grad_accum} dtype={dtype}",
        flush=True,
    )

    for ep in range(1, epochs + 1):
        optimizer.zero_grad(set_to_none=True)
        running_loss = 0.0
        steps_in_ep = 0
        for step_idx, batch in enumerate(train_loader, start=1):
            input_ids = batch["input_ids"].to(device)
            attention_mask = batch["attention_mask"].to(device)
            labels = batch["labels"].to(device)

            with torch.amp.autocast("cuda", dtype=dtype, enabled=use_amp):
                outputs = model(input_ids=input_ids, attention_mask=attention_mask, labels=labels)
                loss = outputs.loss / grad_accum
            scaler.scale(loss).backward()
            running_loss += float(outputs.loss.item())
            steps_in_ep += 1

            if step_idx % grad_accum == 0 or step_idx == len(train_loader):
                scaler.unscale_(optimizer)
                torch.nn.utils.clip_grad_norm_(model.parameters(), 1.0)
                scaler.step(optimizer)
                scaler.update()
                scheduler.step()
                optimizer.zero_grad(set_to_none=True)

            if step_idx % 40 == 0 or step_idx == len(train_loader):
                print(
                    f"  [{adapter_name}] ep={ep}/{epochs} step={step_idx}/{len(train_loader)} "
                    f"loss={running_loss / steps_in_ep:.4f} elapsed={time.perf_counter() - t0:.1f}s",
                    flush=True,
                )

        train_loss = running_loss / max(steps_in_ep, 1)
        val_loss = _evaluate_sft(model, val_loader, device, dtype) if val_loader is not None else None
        ep_info = {"epoch": ep, "train_loss": train_loss, "val_loss": val_loss}
        epoch_metrics.append(ep_info)
        print(f"[{model_id} | {adapter_name}] epoch {ep}/{epochs} train_loss={train_loss:.4f} val_loss={val_loss}", flush=True)

    out_dir.mkdir(parents=True, exist_ok=True)
    model.save_pretrained(str(out_dir), safe_serialization=True)
    elapsed_s = time.perf_counter() - t0

    del model, base_model, optimizer
    if torch.cuda.is_available():
        torch.cuda.empty_cache()

    return {
        "adapter": adapter_name,
        "model_id": model_id,
        "train_examples": len(train_ds),
        "valid_examples": len(valid_ds),
        "epochs": epochs,
        "rank": rank,
        "alpha": alpha,
        "lr": lr,
        "elapsed_s": elapsed_s,
        "epoch_metrics": epoch_metrics,
        "out_dir": str(out_dir),
    }


# ---------------------------------------------------------------------------
# Stage 3: DPO / Contrastive Preference Tuning via PEFT disable_adapter()
# ---------------------------------------------------------------------------

def _completion_logps(
    model: torch.nn.Module,
    input_ids: torch.Tensor,
    attention_mask: torch.Tensor,
    labels: torch.Tensor,
) -> torch.Tensor:
    """Compute sum of log-probabilities over non-masked (-100) completion tokens."""
    outputs = model(input_ids=input_ids, attention_mask=attention_mask)
    logits = outputs.logits[:, :-1, :].float()
    targets = labels[:, 1:]
    mask = targets != -100
    safe_targets = torch.where(mask, targets, torch.zeros_like(targets))
    log_probs = F.log_softmax(logits, dim=-1)
    token_logps = torch.gather(log_probs, dim=-1, index=safe_targets.unsqueeze(-1)).squeeze(-1)
    return (token_logps * mask.float()).sum(dim=-1)


class DPODataset(Dataset):
    def __init__(self, rows: Sequence[Dict[str, Any]], tokenizer: Any, max_seq_len: int):
        self.samples: List[Tuple[List[int], List[int], List[int], List[int]]] = []
        for row in rows:
            system = row.get("system")
            if "chosen_messages" in row and "rejected_messages" in row:
                chosen_msgs = row["chosen_messages"]
                rejected_msgs = row["rejected_messages"]
            else:
                chosen = str(row["chosen"])
                rejected = str(row["rejected"])
                raw_prompt = row["prompt"]
                if isinstance(raw_prompt, list):
                    base_msgs = list(raw_prompt)
                else:
                    base_msgs = (
                        [{"role": "system", "content": str(system)}] if system else []
                    ) + [{"role": "user", "content": str(raw_prompt)}]
                chosen_msgs = base_msgs + [{"role": "assistant", "content": chosen}]
                rejected_msgs = base_msgs + [{"role": "assistant", "content": rejected}]

            enc_w = _encode_sft_example(tokenizer, chosen_msgs, max_seq_len)
            enc_l = _encode_sft_example(tokenizer, rejected_msgs, max_seq_len)
            if enc_w is not None and enc_l is not None:
                self.samples.append((enc_w[0], enc_w[1], enc_l[0], enc_l[1]))

    def __len__(self) -> int:
        return len(self.samples)

    def __getitem__(self, idx: int):
        return self.samples[idx]


def train_dpo_stage3(
    model_id: str,
    sft_adapter_dir: Path,
    pref_path: Path,
    out_dir: Path,
    *,
    beta: float = 0.1,
    lr: float = 2e-5,
    epochs: int = 2,
    max_seq_len: int = 1024,
    batch_size: int = 1,
    grad_accum: int = 8,
    use_4bit: bool = False,
    seed: int = 42,
) -> Dict[str, Any]:
    """Run DPO using PEFT `disable_adapter()` so no second reference model is loaded."""
    set_seed(seed)
    dtype = select_dtype()
    device = torch.device("cuda" if torch.cuda.is_available() else "cpu")

    pref_rows = _load_jsonl(pref_path)
    base_model, tokenizer = _load_base_model(model_id, dtype=dtype, use_4bit=use_4bit)
    model = PeftModel.from_pretrained(base_model, str(sft_adapter_dir), is_trainable=True)
    for p in model.parameters():
        if p.requires_grad:
            p.data = p.data.float()
    model.enable_input_require_grads()
    model.gradient_checkpointing_enable()
    model.train()

    ds = DPODataset(pref_rows, tokenizer, max_seq_len)
    if len(ds) == 0:
        raise ValueError(f"Empty DPO dataset from {pref_path}")

    pad_id = tokenizer.pad_token_id

    def pad_pair(seqs: List[Tuple[List[int], List[int]]]) -> Tuple[torch.Tensor, torch.Tensor, torch.Tensor]:
        mlen = max(len(s[0]) for s in seqs)
        ids_b, mask_b, lbl_b = [], [], []
        for ids, lbl in seqs:
            p = mlen - len(ids)
            ids_b.append(ids + [pad_id] * p)
            mask_b.append([1] * len(ids) + [0] * p)
            lbl_b.append(lbl + [-100] * p)
        return (
            torch.tensor(ids_b, dtype=torch.long, device=device),
            torch.tensor(mask_b, dtype=torch.long, device=device),
            torch.tensor(lbl_b, dtype=torch.long, device=device),
        )

    def collate_dpo(batch):
        w_ids, w_mask, w_lbl = pad_pair([(b[0], b[1]) for b in batch])
        l_ids, l_mask, l_lbl = pad_pair([(b[2], b[3]) for b in batch])
        return w_ids, w_mask, w_lbl, l_ids, l_mask, l_lbl

    loader = DataLoader(ds, batch_size=batch_size, shuffle=True, collate_fn=collate_dpo)
    total_opt_steps = max(1, math.ceil(len(loader) / grad_accum) * epochs)
    optimizer = torch.optim.AdamW([p for p in model.parameters() if p.requires_grad], lr=lr, weight_decay=0.01)
    scheduler = get_cosine_schedule_with_warmup(optimizer, max(1, total_opt_steps // 10), total_opt_steps)
    use_amp = device.type == "cuda" and dtype in (torch.float16, torch.bfloat16)
    scaler = torch.amp.GradScaler("cuda", enabled=(device.type == "cuda" and dtype == torch.float16))

    t0 = time.perf_counter()
    ep_stats: List[Dict[str, Any]] = []
    print(f"[{model_id} | unified_dpo] start: pairs={len(ds)} bs={batch_size} accum={grad_accum} dtype={dtype}", flush=True)

    for ep in range(1, epochs + 1):
        optimizer.zero_grad(set_to_none=True)
        losses, margins, accs = [], [], []
        for step_idx, (w_ids, w_mask, w_lbl, l_ids, l_mask, l_lbl) in enumerate(loader, start=1):
            # Reference logprobs with LoRA disabled (zero extra reference model VRAM)
            with torch.no_grad():
                with torch.amp.autocast("cuda", dtype=dtype, enabled=use_amp):
                    with model.disable_adapter():
                        ref_w_logp = _completion_logps(model, w_ids, w_mask, w_lbl)
                        ref_l_logp = _completion_logps(model, l_ids, l_mask, l_lbl)

            with torch.amp.autocast("cuda", dtype=dtype, enabled=use_amp):
                pol_w_logp = _completion_logps(model, w_ids, w_mask, w_lbl)
                pol_l_logp = _completion_logps(model, l_ids, l_mask, l_lbl)

                pi_logratios = pol_w_logp - pol_l_logp
                ref_logratios = ref_w_logp - ref_l_logp
                logits_dpo = beta * (pi_logratios - ref_logratios)
                loss = -F.logsigmoid(logits_dpo).mean()

            scaler.scale(loss / grad_accum).backward()
            losses.append(float(loss.item()))
            margins.append(float(logits_dpo.mean().item()))
            accs.append(float((logits_dpo > 0).float().mean().item()))

            if step_idx % grad_accum == 0 or step_idx == len(loader):
                scaler.unscale_(optimizer)
                torch.nn.utils.clip_grad_norm_(model.parameters(), 1.0)
                scaler.step(optimizer)
                scaler.update()
                scheduler.step()
                optimizer.zero_grad(set_to_none=True)

            if step_idx % 50 == 0 or step_idx == len(loader):
                print(
                    f"  [unified_dpo] ep={ep}/{epochs} step={step_idx}/{len(loader)} "
                    f"loss={sum(losses)/len(losses):.4f} acc={sum(accs)/len(accs):.3f} elapsed={time.perf_counter()-t0:.1f}s",
                    flush=True,
                )

        stat = {
            "epoch": ep,
            "dpo_loss": sum(losses) / len(losses),
            "reward_margin": sum(margins) / len(margins),
            "reward_accuracy": sum(accs) / len(accs),
        }
        ep_stats.append(stat)
        print(
            f"[{model_id} | unified_dpo] epoch {ep}/{epochs} "
            f"loss={stat['dpo_loss']:.4f} acc={stat['reward_accuracy']:.3f} margin={stat['reward_margin']:.4f}",
            flush=True,
        )

    out_dir.mkdir(parents=True, exist_ok=True)
    model.save_pretrained(str(out_dir), safe_serialization=True)
    elapsed_s = time.perf_counter() - t0

    del model, base_model, optimizer
    if torch.cuda.is_available():
        torch.cuda.empty_cache()

    return {
        "adapter": "unified_dpo",
        "model_id": model_id,
        "beta": beta,
        "lr": lr,
        "epochs": epochs,
        "examples": len(ds),
        "elapsed_s": elapsed_s,
        "epoch_metrics": ep_stats,
        "out_dir": str(out_dir),
    }


# ---------------------------------------------------------------------------
# End-to-end runner & packaging
# ---------------------------------------------------------------------------

def _auto_batch_cfg(batch_size: Optional[int], grad_accum: Optional[int]) -> Tuple[int, int]:
    """Scale batch size by GPU VRAM to maximize throughput without OOM allocator stalls."""
    if batch_size is not None and grad_accum is not None:
        return batch_size, grad_accum
    if torch.cuda.is_available():
        vram_gb = torch.cuda.get_device_properties(0).total_memory / (1024 ** 3)
        if vram_gb >= 20.0:
            return batch_size or 6, grad_accum or 3
        return batch_size or 2, grad_accum or 8
    return batch_size or 2, grad_accum or 8


def run_pipeline(args: argparse.Namespace) -> Dict[str, Any]:
    data_dir = Path(args.data_dir)
    out_root = Path(args.out_dir)
    out_root.mkdir(parents=True, exist_ok=True)
    eff_bs, eff_accum = _auto_batch_cfg(args.batch_size, args.grad_accum)

    all_metrics: Dict[str, Any] = {
        "gpu": torch.cuda.get_device_name(0) if torch.cuda.is_available() else "cpu",
        "dtype": str(select_dtype()),
        "batch_size": eff_bs,
        "grad_accum": eff_accum,
        "models": {},
    }

    for model_id in args.models:
        slug = model_id.split("/")[-1]
        model_out = out_root / slug
        model_out.mkdir(parents=True, exist_ok=True)
        model_metrics: Dict[str, Any] = {"status": "ok", "adapters": []}

        try:
            # Stage 1 & 2: 4 modular domain adapters + unified_sft
            for split_name in (*DOMAINS, "unified"):
                adapter_label = "unified_sft" if split_name == "unified" else split_name
                train_rows, valid_rows = _resolve_split_files(data_dir, split_name)
                if not train_rows:
                    print(f"[WARN] No training rows found for {split_name} in {data_dir}; skipping.")
                    continue
                res = train_sft_adapter(
                    model_id=model_id,
                    adapter_name=adapter_label,
                    train_rows=train_rows,
                    valid_rows=valid_rows,
                    out_dir=model_out / adapter_label,
                    epochs=args.epochs,
                    lr=args.lr,
                    warmup_ratio=args.warmup_ratio,
                    rank=args.rank,
                    alpha=args.alpha,
                    max_seq_len=args.max_seq_len,
                    batch_size=eff_bs,
                    grad_accum=eff_accum,
                    use_4bit=args.use_4bit,
                    seed=args.seed,
                )
                model_metrics["adapters"].append(res)
                if args.drive_out_dir:
                    ckpt_dst = Path(args.drive_out_dir) / "checkpoints" / slug / adapter_label
                    ckpt_dst.parent.mkdir(parents=True, exist_ok=True)
                    shutil.copytree(model_out / adapter_label, ckpt_dst, dirs_exist_ok=True)

            # Stage 3: DPO on preference_train.jsonl
            pref_candidates = [
                data_dir / "preference_train.jsonl",
                data_dir / "dpo_train.jsonl",
            ]
            pref_path = next((p for p in pref_candidates if p.exists()), None)
            sft_base = model_out / "unified_sft"
            if pref_path is not None and sft_base.exists():
                dpo_res = train_dpo_stage3(
                    model_id=model_id,
                    sft_adapter_dir=sft_base,
                    pref_path=pref_path,
                    out_dir=model_out / "unified_dpo",
                    beta=args.dpo_beta,
                    lr=args.dpo_lr,
                    epochs=args.dpo_epochs,
                    max_seq_len=args.max_seq_len,
                    batch_size=max(1, eff_bs // 2),
                    grad_accum=max(2, eff_accum),
                    use_4bit=args.use_4bit,
                    seed=args.seed,
                )
                model_metrics["adapters"].append(dpo_res)
                if args.drive_out_dir:
                    ckpt_dst = Path(args.drive_out_dir) / "checkpoints" / slug / "unified_dpo"
                    ckpt_dst.parent.mkdir(parents=True, exist_ok=True)
                    shutil.copytree(model_out / "unified_dpo", ckpt_dst, dirs_exist_ok=True)
            else:
                print(f"[INFO] Skipping Stage 3 DPO for {model_id} (missing preference_train.jsonl or unified_sft).")

        except Exception as exc:
            # Graceful fallback (e.g., Qwen3.5 needing newer transformers on older Colab images)
            print(f"[WARN] Model {model_id} failed ({type(exc).__name__}: {exc}). Continuing.")
            model_metrics["status"] = "failed"
            model_metrics["error"] = f"{type(exc).__name__}: {exc}"

        all_metrics["models"][model_id] = model_metrics

        # Flush incremental tarball & metrics after each model so results are safe on Drive
        metrics_path = out_root / "training_metrics.json"
        with open(metrics_path, "w", encoding="utf-8") as f:
            json.dump(all_metrics, f, indent=2)
        if args.out_tar:
            tar_path = Path(args.out_tar)
            tar_path.parent.mkdir(parents=True, exist_ok=True)
            with tarfile.open(tar_path, "w:gz") as tar:
                tar.add(out_root, arcname="trained_adapters")
            if args.drive_out_dir:
                drive_dir = Path(args.drive_out_dir)
                drive_dir.mkdir(parents=True, exist_ok=True)
                shutil.copy2(tar_path, drive_dir / tar_path.name)
                shutil.copy2(metrics_path, drive_dir / "training_metrics.json")

    metrics_path = out_root / "training_metrics.json"
    with open(metrics_path, "w", encoding="utf-8") as f:
        json.dump(all_metrics, f, indent=2)

    if args.out_tar:
        tar_path = Path(args.out_tar)
        print(f"COLAB_TRAINING_COMPLETE: {tar_path}")

    return all_metrics


def build_parser() -> argparse.ArgumentParser:
    p = argparse.ArgumentParser(description="Colab CUDA GPU trainer for Infinite Field Coder")
    p.add_argument("--data-dir", required=True, help="Directory with SFT & preference JSONL files")
    p.add_argument("--out-dir", default="trained_adapters", help="Local output directory for adapters")
    p.add_argument("--out-tar", default="trained_adapters.tar.gz", help="Output .tar.gz archive")
    p.add_argument("--drive-out-dir", default=None, help="Optional Google Drive directory to copy outputs")
    p.add_argument("--models", nargs="+", default=list(DEFAULT_MODELS), help="HF model IDs to train")
    p.add_argument("--epochs", type=int, default=2)
    p.add_argument("--lr", type=float, default=2e-4)
    p.add_argument("--warmup-ratio", type=float, default=0.05)
    p.add_argument("--rank", type=int, default=32)
    p.add_argument("--alpha", type=int, default=64)
    p.add_argument("--max-seq-len", type=int, default=680)
    p.add_argument("--batch-size", type=int, default=None)
    p.add_argument("--grad-accum", type=int, default=None)
    p.add_argument("--dpo-beta", type=float, default=0.1)
    p.add_argument("--dpo-lr", type=float, default=2e-5)
    p.add_argument("--dpo-epochs", type=int, default=1)
    p.add_argument("--use-4bit", action="store_true", help="Enable bitsandbytes NF4 QLoRA")
    p.add_argument("--seed", type=int, default=42)
    return p


if __name__ == "__main__":
    run_pipeline(build_parser().parse_args())
