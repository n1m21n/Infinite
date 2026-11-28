#!/usr/bin/env python3
"""Weight-Space Programming (WSP) toolkit for Infinite Field Coder.

Provides verified LoRA adapter conversion (PyTorch PEFT <-> MLX), geometric
subspace inspection (QR-accelerated Frobenius norms, singular value spectra,
Roy-Vetterli effective rank, pairwise Frobenius cosine & Grassmannian principal
subspace overlap), exact rank-concatenation, Eckart-Young SVD compression,
TIES-merging, and fast deterministic TaskRouter (<2 ms).
"""

from __future__ import annotations

import argparse
import json
import math
import re
import sys
import time
from pathlib import Path
from typing import Any, Dict, Iterable, List, Mapping, Optional, Sequence, Tuple, Union

import mlx.core as mx
import mlx.nn as nn
import numpy as np
from mlx.utils import tree_flatten
from safetensors import safe_open
from safetensors.numpy import save_file as save_numpy_safetensors


# ---------------------------------------------------------------------------
# Key normalization & PEFT -> MLX conversion
# ---------------------------------------------------------------------------

_CANONICAL_LAYER_RE = re.compile(r"(layers\.\d+\..+)$")
_STRIP_PREFIXES = (
    "base_model.model.language_model.model.",
    "base_model.model.model.",
    "base_model.model.",
    "language_model.model.",
    "model.",
)


def canonical_layer_suffix(name: str) -> str:
    """Normalize a module or tensor key to canonical ``layers.<idx>.<subpath>`` form."""
    m = _CANONICAL_LAYER_RE.search(name)
    if m:
        return m.group(1)
    for prefix in _STRIP_PREFIXES:
        if name.startswith(prefix):
            return name[len(prefix) :]
    return name


def _load_safetensors_numpy(path: Path) -> Dict[str, np.ndarray]:
    """Load safetensors into float32/float64-friendly numpy arrays (handles bf16)."""
    arrays: Dict[str, np.ndarray] = {}
    with safe_open(str(path), framework="numpy") as f:
        for k in f.keys():
            arrays[k] = f.get_tensor(k)
    return arrays


def _to_float64(arr: Any) -> np.ndarray:
    """Convert numpy or MLX array (including bfloat16) to float64 numpy array."""
    if isinstance(arr, mx.array):
        return np.array(arr.astype(mx.float32), dtype=np.float64)
    np_arr = np.asarray(arr)
    if np_arr.dtype.name == "bfloat16":
        # Convert via MLX if numpy holds ml_dtypes bfloat16 or structured dtype
        return np.array(mx.array(np_arr).astype(mx.float32), dtype=np.float64)
    return np_arr.astype(np.float64, copy=False)


def _load_peft_weights(peft_dir: Path) -> Dict[str, np.ndarray]:
    """Load PEFT adapter weights from safetensors (or .bin fallback if torch exists)."""
    st_path = peft_dir / "adapter_model.safetensors"
    if st_path.exists():
        try:
            return _load_safetensors_numpy(st_path)
        except Exception:
            # Fallback via mx.load which natively reads bfloat16 safetensors
            mx_loaded = mx.load(str(st_path))
            return {k: _to_float64(v).astype(np.float32) for k, v in mx_loaded.items()}
    bin_path = peft_dir / "adapter_model.bin"
    if bin_path.exists():
        try:
            import torch  # type: ignore

            state = torch.load(str(bin_path), map_location="cpu", weights_only=True)
            return {k: v.detach().cpu().float().numpy() for k, v in state.items()}
        except ImportError as exc:
            raise RuntimeError(
                f"Found {bin_path} without adapter_model.safetensors and torch is not installed."
            ) from exc
    raise FileNotFoundError(
        f"No adapter_model.safetensors or adapter_model.bin found in {peft_dir}"
    )


def _resolve_target_model_specs(
    mlx_base_model: Union[str, Path, nn.Module, Mapping[str, Tuple[int, int]]],
) -> Tuple[Dict[str, Tuple[int, int]], int]:
    """Return ({canonical_suffix: (full_mlx_key, (input_dims, output_dims))}, num_layers).

    Supports:
      - Path or HF repo ID loadable via ``mlx_lm.load``
      - An instantiated ``mlx.nn.Module``
      - A mapping ``{mlx_module_key: (input_dims, output_dims)}`` for offline tests
    """
    specs: Dict[str, Tuple[str, Tuple[int, int]]] = {}
    num_layers = 0

    if isinstance(mlx_base_model, nn.Module):
        model = mlx_base_model
    elif isinstance(mlx_base_model, Mapping):
        for full_key, dims in mlx_base_model.items():
            in_d, out_d = int(dims[0]), int(dims[1])
            canon = canonical_layer_suffix(full_key)
            specs[canon] = (full_key, (in_d, out_d))
            m = re.search(r"layers\.(\d+)\.", canon)
            if m:
                num_layers = max(num_layers, int(m.group(1)) + 1)
        return specs, max(num_layers, 1)
    elif isinstance(mlx_base_model, (str, Path)):
        from mlx_lm import load as mlx_load

        model, _ = mlx_load(str(mlx_base_model))
    else:
        raise TypeError(f"Unsupported mlx_base_model type: {type(mlx_base_model)!r}")

    if hasattr(model, "layers"):
        num_layers = len(model.layers)

    # Inspect all Linear / QuantizedLinear / LoRALinear modules via named_modules
    for name, mod in model.named_modules():
        base_mod = mod.linear if hasattr(mod, "linear") and hasattr(mod, "lora_a") else mod
        if isinstance(base_mod, nn.QuantizedLinear):
            output_dims, packed_in = base_mod.weight.shape
            input_dims = packed_in * 32 // base_mod.bits
        elif isinstance(base_mod, nn.Linear):
            output_dims, input_dims = base_mod.weight.shape
        else:
            continue
        canon = canonical_layer_suffix(name)
        specs[canon] = (name, (int(input_dims), int(output_dims)))

    # Fallback via tree_flatten if custom module layout lacks named_modules coverage
    if not specs:
        for pname, param in tree_flatten(model.parameters()):
            if pname.endswith(".weight") and param.ndim == 2:
                mod_name = pname[: -len(".weight")]
                out_d, in_d = param.shape
                canon = canonical_layer_suffix(mod_name)
                specs[canon] = (mod_name, (int(in_d), int(out_d)))
                m = re.search(r"layers\.(\d+)\.", canon)
                if m:
                    num_layers = max(num_layers, int(m.group(1)) + 1)

    return specs, max(num_layers, 1)


