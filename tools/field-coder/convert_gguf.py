#!/usr/bin/env python3
"""Turn Field Coder's MLX LoRA adapters into llama.cpp GGUF LoRAs (plan docs/plans/field-coder Block 5).

MLX-LM stores lora_a as (in, r) and lora_b as (r, out) with y += scale * x @ a @ b. PEFT stores lora_A.weight as
(r, in) and lora_B.weight as (out, r) with y += (alpha / r) * B(A(x)). So A = a^T, B = b^T and alpha = scale * r.
Adapters already in PEFT layout (lora_A keys) are passed through. llama.cpp's convert_lora_to_gguf.py then writes
the GGUF against the Hugging Face base config.

Needs (CI only, never the 8 GB Mac): torch (CPU), safetensors, numpy, and a llama.cpp checkout for
convert_lora_to_gguf.py and its gguf-py.

Usage:
    python3 convert_gguf.py --adapters ADAPTERS_DIR --llama LLAMA_CPP_DIR --out OUT_DIR \
        [--base-model-id Qwen/Qwen2.5-Coder-3B-Instruct] [--outtype f16] [--only 3b/sound 3b/3d ...]
ADAPTERS_DIR holds <sub>/<route>/{adapter_config.json, adapters.safetensors} (the field-coder release tarballs).
Writes OUT_DIR/<sub>-<route>.gguf and OUT_DIR/loras.json {"<sub>/<route>": "<sub>-<route>.gguf"}.

Infinite, by Naman Soni (n1m21n), https://infinitedevices.org
"""
from __future__ import annotations

import argparse
import json
import re
import subprocess
import sys
import tempfile
from pathlib import Path
from typing import Dict, List


def find_adapters(root: Path) -> List[Path]:
    return sorted(p.parent for p in root.rglob("adapter_config.json")
                  if (p.parent / "adapters.safetensors").is_file() or (p.parent / "adapter_model.safetensors").is_file())


def mlx_to_peft(src: Path, dst: Path, base_model_id: str) -> None:
    import torch  # noqa: PLC0415
    from safetensors.torch import load_file, save_file  # noqa: PLC0415

    cfg = json.loads((src / "adapter_config.json").read_text())
    if (src / "adapter_model.safetensors").is_file() and "lora_parameters" not in cfg:
        # Already PEFT.
        dst.mkdir(parents=True, exist_ok=True)
        (dst / "adapter_config.json").write_text(json.dumps(cfg))
        (dst / "adapter_model.safetensors").write_bytes((src / "adapter_model.safetensors").read_bytes())
        return
    if cfg.get("fine_tune_type", "lora") != "lora":
        raise SystemExit(f"{src}: fine_tune_type {cfg.get('fine_tune_type')!r} is not plain LoRA")
    lp = cfg.get("lora_parameters", {})
    rank = int(lp.get("rank", lp.get("r", 8)))
    if "scale" not in lp:
        raise SystemExit(f"{src}: adapter_config.json has no lora_parameters.scale")
    scale = float(lp["scale"])

    w = load_file(str(src / "adapters.safetensors"))
    out: Dict[str, "torch.Tensor"] = {}
    targets = set()
    for k, t in w.items():
        m = re.match(r"^(.*)\.(lora_a|lora_b|lora_A|lora_B)(\.weight)?$", k)
        if not m:
            raise SystemExit(f"{src}: unexpected tensor {k}")
        mod, which = m.group(1), m.group(2)
        targets.add(mod.rsplit(".", 1)[-1])
        if not mod.startswith("model."):
            mod = "model." + mod
        t = t.to(torch.float32)
        if which == "lora_a":    # (in, r) -> (r, in)
            if t.shape[1] != rank:
                raise SystemExit(f"{src}: {k} shape {tuple(t.shape)} does not end in rank {rank}")
            out[f"base_model.model.{mod}.lora_A.weight"] = t.t().contiguous()
        elif which == "lora_b":  # (r, out) -> (out, r)
            if t.shape[0] != rank:
                raise SystemExit(f"{src}: {k} shape {tuple(t.shape)} does not start with rank {rank}")
            out[f"base_model.model.{mod}.lora_B.weight"] = t.t().contiguous()
        else:
            out[f"base_model.model.{mod}.{which}.weight"] = t.contiguous()
    dst.mkdir(parents=True, exist_ok=True)
    save_file(out, str(dst / "adapter_model.safetensors"))
    (dst / "adapter_config.json").write_text(json.dumps({
        "peft_type": "LORA", "task_type": "CAUSAL_LM", "base_model_name_or_path": base_model_id,
        "r": rank, "lora_alpha": scale * rank, "lora_dropout": 0.0, "bias": "none",
        "target_modules": sorted(targets), "fan_in_fan_out": False,
    }, indent=1))


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--adapters", required=True)
    ap.add_argument("--llama", required=True, help="llama.cpp checkout (convert_lora_to_gguf.py)")
    ap.add_argument("--out", required=True)
    ap.add_argument("--base-model-id", default="Qwen/Qwen2.5-Coder-3B-Instruct")
    ap.add_argument("--base", default=None, help="local HF base dir (config.json), instead of --base-model-id")
    ap.add_argument("--outtype", default="f16", choices=["f32", "f16", "bf16", "q8_0"])
    ap.add_argument("--only", nargs="*", default=None, help="routes to convert, e.g. 3b/sound")
    a = ap.parse_args()

    root, out = Path(a.adapters), Path(a.out)
    out.mkdir(parents=True, exist_ok=True)
    conv = Path(a.llama) / "convert_lora_to_gguf.py"
    if not conv.is_file():
        raise SystemExit(f"no {conv}")
    loras: Dict[str, str] = {}
    for d in find_adapters(root):
        route = d.relative_to(root).as_posix()
        if a.only and route not in a.only:
            continue
        name = route.replace("/", "-") + ".gguf"
        with tempfile.TemporaryDirectory() as td:
            peft = Path(td) / "peft"
            mlx_to_peft(d, peft, a.base_model_id)
            cmd = [sys.executable, str(conv), str(peft), "--outfile", str(out / name), "--outtype", a.outtype]
            cmd += ["--base", a.base] if a.base else ["--base-model-id", a.base_model_id]
            print("+", " ".join(cmd), flush=True)
            subprocess.run(cmd, check=True)
        loras[route] = name
        print(f"{route} -> {name} ({(out / name).stat().st_size / 1e6:.1f} MB)", flush=True)
    if not loras:
        raise SystemExit(f"no adapters under {root}")
    (out / "loras.json").write_text(json.dumps(loras, indent=1))
    return 0


if __name__ == "__main__":
    sys.exit(main())
