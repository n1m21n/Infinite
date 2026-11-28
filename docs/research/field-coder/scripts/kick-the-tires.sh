#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PROJ_DIR="$(cd "${SCRIPT_DIR}/.." && pwd)"
REPO_ROOT="$(cd "${PROJ_DIR}/../../.." && pwd)"
PYTHON_BIN="${PYTHON_BIN:-${REPO_ROOT}/build/field-coder/.venv/bin/python}"

if [ ! -x "${PYTHON_BIN}" ]; then
  PYTHON_BIN="$(command -v python3)"
fi

echo "==> [1/4] py_compile tools/field-coder/*.py and research scripts"
"${PYTHON_BIN}" -m py_compile \
  "${REPO_ROOT}/tools/field-coder/wsp.py" \
  "${REPO_ROOT}/tools/field-coder/colab_train.py" \
  "${REPO_ROOT}/tools/field-coder/make_colab_notebook.py" \
  "${REPO_ROOT}/tools/field-coder/train_local_mlx.py" \
  "${PROJ_DIR}/proofs/wsp_svd_theorem.py" \
  "${PROJ_DIR}/scripts/build_tables.py" \
  "${PROJ_DIR}/scripts/plot_figures.py"

echo "==> [2/4] Verify WSP Theorems 1-3"
"${PYTHON_BIN}" "${PROJ_DIR}/proofs/wsp_svd_theorem.py"

echo "==> [3/4] Synthetic WSP round-trip, PEFT->MLX forward equivalence, and TaskRouter latency"
"${PYTHON_BIN}" - "${REPO_ROOT}/tools/field-coder/wsp.py" <<'PY'
import importlib.util
import json
import sys
import tempfile
import time
from pathlib import Path

import mlx.core as mx
import mlx.nn as nn
import numpy as np
from mlx_lm.tuner.utils import load_adapters
from safetensors.numpy import save_file as save_st

wsp_path = Path(sys.argv[1])
spec = importlib.util.spec_from_file_location("wsp", str(wsp_path))
wsp = importlib.util.module_from_spec(spec)
spec.loader.exec_module(wsp)


class MiniBlock(nn.Module):
    def __init__(self, d_in=32, d_out=48):
        super().__init__()
        self.self_attn = nn.Module()
        self.self_attn.q_proj = nn.Linear(d_in, d_out, bias=False)
        self.linear_attn = nn.Module()
        self.linear_attn.in_proj_qkv = nn.Linear(d_in, d_out, bias=False)


class MiniModel(nn.Module):
    def __init__(self, d_in=32, d_out=48):
        super().__init__()
        self.layers = [MiniBlock(d_in, d_out), MiniBlock(d_in, d_out)]

    def __call__(self, x):
        return self.layers[0].self_attn.q_proj(x) + self.layers[1].linear_attn.in_proj_qkv(x)


rng = np.random.default_rng(7)
d_in, d_out, r, alpha = 32, 48, 8, 16.0
peft_scale = alpha / r