def convert_peft_to_mlx(
    peft_dir: Union[str, Path],
    mlx_base_model: Union[str, Path, nn.Module, Mapping[str, Tuple[int, int]]],
    out_dir: Union[str, Path],
) -> Dict[str, Any]:
    """Convert HuggingFace PEFT LoRA weights + adapter_config.json to MLX format.

    Mathematical mapping (verified against mlx_lm 0.32.2 LoRALinear):
      - PEFT ``lora_A.weight`` shape ``(r, in)``  -> MLX ``lora_a`` shape ``(in, r)``
      - PEFT ``lora_B.weight`` shape ``(out, r)`` -> MLX ``lora_b`` shape ``(r, out)``
      - PEFT ``scaling = alpha / r`` (or ``alpha / sqrt(r)`` if ``use_rslora``)
        -> MLX ``lora_parameters.scale``
    """
    peft_path = Path(peft_dir)
    out_path = Path(out_dir)
    out_path.mkdir(parents=True, exist_ok=True)

    with open(peft_path / "adapter_config.json", "r", encoding="utf-8") as f:
        peft_cfg = json.load(f)

    rank = int(peft_cfg["r"])
    alpha = float(peft_cfg["lora_alpha"])
    dropout = float(peft_cfg.get("lora_dropout", 0.0))
    use_rslora = bool(peft_cfg.get("use_rslora", False))
    scale = alpha / math.sqrt(rank) if use_rslora else alpha / float(rank)

    peft_weights = _load_peft_weights(peft_path)
    target_specs, num_layers = _resolve_target_model_specs(mlx_base_model)

    # Group PEFT tensors by module prefix before .lora_A / .lora_B
    grouped: Dict[str, Dict[str, np.ndarray]] = {}
    for k, v in peft_weights.items():
        if ".lora_A." in k:
            mod_prefix = k.split(".lora_A.", 1)[0]
            grouped.setdefault(mod_prefix, {})["A"] = _to_float64(v)
        elif ".lora_B." in k:
            mod_prefix = k.split(".lora_B.", 1)[0]
            grouped.setdefault(mod_prefix, {})["B"] = _to_float64(v)

    if not grouped:
        raise ValueError(f"No .lora_A. / .lora_B. tensors found in {peft_path}")

    mlx_tensors: Dict[str, mx.array] = {}
    subpath_keys: set[str] = set()
    matched_layers: List[str] = []

    for mod_prefix, ab in sorted(grouped.items()):
        if "A" not in ab or "B" not in ab:
            raise ValueError(f"Incomplete LoRA pair for {mod_prefix} in {peft_path}")

        canon = canonical_layer_suffix(mod_prefix)
        if canon not in target_specs:
            raise KeyError(
                f"PEFT module '{mod_prefix}' (canonical '{canon}') not found in target MLX model"
            )

        mlx_mod_name, (in_dims, out_dims) = target_specs[canon]
        a_peft = ab["A"]  # (r, in_dims)
        b_peft = ab["B"]  # (out_dims, r)

        if a_peft.shape != (rank, in_dims):
            raise ValueError(
                f"Shape mismatch on {mod_prefix}.lora_A: got {a_peft.shape}, "
                f"expected ({rank}, {in_dims})"
            )
        if b_peft.shape != (out_dims, rank):
            raise ValueError(
                f"Shape mismatch on {mod_prefix}.lora_B: got {b_peft.shape}, "
                f"expected ({out_dims}, {rank})"
            )

        # Transpose to MLX LoRALinear conventions: lora_a (in, r), lora_b (r, out)
        lora_a = mx.array(a_peft.T.astype(np.float32))
        lora_b = mx.array(b_peft.T.astype(np.float32))

        mlx_tensors[f"{mlx_mod_name}.lora_a"] = lora_a
        mlx_tensors[f"{mlx_mod_name}.lora_b"] = lora_b
        matched_layers.append(mlx_mod_name)

        # Extract relative subpath inside layers.<idx>.<subpath> for adapter_config keys
        m = re.match(r"^layers\.\d+\.(.+)$", canon)
        subpath_keys.add(m.group(1) if m else mlx_mod_name)

    adapter_cfg = {
        "fine_tune_type": "lora",
        "num_layers": int(num_layers),
        "lora_parameters": {
            "rank": rank,
            "scale": float(scale),
            "dropout": float(dropout),
            "keys": sorted(subpath_keys),
        },
        "source_peft_dir": str(peft_path),
    }

    mx.save_safetensors(str(out_path / "adapters.safetensors"), mlx_tensors)
    with open(out_path / "adapter_config.json", "w", encoding="utf-8") as f:
        json.dump(adapter_cfg, f, indent=2)

    return {
        "out_dir": str(out_path),
        "num_modules": len(matched_layers),
        "num_tensors": len(mlx_tensors),
        "num_layers": int(num_layers),
        "rank": rank,
        "scale": float(scale),
        "keys": sorted(subpath_keys),
    }


# ---------------------------------------------------------------------------
# MLX adapter I/O
# ---------------------------------------------------------------------------

def load_mlx_adapter(adapter_dir: Union[str, Path]) -> Tuple[Dict[str, Tuple[np.ndarray, np.ndarray]], Dict[str, Any]]:
    """Load an MLX LoRA adapter directory into float64 (A, B) pairs + config."""
    apath = Path(adapter_dir)
    with open(apath / "adapter_config.json", "r", encoding="utf-8") as f:
        cfg = json.load(f)

    raw = mx.load(str(apath / "adapters.safetensors"))
    pairs: Dict[str, Dict[str, np.ndarray]] = {}
    for k, v in raw.items():
        if k.endswith(".lora_a"):
            mod = k[: -len(".lora_a")]
            pairs.setdefault(mod, {})["a"] = _to_float64(v)
        elif k.endswith(".lora_b"):
            mod = k[: -len(".lora_b")]
            pairs.setdefault(mod, {})["b"] = _to_float64(v)

    layers: Dict[str, Tuple[np.ndarray, np.ndarray]] = {}
    for mod, ab in sorted(pairs.items()):
        if "a" not in ab or "b" not in ab:
            raise ValueError(f"Adapter {apath} missing lora_a or lora_b for {mod}")
        layers[mod] = (ab["a"], ab["b"])
    return layers, cfg


