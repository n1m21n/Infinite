#!/usr/bin/env python3
"""Field Coder v4 — Google Colab Pro Trainer (L4 / A100).

Modern multi-stage coding-model training pipeline with:
  0. Tokenizer & embedding fragmentation audit (`--inspect-tokenizer`)
  1. Stage 1: Continued Pre-Training (CPT) on `cpt_universe.jsonl` (sequence-packed)
  2. Stage 2: Adaptive System 1 + System 2 Thinking SFT (`<think>...</think>` ENABLED!)
              using Kahneman dual-process [PARSE]->[RECALL]->[DRAFT]->[VERIFY]->[REVISE]->[COMMIT]
  3. Stage 3: Zero-extra-VRAM DPO via PEFT `disable_adapter()`
  4. Stage 4: GRPO / RLVR (Group-Relative Policy Optimization, Schulman k3 KL penalty)
              verifying System 2 logical invariants + Field domain rules (+ optional Linux Infinite binary)
  5. Stage 5: Clean BF16/FP16 LoRA merge (never double-requantizes 4-bit weights!)

Default base: `Qwen/Qwen3.5-4B` (Apache 2.0, ~2.7–3.3 GB Q4_K_M — fits 8 GB M2 Mac w/ Infinite open).
Also supports `Qwen/Qwen3-4B`, `Qwen/Qwen3.5-2B`, and `Qwen/Qwen2.5-Coder-3B-Instruct`.

Infinite, by Naman Soni (n1m21n), https://infinitedevices.org
"""
from __future__ import annotations

import argparse
import json
import math
import os
import random
import re
import shutil
import subprocess
import sys
import tempfile
import time
from pathlib import Path
from typing import Any, Callable, Dict, List, Optional, Sequence, Tuple

import torch
import torch.nn.functional as F
from torch.utils.data import DataLoader, Dataset


DEFAULT_BASE_MODEL = "Qwen/Qwen3.5-4B"


def set_seed(seed: int) -> None:
    random.seed(seed)
    torch.manual_seed(seed)
    if torch.cuda.is_available():
        torch.cuda.manual_seed_all(seed)


def select_dtype() -> torch.dtype:
    if torch.cuda.is_available():
        major, _ = torch.cuda.get_device_capability(0)
        if major >= 8 and torch.cuda.is_bf16_supported():
            return torch.bfloat16
        return torch.float16
    return torch.float32


def load_jsonl(path: Path) -> List[Dict[str, Any]]:
    rows: List[Dict[str, Any]] = []
    with open(path, "r", encoding="utf-8") as f:
        for line in f:
            line = line.strip()
            if line:
                rows.append(json.loads(line))
    return rows


# ---------------------------------------------------------------------------
# Stage 0: Tokenizer & Embedding Audit
# ---------------------------------------------------------------------------

def inspect_tokenizer(tokenizer: Any, cpt_rows: Sequence[Dict[str, Any]]) -> Dict[str, Any]:
    """Measure how cleanly the base tokenizer encodes Field DSL vs Python/prose."""
    samples = {
        "field_pixel": (
            "param float speed = 1.6 [0.1, 8.0];\n"
            "p = (uv - 0.5) * vec2(aspect, 1.0);\n"
            "col = mix(vec3(0.05, 0.12, 0.35), vec3(0.15, 0.90, 0.95), smoothstep(0.2, 0.8, length(p)));"
        ),
        "field_sample": (
            "state float ph = 0.0\n"
            "ph = fract(ph + freq / max(sr, 1.0))\n"
            "out = sin(ph * 6.2831853) * gate * 0.45"
        ),
        "field_spectral": "mag *= 1.0 - smoothstep(cutoffHz - 200.0, cutoffHz + 200.0, binhz)",
        "system2_tags": "<think>\n[PARSE] test\n[RECALL]\n- rule\n[DRAFT] plan\n[VERIFY]\n- ok: TRUE\n[COMMIT] done\n</think>",
    }
    report: Dict[str, Any] = {
        "vocab_size": getattr(tokenizer, "vocab_size", None),
        "has_think_tokens": ("<think>" in tokenizer.get_vocab(), "</think>" in tokenizer.get_vocab())
        if hasattr(tokenizer, "get_vocab") else None,
        "chars_per_token": {},
    }
    for name, txt in samples.items():
        ids = tokenizer(txt, add_special_tokens=False)["input_ids"]
        report["chars_per_token"][name] = round(len(txt) / max(len(ids), 1), 2)
    if cpt_rows:
        sample_txt = "\n\n".join(r["text"] for r in cpt_rows[:50])
        ids = tokenizer(sample_txt, add_special_tokens=False)["input_ids"]
        report["cpt_sample_chars_per_token"] = round(len(sample_txt) / max(len(ids), 1), 2)
        report["estimated_cpt_tokens"] = int(sum(len(r["text"]) for r in cpt_rows) / max(report["cpt_sample_chars_per_token"], 0.5))
    return report


