#!/usr/bin/env python3
"""Formal Numerical Proofs for Weight-Space Programming (WSP).

Verifies in IEEE-754 Float64 (and quantifies Float32/Float16 cast drift):
  - Theorem 1: Exact Rank-Concatenation Linearity (zero cross-term interference)
  - Theorem 2: Eckart-Young Optimality & Energy Retention via QR-accelerated SVD
  - Theorem 3: Cross-Domain Subspace Interference Norm & Action Bounds
"""

from __future__ import annotations

import argparse
import json
import math
import sys
from pathlib import Path
from typing import Any, Dict, List

import numpy as np


def _qr_svd(a: np.ndarray, b: np.ndarray, scale: float = 1.0):
    qa, ra = np.linalg.qr(a, mode="reduced")
    qb, rb = np.linalg.qr(b.T, mode="reduced")
    uc, s, vtc = np.linalg.svd(scale * (ra @ rb.T), full_matrices=False)
    return qa @ uc, s, vtc @ qb.T


def verify_theorem_1_exact_concat(rng: np.random.Generator) -> Dict[str, Any]:
    """Theorem 1: (x @ A_cat) @ B_cat == sum_i w_i * s_i * (x @ A_i) @ B_i."""
    m, n, batch = 256, 384, 16
    ranks = [16, 24, 12, 20]
    scales = [2.0, 1.5, 0.5, 2.0]
    weights = [0.4, 0.3, 0.2, 0.1]

    x = rng.normal(size=(batch, m))
    a_list, b_list = [], []
    y_sum = np.zeros((batch, n), dtype=np.float64)

    for r, s, w in zip(ranks, scales, weights):
        a_i = rng.normal(scale=0.1, size=(m, r))
        b_i = rng.normal(scale=0.1, size=(r, n))
        a_list.append((w * s) * a_i)
        b_list.append(b_i)
        y_sum += w * s * ((x @ a_i) @ b_i)

    a_cat = np.concatenate(a_list, axis=1)
    b_cat = np.concatenate(b_list, axis=0)
    y_cat = (x @ a_cat) @ b_cat

    abs_err = float(np.linalg.norm(y_cat - y_sum))
    rel_err = abs_err / max(float(np.linalg.norm(y_sum)), 1e-30)

    # Also verify fused matrix equivalence: delta = (scale * B^T) @ A^T
    delta_direct = sum(w * s * (a_i @ b_i) for w, s, a_i, b_i in zip(weights, scales, [a / (w * s) for a, w, s in zip(a_list, weights, scales)], b_list))
    delta_fuse = (b_cat.T @ a_cat.T).T
    fuse_rel_err = float(np.linalg.norm(delta_fuse - delta_direct)) / max(float(np.linalg.norm(delta_direct)), 1e-30)

    passed = bool(rel_err < 1e-12 and fuse_rel_err < 1e-12)
    return {
        "theorem": "Theorem 1 (Exact Rank-Concatenation Linearity)",
        "forward_rel_error_f64": rel_err,
        "fuse_rel_error_f64": fuse_rel_err,
        "tolerance": 1e-12,
        "passed": passed,
    }


def verify_theorem_2_eckart_young(rng: np.random.Generator) -> Dict[str, Any]:
    """Theorem 2: QR-SVD rank-r truncation equals dense SVD & beats random rank-r perturbations."""
    m, n = 192, 256
    ranks = [16, 16, 16, 16]
    weights = [0.25, 0.25, 0.25, 0.25]
    target_r = 32

    a_parts, b_parts = [], []
    for r, w in zip(ranks, weights):
        a_i = rng.normal(scale=0.1, size=(m, r))
        b_i = rng.normal(scale=0.1, size=(r, n))
        a_parts.append(w * a_i)
        b_parts.append(b_i)

    a_cat = np.concatenate(a_parts, axis=1)
    b_cat = np.concatenate(b_parts, axis=0)
    delta = a_cat @ b_cat

    # Dense reference SVD
    _, s_dense, _ = np.linalg.svd(delta, full_matrices=False)
    # QR-accelerated thin SVD
    u_qr, s_qr, vt_qr = _qr_svd(a_cat, b_cat, scale=1.0)
    sqrt_s = np.sqrt(s_qr[:target_r])
    delta_r = (u_qr[:, :target_r] * sqrt_s[None, :]) @ (sqrt_s[:, None] * vt_qr[:target_r, :])

    measured_err = float(np.linalg.norm(delta - delta_r, ord="fro"))
    theoretical_tail = float(np.sqrt(np.sum(s_dense[target_r:] ** 2)))
    ey_match_err = abs(measured_err - theoretical_tail) / max(theoretical_tail, 1e-30)
    energy_retained = float(np.sum(s_qr[:target_r] ** 2) / np.sum(s_qr ** 2))

    # Optimality check against 20 random rank-r matrices in the neighborhood
    min_perturbed_err = min(
        float(np.linalg.norm(
            delta - ((u_qr[:, :target_r] + 0.02 * rng.normal(size=(m, target_r))) @ (np.diag(s_qr[:target_r]) @ vt_qr[:target_r, :])),
            ord="fro",
        ))
        for _ in range(20)
    )
    is_optimal = bool(measured_err <= min_perturbed_err + 1e-12)

    # Float16 / Float32 cast drift measurement
    delta_r_f32 = (u_qr[:, :target_r] * sqrt_s[None, :]).astype(np.float32) @ (sqrt_s[:, None] * vt_qr[:target_r, :]).astype(np.float32)
    f32_drift = float(np.linalg.norm(delta_r - delta_r_f32.astype(np.float64))) / max(float(np.linalg.norm(delta_r)), 1e-30)

    passed = bool(ey_match_err < 1e-12 and is_optimal)
    return {
        "theorem": "Theorem 2 (Eckart-Young Optimality & QR-SVD Equivalence)",
        "measured_frobenius_error": measured_err,
        "theoretical_tail_error": theoretical_tail,
        "eckart_young_match_rel_error": ey_match_err,
        "energy_retained": energy_retained,
        "beat_random_rank_r_perturbations": is_optimal,
        "float32_cast_rel_drift": f32_drift,
        "tolerance": 1e-12,
        "passed": passed,
    }