def _save_mlx_adapter(
    out_dir: Union[str, Path],
    layers: Mapping[str, Tuple[np.ndarray, np.ndarray]],
    rank: int,
    scale: float,
    num_layers: int,
    extra_meta: Optional[Dict[str, Any]] = None,
) -> Path:
    """Save float32 MLX LoRA adapter tensors and adapter_config.json."""
    out_path = Path(out_dir)
    out_path.mkdir(parents=True, exist_ok=True)

    tensors: Dict[str, mx.array] = {}
    subpath_keys: set[str] = set()
    for mod, (a, b) in sorted(layers.items()):
        tensors[f"{mod}.lora_a"] = mx.array(a.astype(np.float32))
        tensors[f"{mod}.lora_b"] = mx.array(b.astype(np.float32))
        canon = canonical_layer_suffix(mod)
        m = re.match(r"^layers\.\d+\.(.+)$", canon)
        subpath_keys.add(m.group(1) if m else mod)

    cfg: Dict[str, Any] = {
        "fine_tune_type": "lora",
        "num_layers": int(num_layers),
        "lora_parameters": {
            "rank": int(rank),
            "scale": float(scale),
            "dropout": 0.0,
            "keys": sorted(subpath_keys),
        },
    }
    if extra_meta:
        cfg["wsp_metadata"] = extra_meta

    mx.save_safetensors(str(out_path / "adapters.safetensors"), tensors)
    with open(out_path / "adapter_config.json", "w", encoding="utf-8") as f:
        json.dump(cfg, f, indent=2)
    return out_path


# ---------------------------------------------------------------------------
# QR-accelerated linear algebra for inspection & SVD composition
# ---------------------------------------------------------------------------

def _qr_svd_factor(a: np.ndarray, b: np.ndarray, scale: float) -> Tuple[np.ndarray, np.ndarray, np.ndarray]:
    """Compute thin SVD of ``scale * A @ B`` in O(r^2 (m+n) + r^3) via thin QR.

    A: (m, r), B: (r, n). Returns (U, S, Vt) where U is (m, k), S is (k,), Vt is (k, n).
    """
    qa, ra = np.linalg.qr(a, mode="reduced")
    qb, rb = np.linalg.qr(b.T, mode="reduced")
    core = scale * (ra @ rb.T)
    uc, s, vtc = np.linalg.svd(core, full_matrices=False)
    u = qa @ uc
    vt = vtc @ qb.T
    return u, s, vt


def _frobenius_sq(a: np.ndarray, b: np.ndarray, scale: float) -> float:
    """Exact ||scale * A @ B||_F^2 = scale^2 * tr((A^T A)(B B^T)) in O(r^2 (m+n))."""
    gram_a = a.T @ a  # (r, r)
    gram_b = b @ b.T  # (r, r)
    val = float(np.sum(gram_a * gram_b)) * (scale * scale)
    return max(val, 0.0)


def _frobenius_inner(
    a1: np.ndarray, b1: np.ndarray, s1: float,
    a2: np.ndarray, b2: np.ndarray, s2: float,
) -> float:
    """Exact <s1 A1 B1, s2 A2 B2>_F = s1 s2 tr((A1^T A2)(B2 B1^T)) in O(r1 r2 (m+n))."""
    cross_a = a1.T @ a2  # (r1, r2)
    cross_b = b2 @ b1.T  # (r2, r1)
    return float(s1 * s2 * np.sum(cross_a * cross_b.T))


def _effective_rank(singular_values: np.ndarray) -> Tuple[float, float, float]:
    """Return (roy_vetterli_erank, energy_erank, stable_rank) for singular values."""
    sv = singular_values[singular_values > 1e-12]
    if sv.size == 0:
        return 0.0, 0.0, 0.0
    p1 = sv / np.sum(sv)
    erank = float(np.exp(-np.sum(p1 * np.log(p1 + 1e-30))))
    e = sv * sv
    p2 = e / np.sum(e)
    energy_erank = float(np.exp(-np.sum(p2 * np.log(p2 + 1e-30))))
    stable_rank = float(np.sum(e) / (sv[0] * sv[0]))
    return erank, energy_erank, stable_rank


# ---------------------------------------------------------------------------
# Subcommand 1: inspect_adapters
# ---------------------------------------------------------------------------