# ---------------------------------------------------------------------------
# Helpers: Model & LoRA setup
# ---------------------------------------------------------------------------

def discover_linear_targets(model: torch.nn.Module) -> Any:
    """Use PEFT 'all-linear' so Qwen3.5 Gated DeltaNet + Full Attention + MLP are ALL adapted.

    Hardcoding q_proj/k_proj/v_proj silently skips ~75% of Qwen3.5 hybrid layers!
    """
    return "all-linear"


def load_model_and_tokenizer(
    model_id: str,
    dtype: torch.dtype,
    use_4bit: bool = False,
) -> Tuple[Any, Any]:
    from transformers import AutoModelForCausalLM, AutoTokenizer

    tokenizer = AutoTokenizer.from_pretrained(model_id, trust_remote_code=True)
    if tokenizer.pad_token_id is None:
        tokenizer.pad_token_id = tokenizer.eos_token_id

    kwargs: Dict[str, Any] = {
        "trust_remote_code": True,
        "torch_dtype": dtype,
        "device_map": "auto",
    }
    if use_4bit:
        from transformers import BitsAndBytesConfig
        kwargs["quantization_config"] = BitsAndBytesConfig(
            load_in_4bit=True,
            bnb_4bit_quant_type="nf4",
            bnb_4bit_compute_dtype=dtype,
            bnb_4bit_use_double_quant=True,
        )
        # Use explicit SDPA if supported so dense Qwen3-4B hits fast FlashAttention-2 kernels on A100!
        if not use_4bit and "Qwen3.5" not in model_id:
            kwargs["attn_implementation"] = "sdpa"
    model = AutoModelForCausalLM.from_pretrained(model_id, **kwargs)
    model.config.use_cache = False
    if hasattr(model, "gradient_checkpointing_enable"):
        model.gradient_checkpointing_enable()
    return model, tokenizer


# ---------------------------------------------------------------------------
# Stage 1: Sequence-Packed Continued Pre-Training (CPT)
# ---------------------------------------------------------------------------

class PackedCPTDataset(Dataset):
    """Packs raw domain documents separated by EOS into fixed `seq_len` blocks."""

    def __init__(self, rows: Sequence[Dict[str, Any]], tokenizer: Any, seq_len: int = 2048):
        eos = tokenizer.eos_token_id or 0
        stream: List[int] = []
        for r in rows:
            txt = str(r.get("text") or "").strip()
            if not txt:
                continue
            ids = tokenizer(txt, add_special_tokens=False)["input_ids"]
            stream.extend(ids)
            stream.append(eos)
        self.chunks: List[List[int]] = []
        for i in range(0, len(stream) - seq_len, seq_len):
            self.chunks.append(stream[i : i + seq_len])
        if not self.chunks and len(stream) > 32:
            self.chunks.append(stream[:seq_len])

    def __len__(self) -> int:
        return len(self.chunks)

    def __getitem__(self, idx: int) -> Tuple[torch.Tensor, torch.Tensor]:
        t = torch.tensor(self.chunks[idx], dtype=torch.long)
        return t, t.clone()


def run_cpt_stage(
    model: Any,
    tokenizer: Any,
    cpt_path: Path,
    out_dir: Path,
    *,
    epochs: int = 2,
    seq_len: int = 2048,
    batch_size: int = 2,
    grad_accum: int = 8,
    lr: float = 1e-4,
    dtype: torch.dtype,
) -> Dict[str, Any]:
    from transformers import get_cosine_schedule_with_warmup

    rows = load_jsonl(cpt_path)
    ds = PackedCPTDataset(rows, tokenizer, seq_len=seq_len)
    loader = DataLoader(ds, batch_size=batch_size, shuffle=True, drop_last=False)
    device = next(model.parameters()).device
    total_steps = max(1, math.ceil(len(loader) / grad_accum) * epochs)
    opt = torch.optim.AdamW([p for p in model.parameters() if p.requires_grad], lr=lr, weight_decay=0.01)
    sched = get_cosine_schedule_with_warmup(opt, int(0.05 * total_steps), total_steps)

    model.train()
    history: List[float] = []
    t0 = time.time()
    for ep in range(1, epochs + 1):
        opt.zero_grad(set_to_none=True)
        ep_loss = 0.0
        for step, (input_ids, labels) in enumerate(loader, 1):
            input_ids = input_ids.to(device)
            labels = labels.to(device)
            with torch.amp.autocast("cuda", dtype=dtype, enabled=(device.type == "cuda")):
                out = model(input_ids=input_ids, labels=labels)
                loss = out.loss / grad_accum
            loss.backward()
            step_loss = float(out.loss.detach().item())
            ep_loss += step_loss
            if step % grad_accum == 0 or step == len(loader):
                torch.nn.utils.clip_grad_norm_(model.parameters(), 1.0)
                opt.step()
                sched.step()
                opt.zero_grad(set_to_none=True)
            if step == 1 or step % 25 == 0 or step == len(loader):
                elapsed = time.time() - t0
                done_global = (ep - 1) * len(loader) + step
                tot_global = epochs * len(loader)
                eta_min = ((elapsed / max(done_global, 1)) * (tot_global - done_global)) / 60.0
                print(
                    f"[CPT] ep {ep}/{epochs} step {step}/{len(loader)} loss={step_loss:.4f} "
                    f"elapsed={elapsed/60:.1f}m eta={eta_min:.1f}m",
                    flush=True,
                )
        avg = ep_loss / max(len(loader), 1)
        history.append(round(avg, 4))
        print(f"[CPT] ep {ep}/{epochs} packed_blocks={len(ds)} loss={avg:.4f} elapsed={time.time()-t0:.1f}s", flush=True)
        out_dir.mkdir(parents=True, exist_ok=True)
        model.save_pretrained(out_dir)

    out_dir.mkdir(parents=True, exist_ok=True)
    model.save_pretrained(out_dir)
    tokenizer.save_pretrained(out_dir)
    return {"stage": "cpt", "blocks": len(ds), "loss_history": history, "elapsed_s": round(time.time() - t0, 1)}