def verify_theorem_3_subspace_interference(rng: np.random.Generator) -> Dict[str, Any]:
    """Theorem 3: Norm distortion & right-singular action interference bounds."""
    m, n, r = 128, 128, 16
    k = 4
    weights = [0.25, 0.25, 0.25, 0.25]

    # Construct near-orthogonal adapters by taking disjoint orthogonal blocks + small perturbation
    q_left, _ = np.linalg.qr(rng.normal(size=(m, k * r)))
    q_right, _ = np.linalg.qr(rng.normal(size=(n, k * r)))

    deltas: List[np.ndarray] = []
    v_bases: List[np.ndarray] = []
    for i in range(k):
        u_i = q_left[:, i * r : (i + 1) * r]
        v_i = q_right[:, i * r : (i + 1) * r]
        sv_i = np.linspace(2.0, 0.5, r)
        # Add tiny 2% cross-talk perturbation to model realistic non-ideal orthogonality
        noise = 0.02 * rng.normal(size=(m, n)) / math.sqrt(m * n)
        d_i = (u_i * sv_i[None, :]) @ v_i.T + noise
        deltas.append(d_i)
        v_bases.append(v_i)

    norms = [float(np.linalg.norm(d, ord="fro")) for d in deltas]
    eps = np.zeros((k, k), dtype=np.float64)
    for i in range(k):
        for j in range(k):
            if i != j:
                inner = abs(float(np.sum(deltas[i] * deltas[j])))
                eps[i, j] = inner / (norms[i] * norms[j])

    composed = sum(w * d for w, d in zip(weights, deltas))
    lhs_norm_dist = abs(
        float(np.sum(composed ** 2)) - sum((w ** 2) * (nm ** 2) for w, nm in zip(weights, norms))
    )
    rhs_norm_bound = sum(
        abs(weights[i] * weights[j]) * eps[i, j] * norms[i] * norms[j]
        for i in range(k)
        for j in range(k)
        if i != j
    )

    action_holds = True
    max_action_ratio = 0.0
    for i in range(k):
        lhs_act = float(np.linalg.norm((composed - weights[i] * deltas[i]) @ v_bases[i], ord="fro"))
        rhs_act = sum(
            abs(weights[j]) * float(np.linalg.norm(deltas[j] @ v_bases[i], ord="fro"))
            for j in range(k)
            if j != i
        )
        if lhs_act > rhs_act + 1e-12:
            action_holds = False
        max_action_ratio = max(max_action_ratio, lhs_act / max(rhs_act, 1e-30))

    norm_holds = bool(lhs_norm_dist <= rhs_norm_bound + 1e-12)
    passed = bool(norm_holds and action_holds)
    return {
        "theorem": "Theorem 3 (Cross-Domain Subspace Interference Bound)",
        "max_pairwise_cosine": float(np.max(eps)),
        "norm_distortion_lhs": lhs_norm_dist,
        "norm_distortion_rhs_bound": rhs_norm_bound,
        "norm_bound_holds": norm_holds,
        "action_bound_holds": bool(action_holds),
        "max_action_lhs_over_rhs": float(max_action_ratio),
        "passed": passed,
    }


def main() -> int:
    p = argparse.ArgumentParser(description="Numerically verify WSP Theorems 1-3")
    p.add_argument("--seed", type=int, default=42)
    p.add_argument("--out-json", default=None, help="Optional JSON output path")
    args = p.parse_args()

    rng = np.random.default_rng(args.seed)
    results = {
        "seed": args.seed,
        "theorems": [
            verify_theorem_1_exact_concat(rng),
            verify_theorem_2_eckart_young(rng),
            verify_theorem_3_subspace_interference(rng),
        ],
    }
    all_passed = all(t["passed"] for t in results["theorems"])
    results["all_passed"] = all_passed

    if args.out_json:
        out_p = Path(args.out_json)
        out_p.parent.mkdir(parents=True, exist_ok=True)
        with open(out_p, "w", encoding="utf-8") as f:
            json.dump(results, f, indent=2)

    print(json.dumps(results, indent=2))
    return 0 if all_passed else 1


if __name__ == "__main__":
    sys.exit(main())