def inspect_adapters(
    adapter_dirs: Sequence[Union[str, Path]],
    out_json: Optional[Union[str, Path]] = None,
    top_k: int = 8,
) -> Dict[str, Any]:
    """Inspect Frobenius norms, spectra, effective rank, and pairwise geometry."""
    loaded: List[Tuple[str, Dict[str, Tuple[np.ndarray, np.ndarray]], float, int]] = []
    for d in adapter_dirs:
        p = Path(d)
        layers, cfg = load_mlx_adapter(p)
        scale = float(cfg["lora_parameters"]["scale"])
        rank = int(cfg["lora_parameters"]["rank"])
        loaded.append((p.name, layers, scale, rank))

    per_adapter: Dict[str, Any] = {}
    layer_svds: Dict[str, Dict[str, Tuple[np.ndarray, np.ndarray, np.ndarray]]] = {}

    for name, layers, scale, rank in loaded:
        total_frob_sq = 0.0
        layer_metrics: Dict[str, Any] = {}
        eranks: List[float] = []
        energy_eranks: List[float] = []
        stable_ranks: List[float] = []
        all_sv: List[np.ndarray] = []
        layer_svds[name] = {}

        for mod, (a, b) in layers.items():
            fsq = _frobenius_sq(a, b, scale)
            total_frob_sq += fsq
            u, s, vt = _qr_svd_factor(a, b, scale)
            layer_svds[name][mod] = (u, s, vt)
            erank, e_erank, srank = _effective_rank(s)
            eranks.append(erank)
            energy_eranks.append(e_erank)
            stable_ranks.append(srank)
            all_sv.append(s)
            layer_metrics[mod] = {
                "frobenius_norm": math.sqrt(fsq),
                "effective_rank": erank,
                "energy_effective_rank": e_erank,
                "stable_rank": srank,
                "top_singular_values": [float(x) for x in s[: min(8, s.size)]],
            }

        concat_sv = np.concatenate(all_sv) if all_sv else np.zeros(0)
        global_erank, global_e_erank, global_srank = _effective_rank(concat_sv)
        per_adapter[name] = {
            "rank": rank,
            "scale": scale,
            "num_layers_adapted": len(layers),
            "total_frobenius_norm": math.sqrt(total_frob_sq),
            "mean_layer_effective_rank": float(np.mean(eranks)) if eranks else 0.0,
            "mean_layer_energy_effective_rank": float(np.mean(energy_eranks)) if energy_eranks else 0.0,
            "mean_layer_stable_rank": float(np.mean(stable_ranks)) if stable_ranks else 0.0,
            "global_effective_rank": global_erank,
            "global_energy_effective_rank": global_e_erank,
            "global_stable_rank": global_srank,
            "per_layer": layer_metrics,
        }

    # Pairwise Frobenius cosine similarity and top-k principal subspace overlap
    pairwise: Dict[str, Dict[str, Any]] = {}
    for i in range(len(loaded)):
        n1, l1, s1, _ = loaded[i]
        for j in range(i + 1, len(loaded)):
            n2, l2, s2, _ = loaded[j]
            common = sorted(set(l1.keys()) & set(l2.keys()))
            inner_sum = 0.0
            norm1_sq = 0.0
            norm2_sq = 0.0
            left_overlaps: List[float] = []
            right_overlaps: List[float] = []

            for mod in l1:
                norm1_sq += _frobenius_sq(l1[mod][0], l1[mod][1], s1)
            for mod in l2:
                norm2_sq += _frobenius_sq(l2[mod][0], l2[mod][1], s2)
            for mod in common:
                a1, b1 = l1[mod]
                a2, b2 = l2[mod]
                inner_sum += _frobenius_inner(a1, b1, s1, a2, b2, s2)
                u1, sv1, vt1 = layer_svds[n1][mod]
                u2, sv2, vt2 = layer_svds[n2][mod]
                k = min(top_k, int(np.sum(sv1 > 1e-12)), int(np.sum(sv2 > 1e-12)))
                if k > 0:
                    # Principal subspace overlap: (1/k) ||U1_k^T U2_k||_F^2 in [0, 1]
                    l_ov = float(np.sum((u1[:, :k].T @ u2[:, :k]) ** 2)) / k
                    r_ov = float(np.sum((vt1[:k, :] @ vt2[:k, :].T) ** 2)) / k
                    left_overlaps.append(l_ov)
                    right_overlaps.append(r_ov)

            denom = math.sqrt(max(norm1_sq, 0.0) * max(norm2_sq, 0.0))
            cosine = inner_sum / denom if denom > 1e-30 else 0.0
            key = f"{n1}__vs__{n2}"
            pairwise[key] = {
                "common_modules": len(common),
                "frobenius_cosine_similarity": float(cosine),
                "mean_top_k_left_subspace_overlap": float(np.mean(left_overlaps)) if left_overlaps else 0.0,
                "mean_top_k_right_subspace_overlap": float(np.mean(right_overlaps)) if right_overlaps else 0.0,
                "top_k": top_k,
            }

    report = {
        "adapters": per_adapter,
        "pairwise": pairwise,
    }
    if out_json is not None:
        out_p = Path(out_json)
        out_p.parent.mkdir(parents=True, exist_ok=True)
        with open(out_p, "w", encoding="utf-8") as f:
            json.dump(report, f, indent=2)
    return report


# ---------------------------------------------------------------------------
# Subcommand 2: compose_exact
# ---------------------------------------------------------------------------

def compose_exact(
    adapters_with_weights: Sequence[Tuple[Union[str, Path], float]],
    out_dir: Union[str, Path],
) -> Dict[str, Any]:
    """Exact rank-concatenation with zero cross-term interference.

    For adapters i with (A_i, B_i, s_i) and mixing weight w_i:
      A_cat = concat([w_i * s_i * A_i], axis=1)
      B_cat = concat([B_i], axis=0)
      scale = 1.0, rank = sum_i r_i
    """
    loaded = []
    all_mods: set[str] = set()
    max_num_layers = 1
    total_rank = 0

    for d, w in adapters_with_weights:
        layers, cfg = load_mlx_adapter(d)
        scale = float(cfg["lora_parameters"]["scale"])
        rank = int(cfg["lora_parameters"]["rank"])
        max_num_layers = max(max_num_layers, int(cfg.get("num_layers", 1)))
        total_rank += rank
        all_mods.update(layers.keys())
        loaded.append((str(d), float(w), scale, rank, layers))

    mod_dims: Dict[str, Tuple[int, int]] = {}
    for _, _, _, _, layers in loaded:
        for mod, (a, b) in layers.items():
            mod_dims[mod] = (a.shape[0], b.shape[1])

    composed: Dict[str, Tuple[np.ndarray, np.ndarray]] = {}
    for mod in sorted(all_mods):
        in_d, out_d = mod_dims[mod]
        a_parts: List[np.ndarray] = []
        b_parts: List[np.ndarray] = []
        for _, w, s, r, layers in loaded:
            if mod in layers:
                a_i, b_i = layers[mod]
                a_parts.append((w * s) * a_i)
                b_parts.append(b_i)
            else:
                a_parts.append(np.zeros((in_d, r), dtype=np.float64))
                b_parts.append(np.zeros((r, out_d), dtype=np.float64))
        composed[mod] = (np.concatenate(a_parts, axis=1), np.concatenate(b_parts, axis=0))

    meta = {
        "method": "compose_exact",
        "sources": [{"dir": d, "weight": w} for d, w, _, _, _ in loaded],
        "total_rank": total_rank,
    }
    _save_mlx_adapter(out_dir, composed, rank=total_rank, scale=1.0, num_layers=max_num_layers, extra_meta=meta)
    return {
        "out_dir": str(out_dir),
        "method": "compose_exact",
        "rank": total_rank,
        "scale": 1.0,
        "num_modules": len(composed),
    }