# ---------------------------------------------------------------------------
# Stage 2: Adaptive System 1 + System 2 Thinking SFT (<think> ENABLED!)
# ---------------------------------------------------------------------------

def _chat_ids_with_thinking(tokenizer: Any, messages: Sequence[Dict[str, str]], add_gen_prompt: bool) -> List[int]:
    """Render chat template WITH thinking enabled so `<think>...</think>` is trained natively."""
    try:
        txt = tokenizer.apply_chat_template(
            list(messages),
            tokenize=False,
            add_generation_prompt=add_gen_prompt,
            enable_thinking=True,
        )
    except TypeError:
        txt = tokenizer.apply_chat_template(
            list(messages),
            tokenize=False,
            add_generation_prompt=add_gen_prompt,
        )
    return [int(x) for x in tokenizer(txt, add_special_tokens=False)["input_ids"]]


class ThinkingSFTDataset(Dataset):
    """Completion-only loss masking preserving `<think>...</think>` + final code."""

    def __init__(self, rows: Sequence[Dict[str, Any]], tokenizer: Any, max_seq_len: int = 2048):
        self.items: List[Tuple[List[int], List[int]]] = []
        for r in rows:
            msgs = r.get("messages")
            if not isinstance(msgs, list) or len(msgs) < 2 or msgs[-1].get("role") != "assistant":
                continue
            p_ids = _chat_ids_with_thinking(tokenizer, msgs[:-1], add_gen_prompt=True)
            f_ids = _chat_ids_with_thinking(tokenizer, msgs, add_gen_prompt=False)
            if len(f_ids) <= len(p_ids):
                continue
            if len(f_ids) > max_seq_len:
                f_ids = f_ids[:max_seq_len]
            if len(p_ids) >= len(f_ids):
                continue
            labels = [-100] * len(p_ids) + f_ids[len(p_ids) :]
            self.items.append((f_ids, labels))

    def __len__(self) -> int:
        return len(self.items)

    def __getitem__(self, idx: int) -> Tuple[List[int], List[int]]:
        return self.items[idx]


def make_collate(pad_id: int) -> Callable:
    def _fn(batch: List[Tuple[List[int], List[int]]]) -> Dict[str, torch.Tensor]:
        max_len = max(len(x[0]) for x in batch)
        input_ids, labels, attn = [], [], []
        for ids, lbs in batch:
            pad = max_len - len(ids)
            input_ids.append(ids + [pad_id] * pad)
            labels.append(lbs + [-100] * pad)
            attn.append([1] * len(ids) + [0] * pad)
        return {
            "input_ids": torch.tensor(input_ids, dtype=torch.long),
            "labels": torch.tensor(labels, dtype=torch.long),
            "attention_mask": torch.tensor(attn, dtype=torch.long),
        }
    return _fn


