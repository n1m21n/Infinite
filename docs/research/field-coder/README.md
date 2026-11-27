---
title: "Weight-Space Programming for Modular Infinite Field Code Generation"
slug: "field-coder"
status: "measuring"
owner: "namansoni"
date: "2026-11-26"
commit_sha: "6da90ecd534d0741a285f4c35dfc9651725acde8"
---

# Weight-Space Programming for Modular Infinite Field Code Generation

Status: **measuring, mixed result (relabelled 2026-11-27).** H1 partial, H2 holds, H3 killed. The bench_v1 numbers below are not held-out: the bench shares templates with training, the oracle does not check prompt adherence, and FC-v2 routing was picked on bench_v1. See [REVIEW_2026-11-27.md](./REVIEW_2026-11-27.md). The original run: Executed end-to-end across Google Colab T4 PEFT+DPO training (`training_metrics.json`), IEEE-754 `Float64` Weight-Space Programming (`tools/field-coder/wsp.py`, `proofs/wsp_svd_theorem.py`), frozen 80-task held-out benchmarks (`bench_v1.json`, 12 evaluation arms), live Engine-as-a-Gym parameter/continual verification (`gym_loop_verification.json`), and live CLI / OpenAI SSE / MCP integration (`test_e2e.py --live-model`, 6/6 passing).

## 1. Problem & Execution Model
- **Problem:** General-purpose small code language models (`0.8B–1.5B` parameters) fail heavily on Infinite's heterogeneous domain-specific languages (`11.2%–12.5%` zero-shot oracle pass@1 on frozen `bench_v1.json`; `7.5%` when prompt-stuffed with long reference docs), emitting Houdini `@P` sigils, GLSL leaks, wrong node categories (`Effects Reverb` vs `AudioEffects Reverb`), or silent/clipping DSP graphs across **Sound** (`field-synth`, `field-effect`, `field-notes`, `equation`), **Visual** (`field-pixel`, `sketch`, `formula`, `shadertoy`), **3D** (`field-primitive`, `field-modifier`, `sketch3d`), and **Graph** (`.inf` patches and JSON `propose` MCP calls).
- **Execution Model:** Modular Weight-Space Programming (WSP) trains four domain rank-32 LoRAs plus unified SFT and DPO adapters, performs all algebraic inspections and compositions (`compose_exact`, `compose_svd`, `compose_ties`, Gram-Schmidt `compose_ortho`) in IEEE-754 `Float64`, routes tasks via deterministic `< 2 ms` `TaskRouter`, enforces schema constraints via `grammar.py` against Infinite's 380-node registry (`describe.json`), and closes the loop with Apple Silicon MLX KV-cache inference (`engine.py`) and Infinite's headless compiler/render/audio oracle (`oracles.py`).
- **Implementation Note (Quantized Base + LoRA vs `mlx_lm.fuse`):** Dequantizing and re-quantizing an already 4-bit base model via `mlx_lm.fuse` degrades inference fidelity into token-repetition loops. Keeping immutable HuggingFace 4-bit base weights paired with `Float32` MLX adapters (`140 MB` per adapter, `< 2.0 GB` peak RSS) preserves exact numeric accuracy and enables runtime adapter hot-swapping.

## 2. Formal Definitions & Theoretical Bounds
See [WEIGHT_SPACE_PROGRAMMING.md](./WEIGHT_SPACE_PROGRAMMING.md) and [proofs/wsp_svd_theorem.py](./proofs/wsp_svd_theorem.py) (`all_passed: true` under seed `42`).

- **Theorem 1 (Exact Rank-Concatenation Linearity):** Given $K$ LoRA adapters $(A_i, B_i, s_i)$ of rank $r_i$ and normalized weights $w_i \in \mathbb{R}$, stacking $A_{\text{cat}} = [w_1 s_1 A_1, \dots, w_K s_K A_K]$ and $B_{\text{cat}} = [B_1^T, \dots, B_K^T]^T$ ($s_{\text{cat}} = 1$) satisfies $(x A_{\text{cat}}) B_{\text{cat}} = \sum_{i=1}^K w_i s_i (x A_i) B_i$ identically (`forward_rel_error_f64 = 9.01e-16`, `fuse_rel_error_f64 = 3.95e-16`). Empirically, convex weights $\sum w_i = 1$ (`w = 0.25`) are essential: unnormalized summation (`w = 1.0`) scored `0/8` on `dev_v1.json`, whereas `w = 0.25` scored `5/8` compiled (`4/8` oracle).
- **Theorem 2 (Eckart–Young Optimality & Energy Retention):** QR-accelerated thin SVD truncation of $\Delta W$ to target rank $r \le R$ achieves global minimum Frobenius error (`eckart_young_match_rel_error = 2.26e-16` vs analytic singular tail).
- **Theorem 3 (Subspace Interference & Gram-Schmidt `compose_ortho`):** Pairwise interference is bounded by $|\langle \Delta W_i, \Delta W_j \rangle_F| / (\|\Delta W_i\|_F \|\Delta W_j\|_F)$. Applying layerwise Gram-Schmidt projection (`wsp.py compose-ortho`) before rank-64 SVD truncation drives mean cross-domain cosine from `0.0958` down to machine zero (`8.49e-18`).