# ---------------------------------------------------------------------------
# Subcommand 3: compose_svd
# ---------------------------------------------------------------------------

def compose_svd(
    adapters_with_weights: Sequence[Tuple[Union[str, Path], float]],
    target_rank: int,
    out_dir: Union[str, Path],
) -> Dict[str, Any]:
    """Compose adapters via exact sum + Eckart-Young optimal rank-r SVD truncation."""
    loaded = []
    all_mods: set[str] = set()
    max_num_layers = 1

    for d, w in adapters_with_weights:
        layers, cfg = load_mlx_adapter(d)
        scale = float(cfg["lora_parameters"]["scale"])
        max_num_layers = max(max_num_layers, int(cfg.get("num_layers", 1)))
        all_mods.update(layers.keys())
        loaded.append((str(d), float(w), scale, layers))

    composed: Dict[str, Tuple[np.ndarray, np.ndarray]] = {}
    total_norm_sq = 0.0
    total_err_sq = 0.0
    per_layer_errors: Dict[str, float] = {}

    for mod in sorted(all_mods):
        a_parts: List[np.ndarray] = []
        b_parts: List[np.ndarray] = []
        in_d = 0
        out_d = 0
        for _, w, s, layers in loaded:
            if mod in layers:
                a_i, b_i = layers[mod]
                in_d, out_d = a_i.shape[0], b_i.shape[1]
                a_parts.append((w * s) * a_i)
                b_parts.append(b_i)

        a_cat = np.concatenate(a_parts, axis=1)
        b_cat = np.concatenate(b_parts, axis=0)

        # QR-accelerated exact SVD of A_cat @ B_cat in float64
        u, s, vt = _qr_svd_factor(a_cat, b_cat, scale=1.0)
        k = min(target_rank, s.size)
        layer_norm_sq = float(np.sum(s * s))
        layer_err_sq = float(np.sum(s[k:] * s[k:])) if k < s.size else 0.0
        total_norm_sq += layer_norm_sq
        total_err_sq += layer_err_sq
        per_layer_errors[mod] = (
            math.sqrt(layer_err_sq / layer_norm_sq) if layer_norm_sq > 1e-30 else 0.0
        )

        sqrt_s = np.sqrt(s[:k])
        a_r = u[:, :k] * sqrt_s[None, :]
        b_r = sqrt_s[:, None] * vt[:k, :]

        if k < target_rank:
            pad = target_rank - k
            a_r = np.concatenate([a_r, np.zeros((in_d, pad), dtype=np.float64)], axis=1)
            b_r = np.concatenate([b_r, np.zeros((pad, out_d), dtype=np.float64)], axis=0)

        composed[mod] = (a_r, b_r)

    rel_error = math.sqrt(total_err_sq / total_norm_sq) if total_norm_sq > 1e-30 else 0.0
    energy_retained = 1.0 - (total_err_sq / total_norm_sq if total_norm_sq > 1e-30 else 0.0)

    meta = {
        "method": "compose_svd",
        "sources": [{"dir": d, "weight": w} for d, w, _, _ in loaded],
        "target_rank": int(target_rank),
        "eckart_young_relative_frobenius_error": rel_error,
        "energy_retained": energy_retained,
    }
    _save_mlx_adapter(out_dir, composed, rank=target_rank, scale=1.0, num_layers=max_num_layers, extra_meta=meta)
    return {
        "out_dir": str(out_dir),
        "method": "compose_svd",
        "target_rank": int(target_rank),
        "scale": 1.0,
        "num_modules": len(composed),
        "eckart_young_relative_frobenius_error": rel_error,
        "energy_retained": energy_retained,
        "max_layer_relative_error": max(per_layer_errors.values()) if per_layer_errors else 0.0,
    }


# ---------------------------------------------------------------------------
# Subcommand 4: compose_ties
# ---------------------------------------------------------------------------

def _trim_by_density(mat: np.ndarray, density: float) -> np.ndarray:
    """Keep the top ``density`` fraction of entries by magnitude; zero the rest."""
    if density >= 1.0:
        return mat.copy()
    if density <= 0.0:
        return np.zeros_like(mat)
    flat_abs = np.abs(mat).ravel()
    k = max(1, int(math.ceil(density * flat_abs.size)))
    if k >= flat_abs.size:
        return mat.copy()
    thresh = np.partition(flat_abs, flat_abs.size - k)[flat_abs.size - k]
    mask = np.abs(mat) >= thresh
    return np.where(mask, mat, 0.0)