def run_sft_stage(
    model: Any,
    tokenizer: Any,
    train_path: Path,
    valid_path: Path,
    out_dir: Path,
    *,
    epochs: int = 3,
    max_seq_len: int = 2048,
    batch_size: int = 2,
    grad_accum: int = 8,
    lr: float = 1.5e-4,
    dtype: torch.dtype,
) -> Dict[str, Any]:
    from transformers import get_cosine_schedule_with_warmup

    train_ds = ThinkingSFTDataset(load_jsonl(train_path), tokenizer, max_seq_len=max_seq_len)
    valid_ds = ThinkingSFTDataset(load_jsonl(valid_path), tokenizer, max_seq_len=max_seq_len)
    collate = make_collate(tokenizer.pad_token_id or 0)
    train_loader = DataLoader(train_ds, batch_size=batch_size, shuffle=True, collate_fn=collate)
    valid_loader = DataLoader(valid_ds, batch_size=batch_size, shuffle=False, collate_fn=collate)

    device = next(model.parameters()).device
    total_steps = max(1, math.ceil(len(train_loader) / grad_accum) * epochs)
    opt = torch.optim.AdamW([p for p in model.parameters() if p.requires_grad], lr=lr, weight_decay=0.01)
    sched = get_cosine_schedule_with_warmup(opt, int(0.06 * total_steps), total_steps)

    history: List[Dict[str, float]] = []
    t0 = time.time()
    for ep in range(1, epochs + 1):
        model.train()
        opt.zero_grad(set_to_none=True)
        t_loss = 0.0
        for step, batch in enumerate(train_loader, 1):
            batch = {k: v.to(device) for k, v in batch.items()}
            with torch.amp.autocast("cuda", dtype=dtype, enabled=(device.type == "cuda")):
                out = model(**batch)
                loss = out.loss / grad_accum
            loss.backward()
            s_loss = float(out.loss.detach().item())
            t_loss += s_loss
            if step % grad_accum == 0 or step == len(train_loader):
                torch.nn.utils.clip_grad_norm_(model.parameters(), 1.0)
                opt.step()
                sched.step()
                opt.zero_grad(set_to_none=True)
            if step == 1 or step % 50 == 0 or step == len(train_loader):
                elapsed = time.time() - t0
                done_g = (ep - 1) * len(train_loader) + step
                tot_g = epochs * len(train_loader)
                eta_m = ((elapsed / max(done_g, 1)) * (tot_g - done_g)) / 60.0
                print(f"[SFT] ep {ep}/{epochs} step {step}/{len(train_loader)} loss={s_loss:.4f} elapsed={elapsed/60:.1f}m eta={eta_m:.1f}m", flush=True)
        train_avg = t_loss / max(len(train_loader), 1)

        model.eval()
        v_loss = 0.0
        with torch.no_grad():
            for batch in valid_loader:
                batch = {k: v.to(device) for k, v in batch.items()}
                with torch.amp.autocast("cuda", dtype=dtype, enabled=(device.type == "cuda")):
                    v_loss += float(model(**batch).loss.item())
        val_avg = v_loss / max(len(valid_loader), 1)
        history.append({"epoch": ep, "train_loss": round(train_avg, 4), "val_loss": round(val_avg, 4)})
        print(f"[SFT-Sys2] ep {ep}/{epochs} train={train_avg:.4f} val={val_avg:.4f}", flush=True)

    out_dir.mkdir(parents=True, exist_ok=True)
    model.save_pretrained(out_dir)
    tokenizer.save_pretrained(out_dir)
    return {"stage": "sft_system2", "train_n": len(train_ds), "valid_n": len(valid_ds), "history": history, "elapsed_s": round(time.time() - t0, 1)}


# ---------------------------------------------------------------------------
# Stage 3: Zero-Extra-VRAM DPO (via PEFT `disable_adapter()`)
# ---------------------------------------------------------------------------