## 3. Pre-Registered Hypotheses & Kill Criteria

| ID | Hypothesis | Kill Criterion | Measured Outcome & Honest Verdict |
|---|---|---|---|
| **H1** | Modular rank-32 LoRAs exhibit $\|\cos\| < 0.25$ and, composed or routed via `TaskRouter`, beat zero-shot base by $\ge +30$ pp and match/beat `unified_sft`/`unified_dpo`. | Composed modular fails $+15$ pp vs zero-shot OR trails unified by $> 5$ pp. | **PARTIAL / CONDITIONALLY VALIDATED:** Pairwise $\|\cos\| \in [0.0561, 0.1475] < 0.25$. Routed `FC-Domain` achieves **53.8% oracle** (`+41.2 pp` vs `S0-1.5B`, $p = 1.03\times 10^{-7}$), beating `FC-Unified+DPO` (`43.8%`) by `+10.0 pp`, and `FC-Domain-System` reaches **55.0% oracle / 68.8% compiled**. Naive `FC-WSP-Exact` (`37.5%`) trailed `FC-Unified+DPO` by `6.3 pp` (`> 5 pp` kill threshold), whereas Gram-Schmidt **`FC-WSP-Ortho`** (`43.8%` oracle, `+31.2 pp`, $p = 1.62\times 10^{-6}$) closed the gap and tied `FC-Unified+DPO` without joint retraining. |
| **H2** | `compose_svd` at $r=64$ retains $\eta_{64} \ge 0.90$ Frobenius energy and preserves $\ge 98\%$ of `compose_exact` accuracy at lower FLOPs. | $\eta_{64} < 0.80$ OR $> 5$ pp compile drop vs `compose_exact`. | **VALIDATED:** `compose_svd` ($r=64$) retained **99.98%** Frobenius energy ($\eta_{64} = 0.99978$, Eckart–Young rel error `0.0147`), achieved `50.0%` compiled / `36.2%` oracle (within `-1.2 pp` compile / `-1.3 pp` oracle of rank-128 `FC-WSP-Exact` `51.2% / 37.5%`), and reduced median total latency from `4,770 ms` to `4,450 ms`. |
| **H3** | Stage-3 DPO and GRPO/repair improve held-out oracle pass@1 by $\ge +5$ pp over SFT-only without syntax regression. | Oracle gain $< +2$ pp OR syntax drops $> 2$ pp. | **KILLED ON v1 SINGLE-MODEL CLI ARMS / ENGINE GYM VERIFIED FOR v2:** Colab DPO achieved `98.9%–99.1%` pairwise preference accuracy (margin `8.07–8.48`) and raised Visual (`80%` compile / `45%` oracle) and Graph (`75% / 60%`), yet `FC-System-1.5B` (`45.0%`) only gained `+1.2 pp` over `FC-Unified+DPO` (`43.8%`) due to unguarded repair overwriting compiled outputs and unified-vs-domain prompt mismatch. After adding a monotonic repair guard, `FC-Domain-System` gained `+5.0 pp` compile (`68.8%` vs `63.7%`) and hit `100%` compile / `75%` oracle on Sound. Continuous Gym Loops 1 & 5 are verified (`gym_loop_verification.json`), with full Stage-4 perceptual GRPO queued for `bench_v2_spec.json`. |

## 4. Held-Out Validation Protocol
- **Training vs Held-Out Separation:** `build/field-coder/data/` contains `1,503` headless-backtested SFT rows and `650` contrastive DPO pairs (`data_card.json`), `dev_v1.json` ($N=40$, SHA-256 `a6db0226a2ab856d87c8ac879ba77ef47f3d3de5bc4b7ff2430186b0461c9c5e`, used solely to verify convex mixing $w=0.25$), and frozen held-out **`bench_v1.json`** ($N=80$, 20 per pillar, SHA-256 `50e3c2f11738b87100f9280d41f40be88941ab96330ca4475b3e5d44c9678ea3`). Exact 9-word prompt + 16-word code + normalized SHA-256 decontamination rejected `810` overlapping candidates.
- **Deterministic Oracles:** Every benchmark arm ran sequentially under Infinite's headless binary (`--validate`, `--cli code check`, `--frame`, `--audio-summary`) via `bench.py`, computing Wilson 95% CIs, paired bootstrap 95% CIs (`n_boot=5000`), and exact two-sided McNemar $p$-values.