def compose_ties(
    adapters_with_weights: Sequence[Tuple[Union[str, Path], float]],
    density: float,
    target_rank: int,
    out_dir: Union[str, Path],
) -> Dict[str, Any]:
    """TIES-Merging: trim bottom (1-density), weighted sign election, disjoint merge, SVD."""
    if not (0.0 < density <= 1.0):
        raise ValueError(f"density must be in (0, 1], got {density}")

    loaded = []
    all_mods: set[str] = set()
    max_num_layers = 1

    for d, w in adapters_with_weights:
        layers, cfg = load_mlx_adapter(d)
        scale = float(cfg["lora_parameters"]["scale"])
        max_num_layers = max(max_num_layers, int(cfg.get("num_layers", 1)))
        all_mods.update(layers.keys())
        loaded.append((str(d), float(w), scale, layers))

    composed: Dict[str, Tuple[np.ndarray, np.ndarray]] = {}
    total_ties_norm_sq = 0.0
    total_svd_err_sq = 0.0

    for mod in sorted(all_mods):
        trimmed_weighted: List[Tuple[float, np.ndarray]] = []
        in_d = 0
        out_d = 0
        for _, w, s, layers in loaded:
            if mod not in layers:
                continue
            a_i, b_i = layers[mod]
            in_d, out_d = a_i.shape[0], b_i.shape[1]
            delta_i = s * (a_i @ b_i)
            trimmed = _trim_by_density(delta_i, density)
            trimmed_weighted.append((w, trimmed))

        if not trimmed_weighted:
            continue

        # 1. Elect majority sign weighted by w_i
        signed_sum = np.zeros((in_d, out_d), dtype=np.float64)
        for w, t in trimmed_weighted:
            signed_sum += w * t
        elected_sign = np.sign(signed_sum)

        # 2. Disjoint merge across sign-agreeing non-zero entries
        num = np.zeros((in_d, out_d), dtype=np.float64)
        den = np.zeros((in_d, out_d), dtype=np.float64)
        for w, t in trimmed_weighted:
            wt = w * t
            agree = (np.sign(wt) == elected_sign) & (wt != 0.0)
            num += np.where(agree, wt, 0.0)
            den += np.where(agree, abs(w), 0.0)

        merged = np.where(den > 0.0, num / np.maximum(den, 1e-30), 0.0)

        # 3. SVD-project back to target_rank
        u, s, vt = np.linalg.svd(merged, full_matrices=False)
        k = min(target_rank, s.size)
        total_ties_norm_sq += float(np.sum(s * s))
        if k < s.size:
            total_svd_err_sq += float(np.sum(s[k:] * s[k:]))

        sqrt_s = np.sqrt(s[:k])
        a_r = u[:, :k] * sqrt_s[None, :]
        b_r = sqrt_s[:, None] * vt[:k, :]
        if k < target_rank:
            pad = target_rank - k
            a_r = np.concatenate([a_r, np.zeros((in_d, pad), dtype=np.float64)], axis=1)
            b_r = np.concatenate([b_r, np.zeros((pad, out_d), dtype=np.float64)], axis=0)

        composed[mod] = (a_r, b_r)

    rel_err = math.sqrt(total_svd_err_sq / total_ties_norm_sq) if total_ties_norm_sq > 1e-30 else 0.0
    meta = {
        "method": "compose_ties",
        "density": float(density),
        "target_rank": int(target_rank),
        "sources": [{"dir": d, "weight": w} for d, w, _, _ in loaded],
        "svd_projection_relative_error": rel_err,
    }
    _save_mlx_adapter(out_dir, composed, rank=target_rank, scale=1.0, num_layers=max_num_layers, extra_meta=meta)
    return {
        "out_dir": str(out_dir),
        "method": "compose_ties",
        "density": float(density),
        "target_rank": int(target_rank),
        "scale": 1.0,
        "num_modules": len(composed),
        "svd_projection_relative_error": rel_err,
    }


# ---------------------------------------------------------------------------
# Subcommand 5: compose_ortho (Gram-Schmidt Orthogonal Subspace Projection)
# ---------------------------------------------------------------------------

def _mean_pairwise_abs_cosine(mats: Sequence[np.ndarray]) -> float:
    """Return mean |<M_i, M_j>_F| / (||M_i||_F ||M_j||_F) over all pairs i < j."""
    if len(mats) < 2:
        return 0.0
    vals: List[float] = []
    norms = [float(np.linalg.norm(m, ord="fro")) for m in mats]
    for i in range(len(mats)):
        for j in range(i + 1, len(mats)):
            denom = norms[i] * norms[j]
            if denom > 1e-30:
                vals.append(abs(float(np.sum(mats[i] * mats[j]))) / denom)
    return float(sum(vals) / len(vals)) if vals else 0.0


def compose_ortho(
    adapters_with_weights: Sequence[Tuple[Union[str, Path], float]],
    target_rank: int,
    out_dir: Union[str, Path],
) -> Dict[str, Any]:
    """Gram-Schmidt orthogonal subspace projection + rank-r SVD truncation in float64.

    For each module matrix:
      Delta_k_perp = Delta_k - sum_{j < k} (<Delta_k, Delta_j_perp>_F / ||Delta_j_perp||_F^2) * Delta_j_perp
    then sum_k Delta_k_perp and truncate via thin SVD to ``target_rank``.
    """
    loaded = []
    all_mods: set[str] = set()
    max_num_layers = 1

    for d, w in adapters_with_weights:
        layers, cfg = load_mlx_adapter(d)
        scale = float(cfg["lora_parameters"]["scale"])
        max_num_layers = max(max_num_layers, int(cfg.get("num_layers", 1)))
        all_mods.update(layers.keys())
        loaded.append((str(d), float(w), scale, layers))

    composed: Dict[str, Tuple[np.ndarray, np.ndarray]] = {}
    total_ortho_norm_sq = 0.0
    total_svd_err_sq = 0.0
    pre_cosines: List[float] = []
    post_cosines: List[float] = []

    for mod in sorted(all_mods):
        raw_deltas: List[np.ndarray] = []
        in_d = 0
        out_d = 0
        for _, w, s, layers in loaded:
            if mod not in layers:
                continue
            a_i, b_i = layers[mod]
            in_d, out_d = a_i.shape[0], b_i.shape[1]
            raw_deltas.append((w * s) * (a_i @ b_i))

        if not raw_deltas:
            continue

        pre_cos = _mean_pairwise_abs_cosine(raw_deltas)
        if len(raw_deltas) >= 2:
            pre_cosines.append(pre_cos)

        ortho_deltas: List[np.ndarray] = []
        merged = np.zeros((in_d, out_d), dtype=np.float64)
        for delta_k in raw_deltas:
            d_perp = delta_k.copy()
            for prev in ortho_deltas:
                denom = float(np.sum(prev * prev))
                if denom > 1e-30:
                    coeff = float(np.sum(d_perp * prev)) / denom
                    d_perp = d_perp - coeff * prev
            ortho_deltas.append(d_perp)
            merged += d_perp

        if len(ortho_deltas) >= 2:
            post_cosines.append(_mean_pairwise_abs_cosine(ortho_deltas))

        u, s, vt = np.linalg.svd(merged, full_matrices=False)
        k = min(target_rank, s.size)
        layer_norm_sq = float(np.sum(s * s))
        layer_err_sq = float(np.sum(s[k:] * s[k:])) if k < s.size else 0.0
        total_ortho_norm_sq += layer_norm_sq
        total_svd_err_sq += layer_err_sq

        sqrt_s = np.sqrt(s[:k])
        a_r = u[:, :k] * sqrt_s[None, :]
        b_r = sqrt_s[:, None] * vt[:k, :]
        if k < target_rank:
            pad = target_rank - k
            a_r = np.concatenate([a_r, np.zeros((in_d, pad), dtype=np.float64)], axis=1)
            b_r = np.concatenate([b_r, np.zeros((pad, out_d), dtype=np.float64)], axis=0)

        composed[mod] = (a_r, b_r)

    rel_err = math.sqrt(total_svd_err_sq / total_ortho_norm_sq) if total_ortho_norm_sq > 1e-30 else 0.0
    energy_retained = 1.0 - (total_svd_err_sq / total_ortho_norm_sq if total_ortho_norm_sq > 1e-30 else 0.0)
    pre_mean_cos = float(sum(pre_cosines) / len(pre_cosines)) if pre_cosines else 0.0
    post_mean_cos = float(sum(post_cosines) / len(post_cosines)) if post_cosines else 0.0

    meta = {
        "method": "compose_ortho",
        "target_rank": int(target_rank),
        "sources": [{"dir": d, "weight": w} for d, w, _, _ in loaded],
        "pre_mean_abs_cosine": pre_mean_cos,
        "post_mean_abs_cosine": post_mean_cos,
        "energy_retained": energy_retained,
        "svd_projection_relative_error": rel_err,
    }
    _save_mlx_adapter(out_dir, composed, rank=target_rank, scale=1.0, num_layers=max_num_layers, extra_meta=meta)
    return {
        "out_dir": str(out_dir),
        "method": "compose_ortho",
        "target_rank": int(target_rank),
        "scale": 1.0,
        "num_modules": len(composed),
        "pre_mean_abs_cosine": pre_mean_cos,
        "post_mean_abs_cosine": post_mean_cos,
        "energy_retained": energy_retained,
        "svd_projection_relative_error": rel_err,
    }