def run_dpo_stage(
    model: Any,
    tokenizer: Any,
    dpo_path: Path,
    out_dir: Path,
    *,
    epochs: int = 1,
    max_seq_len: int = 1536,
    batch_size: int = 1,
    grad_accum: int = 8,
    beta: float = 0.1,
    lr: float = 2e-5,
    max_pairs: int = 3315,
    dtype: torch.dtype,
) -> Dict[str, Any]:
    """Contrastive DPO over `(prompt, chosen, rejected)` using `disable_adapter()` ref logps."""
    from transformers import get_cosine_schedule_with_warmup

    raw = load_jsonl(dpo_path)[:max_pairs]
    pairs: List[Tuple[List[int], List[int], int]] = []
    for r in raw:
        p = str(r.get("prompt") or "")
        w = str(r.get("chosen") or "")
        l = str(r.get("rejected") or "")
        if not (p and w and l):
            continue
        p_ids = tokenizer(p, add_special_tokens=False)["input_ids"]
        w_ids = (p_ids + tokenizer(w, add_special_tokens=False)["input_ids"])[:max_seq_len]
        l_ids = (p_ids + tokenizer(l, add_special_tokens=False)["input_ids"])[:max_seq_len]
        if len(w_ids) <= len(p_ids) + 1 or len(l_ids) <= len(p_ids) + 1:
            continue
        pairs.append((w_ids, l_ids, len(p_ids)))

    device = next(model.parameters()).device
    opt = torch.optim.AdamW([p for p in model.parameters() if p.requires_grad], lr=lr, weight_decay=0.01)
    total_steps = max(1, math.ceil(len(pairs) / (batch_size * grad_accum)) * epochs)
    sched = get_cosine_schedule_with_warmup(opt, int(0.05 * total_steps), total_steps)

    def _sum_logp(mdl: Any, seq_ids: List[int], plen: int) -> torch.Tensor:
        t = torch.tensor([seq_ids], dtype=torch.long, device=device)
        out = mdl(input_ids=t)
        logits = out.logits[:, plen - 1 : -1, :]
        targets = t[:, plen:]
        return F.log_softmax(logits.float(), dim=-1).gather(-1, targets.unsqueeze(-1)).sum()

    model.train()
    history: List[Dict[str, float]] = []
    t0 = time.time()
    for ep in range(1, epochs + 1):
        random.shuffle(pairs)
        opt.zero_grad(set_to_none=True)
        tot_loss, wins = 0.0, 0
        for step, (w_ids, l_ids, plen) in enumerate(pairs, 1):
            with torch.no_grad(), model.disable_adapter():
                ref_w = _sum_logp(model, w_ids, plen)
                ref_l = _sum_logp(model, l_ids, plen)
            with torch.amp.autocast("cuda", dtype=dtype, enabled=(device.type == "cuda")):
                pol_w = _sum_logp(model, w_ids, plen)
                pol_l = _sum_logp(model, l_ids, plen)
                margin = beta * ((pol_w - ref_w) - (pol_l - ref_l))
                loss = -F.logsigmoid(margin) / grad_accum
            loss.backward()
            tot_loss += float(loss.detach().item()) * grad_accum
            if float(margin.detach().item()) > 0.0:
                wins += 1
            if step % grad_accum == 0 or step == len(pairs):
                torch.nn.utils.clip_grad_norm_(model.parameters(), 1.0)
                opt.step()
                sched.step()
                opt.zero_grad(set_to_none=True)
            if step == 1 or step % 100 == 0 or step == len(pairs):
                elapsed = time.time() - t0
                done_g = (ep - 1) * len(pairs) + step
                tot_g = epochs * len(pairs)
                eta_m = ((elapsed / max(done_g, 1)) * (tot_g - done_g)) / 60.0
                print(f"[DPO] ep {ep}/{epochs} step {step}/{len(pairs)} acc={wins/step:.3f} elapsed={elapsed/60:.1f}m eta={eta_m:.1f}m", flush=True)
        avg_loss = tot_loss / max(len(pairs), 1)
        acc = wins / max(len(pairs), 1)
        history.append({"epoch": ep, "dpo_loss": round(avg_loss, 4), "reward_acc": round(acc, 4)})
        print(f"[DPO] ep {ep}/{epochs} pairs={len(pairs)} loss={avg_loss:.4f} acc={acc:.4f}", flush=True)

    out_dir.mkdir(parents=True, exist_ok=True)
    model.save_pretrained(out_dir)
    tokenizer.save_pretrained(out_dir)
    return {"stage": "dpo", "pairs": len(pairs), "history": history, "elapsed_s": round(time.time() - t0, 1)}


# ---------------------------------------------------------------------------
# Stage 4: GRPO / RLVR (Group-Relative Policy Optimization w/ Verifier)
# ---------------------------------------------------------------------------