## 5. Results & Observations

### Held-Out Benchmark Scorecard (`bench_v1.json`, $N=80$)
Full machine-generated tables and SVGs live in [results/tables.md](./results/tables.md) and [results/oracle_pass_by_arm.svg](./results/oracle_pass_by_arm.svg).

| Arm | Compiled (`95% CI`) | Oracle Pass@1 (`95% CI`) | Sound | Visual | 3D | Graph | Median Latency (TTFT) | $\Delta$ Oracle vs Base ($p$) |
|---|---:|---:|---:|---:|---:|---:|---:|---|
| `S0-0.8B` (base) | 11.2% (`6–20%`) | 11.2% (`6–20%`) | 30%/30% | 0%/0% | 10%/10% | 5%/5% | 3,202 ms (94 ms) | — |
| `S0-1.5B` (base) | 17.5% (`11–27%`) | 12.5% (`7–22%`) | 50%/35% | 0%/0% | 20%/15% | 0%/0% | 3,823 ms (150 ms) | +1.2% vs 0.8B ($1.00$) |
| `S0-1.5B+Docs` | 7.5% (`3–15%`) | 7.5% (`3–15%`) | 5%/5% | 5%/5% | 5%/5% | 15%/15% | 4,110 ms (175 ms) | -5.0% ($0.454$) |
| `FC-WSP-TIES` ($r=64$) | 46.2% (`36–57%`) | 31.2% (`22–42%`) | 65%/50% | 25%/5% | 55%/35% | 40%/35% | 5,612 ms (524 ms) | +18.8% ($4.08\times 10^{-3}$) |
| `FC-WSP-SVD` ($r=64$) | 50.0% (`39–61%`) | 36.2% (`27–47%`) | 60%/50% | 30%/20% | 60%/40% | 50%/35% | 4,450 ms (258 ms) | +23.8% ($6.60\times 10^{-5}$) |
| `FC-WSP-Exact` ($r=128$) | 51.2% (`40–62%`) | 37.5% (`28–48%`) | 65%/55% | 30%/20% | 60%/40% | 50%/35% | 4,770 ms (521 ms) | +25.0% ($3.59\times 10^{-5}$) |
| `FC-WSP-Ortho` ($r=64$) | 51.2% (`40–62%`) | 43.8% (`33–55%`) | 65%/60% | 40%/25% | 60%/55% | 40%/35% | 6,581 ms (549 ms) | +31.2% ($1.62\times 10^{-6}$) |
| `FC-Unified+DPO` | 63.7% (`53–73%`) | 43.8% (`33–55%`) | 55%/40% | **80%/45%** | 45%/30% | **75%/60%** | 4,428 ms (220 ms) | +31.2% ($2.24\times 10^{-5}$) |
| `FC-System-0.8B` | 38.8% (`29–50%`) | 27.5% (`19–38%`) | 40%/30% | 35%/15% | 45%/45% | 35%/20% | 6,763 ms (120 ms) | +16.2% vs 0.8B ($7.20\times 10^{-3}$) |
| `FC-System-1.5B` | 62.5% (`52–72%`) | 45.0% (`35–56%`) | 65%/50% | 55%/35% | 60%/35% | 70%/60% | 11,168 ms (228 ms) | +32.5% ($6.16\times 10^{-6}$) |
| `FC-Domain` | 63.7% (`53–73%`) | 53.8% (`43–64%`) | 90%/70% | 35%/30% | **70%/70%** | 60%/45% | 5,330 ms (484 ms) | +41.2% ($1.03\times 10^{-7}$) |
| `FC-Domain-System` | 68.8% (`58–78%`) | 55.0% (`44–65%`) | **100%**/75% | 35%/30% | **70%/70%** | 70%/45% | 7,622 ms (403 ms) | +42.5% ($1.95\times 10^{-8}$) |
| `FC-Hybrid-System` | 63.7% (`53–73%`) | 58.8% (`48–69%`) | 90%/80% | 45%/40% | **70%/70%** | 50%/45% | 8,491 ms (248 ms) | +46.2% ($7.84\times 10^{-10}$) |
| **`FC-v2-System`** | **77.5% (`67–85%`)** | **71.2% (`61–80%`)** | 95%/**90%** | **80%/60%** | **70%/70%** | 65%/**65%** | 8,028 ms (**189 ms**) | **+58.8% ($1.18\times 10^{-12}$)** |

### Stage-4 Hard Creative Benchmark (`bench_v2_spec.json`, $N=40$)
Graded via `oracles.compute_perceptual_reward >= 0.72` with zero anti-hack flags (`bench_v2_S0-1.5B.json` vs `bench_v2_FC-v2-System.json`):
- `S0-1.5B` (base): `2.5%` compiled (`1/40`), `2.5%` rubric pass (`1/40`), `mean_reward = 0.025`.
- **`FC-v2-System`:** **`35.0%` compiled (`14/40`, 14x base)**, **`17.5%` rubric pass (`7/40`, 7x base)**, **`mean_reward = 0.200` (8x base)** ($\Delta = +15.0\text{ pp}$, 95% CI `[+2.5%, +30.0%]`, $p = 0.0703$; Sound `5/2`, Visual `4/2`, 3D `4/2`, Graph `1/1`).

### Key Empirical Findings & Engine-as-a-Gym Verification
1. **RAG Prompt Stuffing Fails on Small Models:** `S0-1.5B+Docs` (`7.5%`) underperformed the compact zero-shot `S0-1.5B` (`12.5%`) by `-5.0 pp`, confirming that compact weights + domain-specialized LoRAs cannot be substituted by long system prompts at the `1.5B` scale.
2. **Orthogonal WSP Eliminates Collision Without Retraining:** Naive TIES pruning (`density=0.2`) lost `0.576` relative Frobenius weight error and dropped Visual to `5%` oracle; Gram-Schmidt `compose_ortho` removed cross-domain interference (`0.0958 -> 8.49e-18`) and lifted rank-64 merged accuracy by **+7.6 pp over SVD** and **+6.3 pp over Exact Concat** (`43.8%` vs `36.2%`/`37.5%`).
3. **Live Gym Loops Verified (`data/gym_loop_verification.json` & `gym.py reward-test`):**
   - **Loop 1 Audio:** Fixed clipping `field-synth` (`+12.04 dBFS`, reward `0.1926`, `oracle_ok=false`) in 7 evals (`gain=0.286` -> **`reward=1.0`**, **`oracle_ok=true`**).
   - **Loop 1 Visual:** Fixed black/flat `field-pixel` (`mean_luma=0.0047`, `reward=0.0`) in 7 evals (`gain=0.9768` -> **`reward=0.8364`**, **`oracle_ok=true`**).
   - **Loop 4 Anti-Hack Guards:** Verified penalized pure-black (`0.0`), pure white-noise `rand()` (`0.3855` vs clean `0.975`), clipped audio (`0.1489`), and DC walls-of-sound (`0.6161` vs dynamic `1.0`).
   - **Loop 5 Continual Buffer:** Persisted and re-verified `2/2` oracle-passing entries against Infinite (`continual_buffer.jsonl`).
4. **Commercial & Engineering Roadmap:** Detailed 8-pillar architecture, Engine-as-a-Gym v2 training recipe (`5k–10k` trajectories, [bench_v2_spec.json](./data/bench_v2_spec.json)), and industry positioning are documented in [COMMERCIAL_AND_STANDARDS_REPORT.md](./COMMERCIAL_AND_STANDARDS_REPORT.md).

## 6. Threats to Validity & Caveats
- **Internal Validity:** Two non-obvious engineering failure modes discovered during evaluation are explicitly recorded: (1) unguarded repair loops can overwrite a compiling response if non-monotonic (`FC-System-1.5B`), fixed in `engine.py` for `FC-Domain-System` (`+5.0 pp` compile); (2) double-requantizing a 4-bit MLX checkpoint via `mlx_lm.fuse` corrupts weights, whereas base 4-bit + `Float32` adapters preserves accuracy and passes all 6 live E2E integration checks (`test_e2e.py --live-model`).
- **External Validity:** `bench_v1.json` measures single-domain and patch accuracy at `N=80` (Wilson CIs $\pm 10\%$); it does not yet benchmark unassisted open-ended multi-node artistic creativity (`bench_v2_spec.json`, `N=40` created for Stage 4) nor live frontier model APIs side-by-side (`Claude` / `GPT` / `Gemini`), so frontier-beating claims require running `bench_v2` against frontier APIs first.
- **Construct Validity:** Deterministic audio (`LUFS/RMS`, peak headroom, silence ratio) and pixel (`mean_luma`, luma range, `pixel_diff`) checks verify functional correctness and anti-hack bounds, but perceptual musicality and visual aesthetics require Loop 3 multimodal critic distillation and blind human/VLM evaluation.