# ---------------------------------------------------------------------------
# TaskRouter (< 2 ms deterministic prompt + --kind / @node router)
# ---------------------------------------------------------------------------

class TaskRouter:
    """Sub-2ms deterministic prompt + --kind / @node router across (sound, visual, 3d, graph)."""

    DOMAINS = ("sound", "visual", "3d", "graph")

    _KIND_MAP: Dict[str, Tuple[float, float, float, float]] = {
        "sound": (1.0, 0.0, 0.0, 0.0),
        "audio": (1.0, 0.0, 0.0, 0.0),
        "synth": (1.0, 0.0, 0.0, 0.0),
        "field-synth": (1.0, 0.0, 0.0, 0.0),
        "effect": (1.0, 0.0, 0.0, 0.0),
        "field-effect": (1.0, 0.0, 0.0, 0.0),
        "dsp": (1.0, 0.0, 0.0, 0.0),
        "visual": (0.0, 1.0, 0.0, 0.0),
        "pixel": (0.0, 1.0, 0.0, 0.0),
        "field-pixel": (0.0, 1.0, 0.0, 0.0),
        "shader": (0.0, 1.0, 0.0, 0.0),
        "2d": (0.0, 1.0, 0.0, 0.0),
        "3d": (0.0, 0.0, 1.0, 0.0),
        "sketch3d": (0.0, 0.0, 1.0, 0.0),
        "field-primitive": (0.0, 0.0, 1.0, 0.0),
        "field-modifier": (0.0, 0.0, 1.0, 0.0),
        "primitive": (0.0, 0.0, 1.0, 0.0),
        "modifier": (0.0, 0.0, 1.0, 0.0),
        "graph": (0.0, 0.0, 0.0, 1.0),
        "patch": (0.0, 0.0, 0.0, 1.0),
        "routing": (0.0, 0.0, 0.0, 1.0),
        "notes": (0.8, 0.0, 0.0, 0.2),
        "field-notes": (0.8, 0.0, 0.0, 0.2),
    }

    _AT_NODE_PATTERNS: List[Tuple[re.Pattern[str], str]] = [
        (re.compile(r"@(?:field-)?(?:synth|effect|audio|dsp|sound)\b", re.I), "sound"),
        (re.compile(r"@(?:field-)?(?:pixel|visual|shader|image)\b", re.I), "visual"),
        (re.compile(r"@(?:field-)?(?:3d|sketch3d|primitive|modifier|mesh)\b", re.I), "3d"),
        (re.compile(r"@(?:field-)?(?:graph|patch|node|route|mixer)\b", re.I), "graph"),
    ]

    _KEYWORD_PATTERNS: Dict[str, re.Pattern[str]] = {
        "sound": re.compile(
            r"\b(?:osc|oscillator|sine|saw|triangle|square|fm|pm|phase|freq|frequency|"
            r"hz|khz|midi|pitch|note|voice|poly|adsr|envelope|lfo|filter|lowpass|"
            r"highpass|bandpass|biquad|svf|resonance|cutoff|reverb|delay|chorus|"
            r"flanger|phaser|saturat\w*|waveshap\w*|distortion|compressor|limiter|"
            r"gain|db|dbfs|sample|audio|dsp|synth|aliasing|oversampl\w*|stereo|pan)\b",
            re.I,
        ),
        "visual": re.compile(
            r"\b(?:pixel|shader|uv|frag\w*|color|rgb|rgba|hsv|hsl|luma|chroma|"
            r"gradient|vignette|bloom|blur|glow|sdf|circle|rect|polygon|palette|"
            r"noise|fbm|voronoi|worley|fractal|plasma|mandelbrot|julia|kaleidoscope|"
            r"mosaic|posterize|scanline|crt|dither|alpha|blend|composite|canvas|"
            r"screen|aspect|resolution|texture|2d)\b",
            re.I,
        ),
        "3d": re.compile(
            r"\b(?:3d|sketch3d|mesh|vertex|vertices|normal|ray|raymarch\w*|sdf3d|"
            r"sphere|box|torus|capsule|cylinder|cone|pyramid|extrude|lathe|twist|"
            r"bend|taper|boolean|csg|smooth_union|camera|fov|light|specular|"
            r"diffuse|pbr|roughness|metallic|fresnel|ao|ambient_occlusion|shadow|"
            r"quaternion|matrix|transform|rotate|translate|scale3d|voxel|primitive|modifier)\b",
            re.I,
        ),
        "graph": re.compile(
            r"\b(?:graph|patch|node|nodes|edge|edges|connect\w*|wire|wiring|port|"
            r"inlet|outlet|bus|mixer|routing|modulat\w*|macro|knob|knobs|param|"
            r"parameter|rack|chain|pipeline|feedback_bus|multinode|orchestrat\w*|"
            r"infinite_process|synthesize_field|render_sketch3d)\b",
            re.I,
        ),
    }

    def route(
        self,
        prompt: str,
        kind: Optional[str] = None,
        temperature: float = 0.65,
    ) -> Dict[str, float]:
        """Return normalized mixing weights {sound, visual, 3d, graph} summing to 1.0."""
        scores = {"sound": 0.0, "visual": 0.0, "3d": 0.0, "graph": 0.0}

        if kind:
            k_norm = kind.strip().lower()
            if k_norm in self._KIND_MAP:
                w = self._KIND_MAP[k_norm]
                for dom, val in zip(self.DOMAINS, w):
                    scores[dom] += 4.0 * val

        for pat, dom in self._AT_NODE_PATTERNS:
            hits = len(pat.findall(prompt))
            if hits:
                scores[dom] += 3.0 * hits

        for dom, pat in self._KEYWORD_PATTERNS.items():
            hits = len(pat.findall(prompt))
            if hits:
                scores[dom] += float(hits)

        if max(scores.values()) <= 0.0:
            return {"sound": 0.25, "visual": 0.25, "3d": 0.25, "graph": 0.25}

        # Softmax with crisp temperature when a single domain dominates, smooth on multi-domain
        max_s = max(scores.values())
        exps = {
            dom: math.exp((val - max_s) / max(temperature, 1e-4))
            if val > 0.0
            else 0.0
            for dom, val in scores.items()
        }
        denom = sum(exps.values())
        return {dom: exps[dom] / denom for dom in self.DOMAINS}