def score_field_rollout(domain: str, completion: str, infinite_bin: Optional[str] = None) -> float:
    """Continuous RLVR reward [0.0, 1.0]: System 2 integrity + Field rules + optional Infinite compile."""
    reward = 0.0
    if "<think>" in completion and "</think>" in completion:
        reward += 0.15
        think = completion.split("<think>", 1)[1].split("</think>", 1)[0]
        if all(tag in think for tag in ("[PARSE]", "[DRAFT]", "[VERIFY]", "[COMMIT]")) or "[FAST]" in think:
            reward += 0.15
        body = completion.split("</think>", 1)[1].strip()
    else:
        body = completion.strip()

    # Strip optional ```field fence
    m = re.search(r"```[a-zA-Z]*\n(.*?)```", body, flags=re.DOTALL)
    code = m.group(1).strip() if m else body
    if not code:
        return 0.0

    # Static Field invariants
    if not re.search(r"@[A-Za-z_]", code):
        reward += 0.12
    if not re.search(r"\bparam\s+int\b", code):
        reward += 0.08
    if not re.search(r"\.(?:[xyzw]+[rgba]|[rgba]+[xyzw])[xyzwrgba]*\b", code):
        reward += 0.08
    if domain in ("pixel", "field-pixel"):
        lines = [ln.strip() for ln in code.splitlines() if ln.strip() and not ln.strip().startswith("//")]
        if lines and all(ln.endswith(";") or ln.endswith("{") or ln.endswith("}") for ln in lines):
            reward += 0.12
        if re.search(r"\bcol\s*=", code):
            reward += 0.10
    elif domain in ("sample", "field-synth", "field-effect"):
        if re.search(r"\bout\s*=", code):
            reward += 0.14
        # Reward explicit anti-clipping headroom discipline & clamped filter stability!
        if re.search(r"\b(?:tanh|softclip|atan)\s*\(", code) or re.search(r"\*\s*0?\.[1-6]\d*", code):
            reward += 0.08
    elif domain in ("element", "field-primitive", "field-modifier"):
        if re.search(r"\b(?:P|N|Cd|uv)(?:\.[xyzrgba]+)?\s*[+\-*/]?=", code):
            reward += 0.22
    elif domain in ("bin", "spectral-field"):
        if re.search(r"\b(?:mag|phase|freq)\s*[+\-*/]?=", code):
            reward += 0.22
    elif domain in ("notes", "field-notes"):
        if "note(" in code and "tick(" in code:
            reward += 0.22
    else:
        reward += 0.15

    # Optional live headless Infinite Linux compile + render + audio oracle (+0.20 bonus!)
    if infinite_bin and os.path.exists(infinite_bin):
        kind_map = {
            "pixel": "field-pixel",
            "visual": "field-pixel",
            "sample": "field-effect",
            "sound": "field-synth",
            "element": "field-modifier",
            "3d": "field-modifier",
            "bin": "spectral-field",
            "notes": "field-notes",
            "graph": "field-graph",
        }
        if domain in kind_map:
            try:
                sys_path_added = False
                parent_fc = str(Path(__file__).resolve().parent.parent)
                if parent_fc not in sys.path:
                    sys.path.insert(0, parent_fc)
                    sys_path_added = True
                import oracles  # type: ignore
                target_kind = kind_map[domain]
                patch_text = code if code.lstrip().startswith("infinite-patch") else oracles.wrap_code_as_patch(code, target_kind)
                with tempfile.NamedTemporaryFile("w", suffix=".inf", delete=False) as tf:
                    tf.write(patch_text)
                    tmp = tf.name
                try:
                    cmd = [infinite_bin, "--validate", tmp, "--isolated"]
                    if not os.environ.get("DISPLAY") and shutil.which("xvfb-run"):
                        cmd = ["xvfb-run", "-a", "-s", "-screen 0 1280x720x24"] + cmd
                    proc = subprocess.run(cmd, capture_output=True, text=True, timeout=20)
                    last_line = [ln for ln in proc.stdout.splitlines() if ln.strip().startswith("{")]
                    rep = json.loads(last_line[-1]) if last_line else {}
                    if proc.returncode == 0 and rep.get("ok", False):
                        reward += 0.20
                finally:
                    try:
                        os.unlink(tmp)
                    except OSError:
                        pass
                if sys_path_added and parent_fc in sys.path:
                    sys.path.remove(parent_fc)
            except Exception:
                pass
    else:
        # Without Linux binary, re-normalize deterministic max score to 1.0
        reward = min(1.0, reward / 0.80)

    return round(min(1.0, max(0.0, reward)), 4)


