# Field Coder Auto-Generated Tables

### Table 0: WSP Mathematical Proof Verification (`Float64`)

| Theorem | Key Metric | Value | Passed |
|---|---|---|---|
| Theorem 1 (Exact Rank-Concatenation Linearity) | Forward & Fuse Rel Error | `9.01e-16 / 3.95e-16` | True |
| Theorem 2 (Eckart-Young Optimality & QR-SVD Equivalence) | Eckart-Young Match / Energy | `2.26e-16 / 0.8065` | True |
| Theorem 3 (Cross-Domain Subspace Interference Bound) | Max Cosine / Norm Bound | `0.0000 / True` | True |

### Table 1: Modular Adapter Geometry & Cross-Domain Cosine Similarity

| Adapter | Rank | Scale | Frobenius Norm | Mean Layer Erank |
|---|---|---|---|---|
| `sound` | 32 | 2.00 | 7.3659 | 26.94 |
| `visual` | 32 | 2.00 | 5.2558 | 27.31 |
| `3d` | 32 | 2.00 | 7.3563 | 27.07 |
| `graph` | 32 | 2.00 | 6.4815 | 27.02 |

| Adapter Pair | Frobenius Cosine | Top-k Left Overlap | Top-k Right Overlap |
|---|---|---|---|
| `sound__vs__visual` | 0.0849 | 0.5419 | 0.0654 |
| `sound__vs__3d` | 0.0972 | 0.5391 | 0.0723 |
| `sound__vs__graph` | 0.0603 | 0.4826 | 0.0588 |
| `visual__vs__3d` | 0.1475 | 0.5917 | 0.0838 |
| `visual__vs__graph` | 0.0608 | 0.4861 | 0.0566 |
| `3d__vs__graph` | 0.0561 | 0.4776 | 0.0540 |

### Table 2: Held-Out Evaluation Results