# ---------------------------------------------------------------------------
# CLI
# ---------------------------------------------------------------------------

def _parse_weighted_adapter(spec: str) -> Tuple[str, float]:
    """Parse ``path[:weight]`` CLI specification."""
    if ":" in spec:
        path_part, weight_part = spec.rsplit(":", 1)
        try:
            return path_part, float(weight_part)
        except ValueError:
            pass
    return spec, 1.0


def build_parser() -> argparse.ArgumentParser:
    p = argparse.ArgumentParser(description="Weight-Space Programming (WSP) CLI for Field Coder")
    sub = p.add_subparsers(dest="command", required=True)

    p_conv = sub.add_parser("convert-peft", help="Convert HF PEFT LoRA adapter to MLX format")
    p_conv.add_argument("--peft-dir", required=True, help="Input PEFT adapter directory")
    p_conv.add_argument("--base-model", required=True, help="Target MLX base model path or HF ID")
    p_conv.add_argument("--out-dir", required=True, help="Output MLX adapter directory")

    p_insp = sub.add_parser("inspect", help="Inspect Frobenius norms, spectra, and pairwise geometry")
    p_insp.add_argument("adapters", nargs="+", help="MLX adapter directories")
    p_insp.add_argument("--out-json", default=None, help="Optional output JSON report path")
    p_insp.add_argument("--top-k", type=int, default=8, help="Top-k principal subspace overlap")

    p_ex = sub.add_parser("compose-exact", help="Exact rank-concatenation LoRA composition")
    p_ex.add_argument("--out-dir", required=True, help="Output MLX adapter directory")
    p_ex.add_argument("adapters", nargs="+", help="Adapter specs as path[:weight]")

    p_svd = sub.add_parser("compose-svd", help="Eckart-Young SVD rank-compressed LoRA composition")
    p_svd.add_argument("--target-rank", type=int, required=True, help="Target LoRA rank")
    p_svd.add_argument("--out-dir", required=True, help="Output MLX adapter directory")
    p_svd.add_argument("adapters", nargs="+", help="Adapter specs as path[:weight]")

    p_ties = sub.add_parser("compose-ties", help="TIES-Merging LoRA composition")
    p_ties.add_argument("--density", type=float, default=0.2, help="Top-magnitude retention density in (0, 1]")
    p_ties.add_argument("--target-rank", type=int, required=True, help="Target LoRA rank")
    p_ties.add_argument("--out-dir", required=True, help="Output MLX adapter directory")
    p_ties.add_argument("adapters", nargs="+", help="Adapter specs as path[:weight]")

    p_orth = sub.add_parser("compose-ortho", help="Gram-Schmidt orthogonal subspace LoRA composition")
    p_orth.add_argument("--target-rank", type=int, required=True, help="Target LoRA rank")
    p_orth.add_argument("--out-dir", required=True, help="Output MLX adapter directory")
    p_orth.add_argument("adapters", nargs="+", help="Adapter specs as path[:weight]")

    p_rt = sub.add_parser("route", help="Route prompt + optional --kind to normalized domain weights")
    p_rt.add_argument("--prompt", required=True, help="User prompt")
    p_rt.add_argument("--kind", default=None, help="Optional explicit node/domain kind")
    return p


def main(argv: Optional[Sequence[str]] = None) -> int:
    args = build_parser().parse_args(argv)
    if args.command == "convert-peft":
        res = convert_peft_to_mlx(args.peft_dir, args.base_model, args.out_dir)
    elif args.command == "inspect":
        res = inspect_adapters(args.adapters, out_json=args.out_json, top_k=args.top_k)
    elif args.command == "compose-exact":
        specs = [_parse_weighted_adapter(s) for s in args.adapters]
        res = compose_exact(specs, args.out_dir)
    elif args.command == "compose-svd":
        specs = [_parse_weighted_adapter(s) for s in args.adapters]
        res = compose_svd(specs, target_rank=args.target_rank, out_dir=args.out_dir)
    elif args.command == "compose-ties":
        specs = [_parse_weighted_adapter(s) for s in args.adapters]
        res = compose_ties(
            specs, density=args.density, target_rank=args.target_rank, out_dir=args.out_dir
        )
    elif args.command == "compose-ortho":
        specs = [_parse_weighted_adapter(s) for s in args.adapters]
        res = compose_ortho(specs, target_rank=args.target_rank, out_dir=args.out_dir)
    elif args.command == "route":
        t0 = time.perf_counter()
        weights = TaskRouter().route(args.prompt, kind=args.kind)
        elapsed_ms = (time.perf_counter() - t0) * 1000.0
        res = {"weights": weights, "latency_ms": elapsed_ms}
    else:
        raise ValueError(f"Unknown command: {args.command}")

    print(json.dumps(res, indent=2))
    return 0


if __name__ == "__main__":
    sys.exit(main())