def run_grpo_stage(
    model: Any,
    tokenizer: Any,
    prompts_path: Path,
    out_dir: Path,
    *,
    group_size: int = 6,
    max_new_tokens: int = 512,
    steps: int = 40,
    lr: float = 1e-5,
    kl_beta: float = 0.04,
    infinite_bin: Optional[str] = None,
    dtype: torch.dtype,
) -> Dict[str, Any]:
    """Lightweight on-policy GRPO loop with Schulman k3 KL penalty via `disable_adapter()`."""
    rows = load_jsonl(prompts_path)
    random.shuffle(rows)
    rows = rows[:steps]
    device = next(model.parameters()).device
    opt = torch.optim.AdamW([p for p in model.parameters() if p.requires_grad], lr=lr, weight_decay=0.0)

    def _seq_token_logps(mdl: Any, full_ids: torch.Tensor, prompt_len: int) -> torch.Tensor:
        out = mdl(input_ids=full_ids)
        logits = out.logits[:, prompt_len - 1 : -1, :]
        targets = full_ids[:, prompt_len:]
        lp = F.log_softmax(logits.float(), dim=-1)
        return lp.gather(-1, targets.unsqueeze(-1)).squeeze(-1)

    rewards_log: List[float] = []
    t0 = time.time()
    for idx, row in enumerate(rows, 1):
        msgs = row["messages"][:-1]
        domain = str(row.get("domain", "pixel"))
        prompt_ids = _chat_ids_with_thinking(tokenizer, msgs, add_gen_prompt=True)
        p_tensor = torch.tensor([prompt_ids], dtype=torch.long, device=device)
        p_mask = torch.ones_like(p_tensor)
        pad_id = tokenizer.pad_token_id if tokenizer.pad_token_id is not None else tokenizer.eos_token_id

        # 1. Sample G rollouts
        model.eval()
        model.config.use_cache = True
        with torch.no_grad():
            gens = model.generate(
                p_tensor.expand(group_size, -1),
                attention_mask=p_mask.expand(group_size, -1),
                max_new_tokens=max_new_tokens,
                do_sample=True,
                temperature=0.85,
                top_p=0.95,
                pad_token_id=pad_id,
            )
        model.config.use_cache = False

        texts = [tokenizer.decode(g[len(prompt_ids):], skip_special_tokens=True) for g in gens]
        rewards = torch.tensor([score_field_rollout(domain, t, infinite_bin) for t in texts], dtype=torch.float32)
        rewards_log.append(float(rewards.mean().item()))

        std = float(rewards.std().item())
        if std < 1e-4:
            continue  # zero-variance group gives no gradient
        adv = (rewards - rewards.mean()) / (std + 1e-6)

        # 2. Policy update with reference logps from `disable_adapter()`
        model.train()
        opt.zero_grad(set_to_none=True)
        group_loss = 0.0
        for g_idx in range(group_size):
            seq = gens[g_idx : g_idx + 1]
            if seq.shape[1] <= len(prompt_ids) + 1:
                continue
            with torch.no_grad(), model.disable_adapter():
                ref_lp = _seq_token_logps(model, seq, len(prompt_ids))
            with torch.amp.autocast("cuda", dtype=dtype, enabled=(device.type == "cuda")):
                cur_lp = _seq_token_logps(model, seq, len(prompt_ids))
            # Schulman k3 unbiased non-negative KL estimator
            ratio_ref = torch.exp((ref_lp - cur_lp).clamp(-10.0, 10.0))
            kl = (ratio_ref - (ref_lp - cur_lp) - 1.0).mean()
            pg = -adv[g_idx].to(device) * cur_lp.mean()
            loss = (pg + kl_beta * kl) / group_size
            loss.backward()
            group_loss += float(loss.detach().item())

        torch.nn.utils.clip_grad_norm_(model.parameters(), 1.0)
        opt.step()
        if idx % 5 == 0 or idx == len(rows):
            print(f"[GRPO] step {idx}/{len(rows)} mean_r={rewards.mean():.3f} std_r={std:.3f} loss={group_loss:.4f}", flush=True)

    out_dir.mkdir(parents=True, exist_ok=True)
    model.save_pretrained(out_dir)
    tokenizer.save_pretrained(out_dir)
    return {
        "stage": "grpo_rlvr",
        "steps": len(rows),
        "mean_reward_first5": round(sum(rewards_log[:5]) / max(len(rewards_log[:5]), 1), 4),
        "mean_reward_last5": round(sum(rewards_log[-5:]) / max(len(rewards_log[-5:]), 1), 4),
        "elapsed_s": round(time.time() - t0, 1),
    }


# ---------------------------------------------------------------------------
# Stage 5: Clean FP16/BF16 LoRA Merge
# ---------------------------------------------------------------------------

def merge_adapter_fp16(base_model_id: str, adapter_dir: Path, merged_out: Path) -> None:
    """Merge LoRA cleanly in full BF16/FP16 (NEVER merge directly into 4-bit!)."""
    from peft import PeftModel
    from transformers import AutoModelForCausalLM, AutoTokenizer

    dtype = torch.bfloat16 if torch.cuda.is_available() and torch.cuda.is_bf16_supported() else torch.float16
    base = AutoModelForCausalLM.from_pretrained(base_model_id, torch_dtype=dtype, device_map="auto", trust_remote_code=True)
    tok = AutoTokenizer.from_pretrained(base_model_id, trust_remote_code=True)
    peft_m = PeftModel.from_pretrained(base, str(adapter_dir))
    merged = peft_m.merge_and_unload()
    merged_out.mkdir(parents=True, exist_ok=True)
    merged.save_pretrained(merged_out, safe_serialization=True)
    tok.save_pretrained(merged_out)
    print(f"Clean merged model saved to {merged_out}")


# ---------------------------------------------------------------------------
# CLI
# ---------------------------------------------------------------------------