| Model / Variant | Domain | Compile Pass@1 | Oracle Pass@1 | N |
|---|---|---|---|---|
| `S0-0.8B` | all | 0.1125 | 0.1125 | 80 |
| `S0-0.8B` | sound | 0.3000 | 0.3000 | 20 |
| `S0-0.8B` | visual | 0.0000 | 0.0000 | 20 |
| `S0-0.8B` | 3d | 0.1000 | 0.1000 | 20 |
| `S0-0.8B` | graph | 0.0500 | 0.0500 | 20 |
| `S0-1.5B` | all | 0.1750 | 0.1250 | 80 |
| `S0-1.5B` | sound | 0.5000 | 0.3500 | 20 |
| `S0-1.5B` | visual | 0.0000 | 0.0000 | 20 |
| `S0-1.5B` | 3d | 0.2000 | 0.1500 | 20 |
| `S0-1.5B` | graph | 0.0000 | 0.0000 | 20 |
| `S0-1.5B+Docs` | all | 0.0750 | 0.0750 | 80 |
| `S0-1.5B+Docs` | sound | 0.0500 | 0.0500 | 20 |
| `S0-1.5B+Docs` | visual | 0.0500 | 0.0500 | 20 |
| `S0-1.5B+Docs` | 3d | 0.0500 | 0.0500 | 20 |
| `S0-1.5B+Docs` | graph | 0.1500 | 0.1500 | 20 |
| `FC-Domain` | all | 0.6375 | 0.5375 | 80 |
| `FC-Domain` | sound | 0.9000 | 0.7000 | 20 |
| `FC-Domain` | visual | 0.3500 | 0.3000 | 20 |
| `FC-Domain` | 3d | 0.7000 | 0.7000 | 20 |
| `FC-Domain` | graph | 0.6000 | 0.4500 | 20 |
| `FC-WSP-Exact` | all | 0.5125 | 0.3750 | 80 |
| `FC-WSP-Exact` | sound | 0.6500 | 0.5500 | 20 |
| `FC-WSP-Exact` | visual | 0.3000 | 0.2000 | 20 |
| `FC-WSP-Exact` | 3d | 0.6000 | 0.4000 | 20 |
| `FC-WSP-Exact` | graph | 0.5000 | 0.3500 | 20 |
| `FC-WSP-SVD` | all | 0.5000 | 0.3625 | 80 |
| `FC-WSP-SVD` | sound | 0.6000 | 0.5000 | 20 |
| `FC-WSP-SVD` | visual | 0.3000 | 0.2000 | 20 |
| `FC-WSP-SVD` | 3d | 0.6000 | 0.4000 | 20 |
| `FC-WSP-SVD` | graph | 0.5000 | 0.3500 | 20 |
| `FC-WSP-TIES` | all | 0.4625 | 0.3125 | 80 |
| `FC-WSP-TIES` | sound | 0.6500 | 0.5000 | 20 |
| `FC-WSP-TIES` | visual | 0.2500 | 0.0500 | 20 |
| `FC-WSP-TIES` | 3d | 0.5500 | 0.3500 | 20 |
| `FC-WSP-TIES` | graph | 0.4000 | 0.3500 | 20 |
| `FC-WSP-Ortho` | all | 0.5125 | 0.4375 | 80 |
| `FC-WSP-Ortho` | sound | 0.6500 | 0.6000 | 20 |
| `FC-WSP-Ortho` | visual | 0.4000 | 0.2500 | 20 |
| `FC-WSP-Ortho` | 3d | 0.6000 | 0.5500 | 20 |
| `FC-WSP-Ortho` | graph | 0.4000 | 0.3500 | 20 |
| `FC-Unified+DPO` | all | 0.6375 | 0.4375 | 80 |
| `FC-Unified+DPO` | sound | 0.5500 | 0.4000 | 20 |
| `FC-Unified+DPO` | visual | 0.8000 | 0.4500 | 20 |
| `FC-Unified+DPO` | 3d | 0.4500 | 0.3000 | 20 |
| `FC-Unified+DPO` | graph | 0.7500 | 0.6000 | 20 |
| `FC-System-0.8B` | all | 0.3875 | 0.2750 | 80 |
| `FC-System-0.8B` | sound | 0.4000 | 0.3000 | 20 |
| `FC-System-0.8B` | visual | 0.3500 | 0.1500 | 20 |
| `FC-System-0.8B` | 3d | 0.4500 | 0.4500 | 20 |
| `FC-System-0.8B` | graph | 0.3500 | 0.2000 | 20 |
| `FC-System-1.5B` | all | 0.6250 | 0.4500 | 80 |
| `FC-System-1.5B` | sound | 0.6500 | 0.5000 | 20 |
| `FC-System-1.5B` | visual | 0.5500 | 0.3500 | 20 |
| `FC-System-1.5B` | 3d | 0.6000 | 0.3500 | 20 |
| `FC-System-1.5B` | graph | 0.7000 | 0.6000 | 20 |
| `FC-Domain-System` | all | 0.6875 | 0.5500 | 80 |
| `FC-Domain-System` | sound | 1.0000 | 0.7500 | 20 |
| `FC-Domain-System` | visual | 0.3500 | 0.3000 | 20 |
| `FC-Domain-System` | 3d | 0.7000 | 0.7000 | 20 |
| `FC-Domain-System` | graph | 0.7000 | 0.4500 | 20 |
| `FC-Hybrid-System` | all | 0.6375 | 0.5875 | 80 |
| `FC-Hybrid-System` | sound | 0.9000 | 0.8000 | 20 |
| `FC-Hybrid-System` | visual | 0.4500 | 0.4000 | 20 |
| `FC-Hybrid-System` | 3d | 0.7000 | 0.7000 | 20 |
| `FC-Hybrid-System` | graph | 0.5000 | 0.4500 | 20 |
| `FC-v2-System` | all | 0.7750 | 0.7125 | 80 |
| `FC-v2-System` | sound | 0.9500 | 0.9000 | 20 |
| `FC-v2-System` | visual | 0.8000 | 0.6000 | 20 |
| `FC-v2-System` | 3d | 0.7000 | 0.7000 | 20 |
| `FC-v2-System` | graph | 0.6500 | 0.6500 | 20 |
