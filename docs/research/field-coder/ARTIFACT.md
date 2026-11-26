# Artifact Evaluation & Reproducibility: Field Coder (Weight-Space Programming)

Follows **ACM Artifact Review and Badging v1.1** (*Artifacts Available, Evaluated — Functional/Reusable, Results Reproduced*).

## 1. Provenance
- **Git Commit SHA:** `6da90ecd534d0741a285f4c35dfc9651725acde8`
- **Archival DOI (on release):** pending
- **OS / Hardware:** macOS arm64 (Apple Silicon M2 8 GB) for MLX inference, WSP algebra, Gym loops, and live E2E; CUDA Tesla T4 (`dtype=torch.float16`, `batch_size=2`, `grad_accum=8`) on Google Colab for PyTorch PEFT + DPO training (`data/training_metrics.json`)
- **Toolchain & Build Flags:** Python 3.12 (`build/field-coder/.venv/bin/python`), `mlx==0.32.5`, `mlx_lm==0.32.2`, `transformers==5.24.1`, `numpy`, `scipy`, `safetensors==0.8.0`
- **Determinism / Seeds:** Global RNG seed `42` for dataset splitting (`bench_v1` / `dev_v1`), synthetic proofs, bootstrap CIs (`n_boot=5000`), and Colab training runs.

## 2. Quick Verification ("Kick the Tires", < 15 s)
```bash
./docs/research/field-coder/scripts/kick-the-tires.sh
```
Expected outcome:
1. Compiles all Python modules in `tools/field-coder/` and `docs/research/field-coder/`.
2. Runs `proofs/wsp_svd_theorem.py` (verifying Theorems 1–3 to `<= 1e-12` relative error).
3. Executes synthetic end-to-end `wsp.py` tests (`convert-peft` forward-pass equivalence against MLX `LoRALinear`, `inspect`, `compose-exact`, `compose-svd`, `compose-ties`, and `< 2 ms` `TaskRouter` check).
4. Runs `python3 tools/research/research_lint.py docs/research/field-coder` (exit code `0`).

## 3. Live End-to-End, Gym, & Benchmark Reproduction
```bash
# Re-generate summary tables & SVG plots from measured data/*.json
python3 docs/research/field-coder/scripts/build_tables.py
python3 docs/research/field-coder/scripts/plot_figures.py

# Verify Engine-as-a-Gym Loop 4 anti-reward-hacking guards (< 1 s)
build/field-coder/.venv/bin/python tools/field-coder/gym.py reward-test

# Re-run full live MLX + Infinite oracle E2E suite (CLI, SSE server, MCP stdio)
build/field-coder/.venv/bin/python tools/field-coder/test_e2e.py --live-model

# Run the frozen benchmark evaluator sequentially for any arm
build/field-coder/.venv/bin/python tools/field-coder/bench.py --arm FC-Domain-System --baseline S0-1.5B
```
*Note on packaging:* Keep `mlx-community/Qwen2.5-Coder-1.5B-Instruct-4bit` immutable and attach `Float32` MLX LoRA adapters at runtime (`adapters/1.5b/*` or `adapters/unified-dpo`) rather than running `mlx_lm.fuse` directly on 4-bit quantized weights, which double-requantizes linear layers and degrades token stability.

## 4. Claim-to-Artifact Matrix

| Claim / Figure / Table | Generating Script / Command | Raw Data / Artifact Output | Expected Runtime | Numerical Tolerance |
|---|---|---|---|---|
| Theorem 1–3 Verification (Exact Concat, Eckart–Young, Subspace Bound) | `python3 docs/research/field-coder/proofs/wsp_svd_theorem.py` | `data/wsp_theorem_metrics.json` | ~1 s | $\le 10^{-12}$ Float64 rel error (`all_passed: true`) |
| PEFT $\leftrightarrow$ MLX Equivalence & `TaskRouter` Latency | `docs/research/field-coder/scripts/kick-the-tires.sh` | stdout verification summary | ~5 s | $\le 10^{-5}$ Float32 forward tol; `< 2 ms` route |
| Table 1: Modular Adapter Geometry (`max \|cos\| = 0.1475`) | `tools/field-coder/wsp.py inspect` / `scripts/build_tables.py` | `data/wsp_inspection.json`, `results/tables.md` | ~8 s | IEEE-754 Float64 exact Gram inner products |
| `compose_ortho` Cross-Domain Interference Reduction (`0.0958 -> 8.49e-18`) & SVD $\eta_{64} = 0.99978$ | `tools/field-coder/wsp.py compose-{svd,ortho}` | `data/wsp_compositions.json` | ~4 min | Float64 thin SVD + Gram-Schmidt |
| Colab SFT + DPO Convergence (12 Adapters across 1.5B & 0.8B) | `tools/field-coder/colab_train.py` | `data/training_metrics.json` | ~2.3 hr (T4) | Deterministic seed `42` |
| Table 2 & Figures: Held-Out Pass@1 Across All 12 Arms (`bench_v1.json`, $N=80$) | `tools/field-coder/bench.py` + `scripts/build_tables.py` + `scripts/plot_figures.py` | `data/*.json`, `data/*.csv`, `data/eval_results.json`, `results/*.svg` | ~7 min / arm | Wilson 95% CI, bootstrap $N=5000$, McNemar exact |
| Engine-as-a-Gym Loop 1, Loop 4 & Loop 5 Verification | `tools/field-coder/gym.py` + `tools/field-coder/continual.py` | `data/gym_loop_verification.json` | ~5 s | Exact headless `Infinite` oracle rewards (`0.0->0.8364`, `0.1926->1.0`) |
| Stage 4 Creative Benchmark Spec (`N=40`) | `docs/research/field-coder/data/bench_v2_spec.json` | `data/bench_v2_spec.json` | static | Frozen SHA-256 `1a3a6672...` |