def main(argv: Optional[List[str]] = None) -> int:
    ap = argparse.ArgumentParser(description="Field Coder v4 Colab Pro Trainer")
    ap.add_argument("--base-model", default=DEFAULT_BASE_MODEL)
    ap.add_argument("--init-adapter", type=Path, default=None, help="Resume/branch from an existing LoRA adapter (e.g. shared CPT)")
    ap.add_argument("--data-dir", type=Path, required=True)
    ap.add_argument("--out-dir", type=Path, default=Path("/content/fc_v4_out"))
    ap.add_argument("--stages", default="inspect,cpt,sft,grpo,merge", help="Comma-separated stages")
    ap.add_argument("--lora-r", type=int, default=64)
    ap.add_argument("--lora-alpha", type=int, default=128)
    ap.add_argument("--use-4bit", action="store_true", help="Enable NF4 QLoRA (saves VRAM on L4)")
    ap.add_argument("--cpt-epochs", type=int, default=2)
    ap.add_argument("--sft-epochs", type=int, default=3)
    ap.add_argument("--dpo-epochs", type=int, default=1)
    ap.add_argument("--dpo-max-pairs", type=int, default=3315)
    ap.add_argument("--grpo-steps", type=int, default=40)
    ap.add_argument("--batch-size", type=int, default=2)
    ap.add_argument("--grad-accum", type=int, default=8)
    ap.add_argument("--infinite-bin", default=None, help="Optional Linux headless Infinite binary for RLVR")
    ap.add_argument("--seed", type=int, default=42)
    args = ap.parse_args(argv)

    set_seed(args.seed)
    dtype = select_dtype()
    stages = [s.strip() for s in args.stages.split(",") if s.strip()]
    metrics: Dict[str, Any] = {"base_model": args.base_model, "dtype": str(dtype), "stages": {}}

    model, tokenizer = load_model_and_tokenizer(args.base_model, dtype=dtype, use_4bit=args.use_4bit)

    if "inspect" in stages:
        cpt_rows = load_jsonl(args.data_dir / "cpt_universe.jsonl") if (args.data_dir / "cpt_universe.jsonl").exists() else []
        rep = inspect_tokenizer(tokenizer, cpt_rows)
        metrics["stages"]["inspect"] = rep
        print("Tokenizer Audit:", json.dumps(rep, indent=2), flush=True)

    if any(s in stages for s in ("cpt", "sft", "dpo", "grpo")):
        from peft import LoraConfig, PeftModel, TaskType, get_peft_model
        if args.init_adapter and args.init_adapter.exists():
            print(f"Loading existing LoRA adapter from {args.init_adapter} (trainable=True)...", flush=True)
            model = PeftModel.from_pretrained(model, str(args.init_adapter), is_trainable=True)
        else:
            targets = discover_linear_targets(model)
            lcfg = LoraConfig(
                task_type=TaskType.CAUSAL_LM,
                r=args.lora_r,
                lora_alpha=args.lora_alpha,
                lora_dropout=0.05,
                target_modules=targets,
            )
            model = get_peft_model(model, lcfg)
        model.print_trainable_parameters()

    final_adapter = args.out_dir / "adapter_final"
    if "cpt" in stages:
        cpt_out = args.out_dir / "adapter_cpt"
        metrics["stages"]["cpt"] = run_cpt_stage(
            model, tokenizer, args.data_dir / "cpt_universe.jsonl", cpt_out,
            epochs=args.cpt_epochs, batch_size=args.batch_size, grad_accum=args.grad_accum, dtype=dtype,
        )
        final_adapter = cpt_out

    if "sft" in stages:
        sft_out = args.out_dir / "adapter_sft_sys2"
        metrics["stages"]["sft"] = run_sft_stage(
            model, tokenizer, args.data_dir / "sft_v4_train.jsonl", args.data_dir / "sft_v4_valid.jsonl", sft_out,
            epochs=args.sft_epochs, batch_size=args.batch_size, grad_accum=args.grad_accum, dtype=dtype,
        )
        final_adapter = sft_out

    if "dpo" in stages:
        dpo_file = args.data_dir / "dpo_v5_train.jsonl"
        if not dpo_file.exists():
            dpo_file = args.data_dir / "preference_train.jsonl"
        dpo_out = args.out_dir / "adapter_dpo"
        metrics["stages"]["dpo"] = run_dpo_stage(
            model, tokenizer, dpo_file, dpo_out,
            epochs=args.dpo_epochs, max_pairs=args.dpo_max_pairs, dtype=dtype,
        )
        final_adapter = dpo_out

    if "grpo" in stages:
        grpo_out = args.out_dir / "adapter_grpo_rlvr"
        metrics["stages"]["grpo"] = run_grpo_stage(
            model, tokenizer, args.data_dir / "sft_v4_train.jsonl", grpo_out,
            steps=args.grpo_steps, infinite_bin=args.infinite_bin, dtype=dtype,
        )
        final_adapter = grpo_out

    args.out_dir.mkdir(parents=True, exist_ok=True)
    (args.out_dir / "metrics_v4.json").write_text(json.dumps(metrics, indent=2), encoding="utf-8")

    if "merge" in stages and not args.use_4bit:
        del model
        torch.cuda.empty_cache()
        merge_adapter_fp16(args.base_model, final_adapter, args.out_dir / "merged_bf16")

    return 0


if __name__ == "__main__":
    raise SystemExit(main())
