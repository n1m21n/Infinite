#!/usr/bin/env python3
"""Generate a valid nbformat v4 Google Colab notebook for Field Coder GPU training.

Writes ``tools/field-coder/Field_Coder_Colab_Trainer.ipynb`` by default (or a custom
path via ``--out``). Uses pure stdlib ``json`` so no extra ``nbformat`` dependency
is needed in the local venv.
"""

from __future__ import annotations

import argparse
import json
from pathlib import Path
from typing import Dict, List


DRIVE_DIR = "/content/drive/MyDrive/Infinite-Cloud-Training/field-coder"


def _md_cell(source: str) -> Dict:
    return {
        "cell_type": "markdown",
        "metadata": {},
        "source": [line + "\n" for line in source.splitlines()],
    }


def _code_cell(source: str) -> Dict:
    return {
        "cell_type": "code",
        "execution_count": None,
        "metadata": {},
        "outputs": [],
        "source": [line + "\n" for line in source.splitlines()],
    }


def build_notebook_dict(drive_dir: str = DRIVE_DIR) -> Dict:
    cells: List[Dict] = [
        _md_cell(
            "# Infinite Field Coder — Colab GPU LoRA + DPO Trainer (v3)\n\n"
            "Trains four modular rank-32 (`alpha=64`) domain LoRAs (`sound`, `visual`, `3d`, `graph`), "
            "a unified SFT adapter (`unified_sft`), and a Stage-3 DPO adapter (`unified_dpo`) on "
            "`Qwen/Qwen2.5-Coder-1.5B-Instruct` and `Qwen/Qwen2.5-Coder-3B-Instruct` (4-bit QLoRA)."
        ),
        _code_cell(
            "import torch\n"
            "!nvidia-smi\n"
            "assert torch.cuda.is_available(), 'CUDA GPU runtime required (Runtime -> Change runtime type -> GPU)'\n"
            "print('GPU:', torch.cuda.get_device_name(0), 'bf16:', torch.cuda.is_bf16_supported())"
        ),
        _code_cell(
            "from google.colab import drive\n"
            "drive.mount('/content/drive')\n"
            f"DRIVE_DIR = '{drive_dir}'\n"
            "import os, shutil\n"
            "os.makedirs('/content/field_coder_work/data', exist_ok=True)\n"
            "shutil.copy2(f'{DRIVE_DIR}/field_coder_data_v3.tar.gz', '/content/field_coder_work/field_coder_data_v3.tar.gz')\n"
            "shutil.copy2(f'{DRIVE_DIR}/colab_train.py', '/content/field_coder_work/colab_train.py')\n"
            "!tar -xzf /content/field_coder_work/field_coder_data_v3.tar.gz -C /content/field_coder_work/data\n"
            "!ls -lh /content/field_coder_work/data"
        ),
        _code_cell(
            "!pip -q install -U peft accelerate safetensors datasets bitsandbytes 'transformers>=4.51.0'"
        ),
        _code_cell(
            "%cd /content/field_coder_work\n"
            "!python3 -u colab_train.py \\\n"
            "  --data-dir /content/field_coder_work/data \\\n"
            "  --out-dir /content/field_coder_work/trained_adapters \\\n"
            "  --out-tar /content/field_coder_work/trained_adapters_1.5b_v3.tar.gz \\\n"
            f"  --drive-out-dir '{drive_dir}' \\\n"
            "  --models Qwen/Qwen2.5-Coder-1.5B-Instruct \\\n"
            "  --epochs 2 --dpo-epochs 1 --lr 2e-4 --rank 32 --alpha 64 --max-seq-len 1280"
        ),
        _code_cell(
            "%cd /content/field_coder_work\n"
            "!python3 -u colab_train.py \\\n"
            "  --data-dir /content/field_coder_work/data \\\n"
            "  --out-dir /content/field_coder_work/trained_adapters \\\n"
            "  --out-tar /content/field_coder_work/trained_adapters_v3.tar.gz \\\n"
            f"  --drive-out-dir '{drive_dir}' \\\n"
            "  --models Qwen/Qwen2.5-Coder-3B-Instruct --use-4bit \\\n"
            "  --epochs 2 --dpo-epochs 1 --lr 2e-4 --rank 32 --alpha 64 --max-seq-len 1280"
        ),
        _code_cell(
            "import os, json\n"
            f"out_tar = '{drive_dir}/trained_adapters_v3.tar.gz'\n"
            f"metrics_file = '{drive_dir}/training_metrics.json'\n"
            "assert os.path.exists(out_tar), f'Missing {out_tar}'\n"
            "with open(metrics_file) as f:\n"
            "    print(json.dumps(json.load(f), indent=2))\n"
            "print(f'COLAB_TRAINING_COMPLETE: {out_tar}')"
        ),
    ]

    return {
        "nbformat": 4,
        "nbformat_minor": 5,
        "metadata": {
            "kernelspec": {
                "display_name": "Python 3",
                "language": "python",
                "name": "python3",
            },
            "language_info": {
                "name": "python",
                "version": "3.11.0",
            },
            "accelerator": "GPU",
        },
        "cells": cells,
    }


def write_notebook(out_path: Path, drive_dir: str = DRIVE_DIR) -> Path:
    out_path.parent.mkdir(parents=True, exist_ok=True)
    nb = build_notebook_dict(drive_dir=drive_dir)
    with open(out_path, "w", encoding="utf-8") as f:
        json.dump(nb, f, indent=2)
    return out_path


def main() -> int:
    default_out = Path(__file__).resolve().parent / "Field_Coder_Colab_Trainer.ipynb"
    p = argparse.ArgumentParser(description="Generate Field_Coder_Colab_Trainer.ipynb")
    p.add_argument("--out", default=str(default_out), help="Output .ipynb path")
    p.add_argument("--drive-dir", default=DRIVE_DIR, help="Google Drive staging folder")
    args = p.parse_args()
    out = write_notebook(Path(args.out), drive_dir=args.drive_dir)
    print(f"Wrote {out}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