with tempfile.TemporaryDirectory() as tmp:
    tdir = Path(tmp)
    # 1. PEFT -> MLX conversion + exact forward-pass equivalence with LoRALinear
    peft_dir = tdir / "peft_sound"
    peft_dir.mkdir()
    a0 = rng.normal(scale=0.1, size=(r, d_in)).astype(np.float32)
    b0 = rng.normal(scale=0.1, size=(d_out, r)).astype(np.float32)
    a1 = rng.normal(scale=0.1, size=(r, d_in)).astype(np.float32)
    b1 = rng.normal(scale=0.1, size=(d_out, r)).astype(np.float32)

    save_st(
        {
            "base_model.model.layers.0.self_attn.q_proj.lora_A.weight": a0,
            "base_model.model.layers.0.self_attn.q_proj.lora_B.weight": b0,
            "base_model.model.language_model.model.layers.1.linear_attn.in_proj_qkv.lora_A.weight": a1,
            "base_model.model.language_model.model.layers.1.linear_attn.in_proj_qkv.lora_B.weight": b1,
        },
        str(peft_dir / "adapter_model.safetensors"),
    )
    (peft_dir / "adapter_config.json").write_text(
        json.dumps({"r": r, "lora_alpha": alpha, "lora_dropout": 0.0, "peft_type": "LORA"})
    )

    base_model = MiniModel(d_in, d_out)
    x_np = rng.normal(size=(4, d_in)).astype(np.float32)
    x_mx = mx.array(x_np)
    base_y = np.array(base_model(x_mx))

    mlx_sound = tdir / "mlx_sound"
    conv_res = wsp.convert_peft_to_mlx(peft_dir, base_model, mlx_sound)
    assert conv_res["rank"] == r and abs(conv_res["scale"] - peft_scale) < 1e-6

    load_adapters(base_model, str(mlx_sound))
    mlx_y = np.array(base_model(x_mx))

    # PyTorch PEFT formula: y_base + scale * ((x @ A^T) @ B^T)
    peft_delta = peft_scale * ((x_np @ a0.T) @ b0.T + (x_np @ a1.T) @ b1.T)
    fwd_err = float(np.max(np.abs(mlx_y - (base_y + peft_delta))))
    assert fwd_err < 1e-5, f"PEFT->MLX forward mismatch: {fwd_err}"

    # 2. Second synthetic adapter + inspect / compose_exact / compose_svd / compose_ties
    mlx_vis = tdir / "mlx_visual"
    peft_vis = tdir / "peft_vis"
    peft_vis.mkdir()
    a0v = rng.normal(scale=0.1, size=(r, d_in)).astype(np.float32)
    b0v = rng.normal(scale=0.1, size=(d_out, r)).astype(np.float32)
    save_st(
        {
            "base_model.model.layers.0.self_attn.q_proj.lora_A.weight": a0v,
            "base_model.model.layers.0.self_attn.q_proj.lora_B.weight": b0v,
        },
        str(peft_vis / "adapter_model.safetensors"),
    )
    (peft_vis / "adapter_config.json").write_text(
        json.dumps({"r": r, "lora_alpha": alpha, "lora_dropout": 0.0, "peft_type": "LORA"})
    )
    wsp.convert_peft_to_mlx(peft_vis, MiniModel(d_in, d_out), mlx_vis)

    insp = wsp.inspect_adapters([mlx_sound, mlx_vis])
    assert "mlx_sound__vs__mlx_visual" in insp["pairwise"]

    exact_dir = tdir / "exact"
    exact_res = wsp.compose_exact([(mlx_sound, 0.6), (mlx_vis, 0.4)], exact_dir)
    assert exact_res["rank"] == 2 * r
    exact_model = MiniModel(d_in, d_out)
    # Copy base weights so comparison matches
    for i in (0, 1):
        exact_model.layers[i].self_attn.q_proj.weight = base_model.layers[i].self_attn.q_proj.linear.weight
        exact_model.layers[i].linear_attn.in_proj_qkv.weight = base_model.layers[i].linear_attn.in_proj_qkv.linear.weight
    load_adapters(exact_model, str(exact_dir))
    y_exact = np.array(exact_model(x_mx))
    expected_exact = base_y + 0.6 * peft_delta + 0.4 * peft_scale * ((x_np @ a0v.T) @ b0v.T)
    exact_err = float(np.max(np.abs(y_exact - expected_exact)))
    assert exact_err < 1e-5, f"compose_exact forward mismatch: {exact_err}"

    svd_res = wsp.compose_svd([(mlx_sound, 0.6), (mlx_vis, 0.4)], target_rank=r, out_dir=tdir / "svd")
    assert svd_res["target_rank"] == r and 0.0 <= svd_res["energy_retained"] <= 1.000001

    ties_res = wsp.compose_ties([(mlx_sound, 0.6), (mlx_vis, 0.4)], density=0.3, target_rank=r, out_dir=tdir / "ties")
    assert ties_res["target_rank"] == r

    # 3. TaskRouter speed & correctness
    router = wsp.TaskRouter()
    t0 = time.perf_counter()
    w_s = router.route("Design a polyphonic FM synth with lowpass biquad filter", kind="field-synth")
    lat_ms = (time.perf_counter() - t0) * 1000.0
    assert abs(sum(w_s.values()) - 1.0) < 1e-9 and w_s["sound"] > 0.8 and lat_ms < 2.0

    print(
        json.dumps(
            {
                "peft_to_mlx_max_abs_err": fwd_err,
                "compose_exact_max_abs_err": exact_err,
                "compose_svd_energy_retained": svd_res["energy_retained"],
                "router_latency_ms": lat_ms,
                "status": "PASS",
            },
            indent=2,
        )
    )
PY

echo "==> [4/4] Running research_lint"
"${PYTHON_BIN}" "${REPO_ROOT}/tools/research/research_lint.py" "${PROJ_DIR}"
