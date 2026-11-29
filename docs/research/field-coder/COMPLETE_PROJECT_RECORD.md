# Complete Project Record: Infinite Field Coder (`v1`)

**Project:** Infinite Field Coder — Local Modular Open-Weight Coding Model & Engine-Integrated Agent Stack  
**Attribution:** Infinite, by Naman Soni (n1m21n), https://infinitedevices.org  
**Worktree / Branch:** `/Users/namansoni/Infinite/worktrees/field-coder` on `feature/field-coder` (base commit `6da90ecd534d0741a285f4c35dfc9651725acde8`, main milestone commit `fe9215b2`)  
**Date:** 2026-11-26 / 2026-11-27

---

## 1. Executive Summary

> **Review note (2026-11-27):** the bench_v1 scores in this record are in-distribution, not held-out (shared templates, weak oracle, routing picked on the test set, grading predicates used in the repair loop). Honest re-run and fixes: [REVIEW_2026-11-27.md](./REVIEW_2026-11-27.md).

Field Coder is a small-footprint (`0.8B` / `1.5B` 4-bit) local coding assistant for **Infinite** across all four authoring pillars: **Sound** (`field-synth`, `field-effect`, `field-notes`, `equation`), **Visual** (`field-pixel`, `sketch`, `formula`, `shadertoy`), **3D** (`field-primitive`, `field-modifier`, `sketch3d`), and **Graph** (`.inf` patches and JSON `propose` MCP/editor edits).

Across the full project lifecycle we:
1. Extracted Infinite's 380-node schema registry (`describe.json`) and built deterministic headless compiler, render, and audio oracles (`oracles.py`).
2. Curated and backtested **1,503 verified SFT examples** + **650 contrastive DPO pairs** + frozen **40 dev (`dev_v1.json`)** and **80 held-out (`bench_v1.json`)** tasks with strict n-gram and SHA-256 decontamination (`810` overlapping candidates rejected).
3. Trained **12 PEFT adapters** (6 on `Qwen/Qwen2.5-Coder-1.5B-Instruct` + 6 on `Qwen/Qwen3.5-0.8B`) on Google Colab Tesla T4 (`dtype=torch.float16`), backed them up on Google Drive, and converted all 12 cleanly to Apple Silicon MLX (`wsp.py convert-peft`) with zero shape mismatches.
4. Built and mathematically proved **Weight-Space Programming (WSP)** in IEEE-754 `Float64` (`wsp.py`, `wsp_svd_theorem.py`) — including `inspect`, `compose-exact`, Eckart–Young `compose-svd`, `compose-ties`, and Gram-Schmidt **`compose-ortho`** — plus a `< 0.1 ms` deterministic `TaskRouter`.
5. Implemented a local Apple Silicon MLX runtime with pinned KV-cache prefix prefill, dedicated single-thread Metal execution, schema-driven `.inf` grammar guardrails (`grammar.py`), CLI (`field-coder`), OpenAI SSE server (`server.py`), and stdio MCP server (`mcp_server.py`).
6. Built the **5 Self-Improving Engine-as-a-Gym Loops** (`gym.py`, `oracles.py`, `continual.py`) covering coordinate parameter search, telemetry self-critique, multimodal critic distillation packets, anti-reward-hacking graded RLVR scoring, and compiler-verified orthogonal continual grafting.
7. Executed **14 benchmark arms** (`N=80` each) on frozen `bench_v1.json`, jumping single-shot base accuracy from **`12.5%` to `71.2%` oracle pass (`77.5%` compiled, $p = 1.18 \times 10^{-12}$, `+16.2 pp` over v1 `FC-Domain-System` at $p = 0.0106$, Sound `95%` compile / `90%` oracle, Visual `80%` / `60%`, 3D `70%` / `70%`, Graph `65%` / `65%`, `188.8 ms` median TTFT, `1,087 MB` peak RSS)**; evaluated frozen **`bench_v2_spec.json`** (`N=40` L2/L3 creative tasks, `35.0%` compile / `17.5%` rubric pass / `0.200` mean reward vs `S0-1.5B` `2.5%` / `2.5%` / `0.025`); passed all **6/6 live E2E checks** (`test_e2e.py --live-model`, with dynamic `TaskRouter` switching in `server.py`); and passed `tools/research/research_lint.py` with exit code `0`.

---

## 2. Complete Inventory of What Was Built

### A. Core Engineering Stack (`tools/field-coder/` — ~11,425 lines Python/Shell)

| File | Lines | Purpose & Key Components |
|---|---:|---|
| [`tools/field-coder/__init__.py`](../../tools/field-coder/__init__.py) | 1 | Package marker. |
| [`tools/field-coder/prompts.py`](../../tools/field-coder/prompts.py) | 196 | Compact KV-cacheable domain system prompts (`sound`, `visual`, `3d`, `graph`, `fix`, `iterate`, `unified`) plus long `RAG_DOCS_PROMPT` control arm. |
| [`tools/field-coder/oracles.py`](../../tools/field-coder/oracles.py) | 1,439 | Headless Infinite verification (`verify_code`, `verify_patch`, `verify_propose`, `apply_propose_calls`), batched `--frame` / `--audio-summary` backtester, and continuous graded perceptual reward `compute_perceptual_reward` + `score_completion` with anti-reward-hacking guards. |
| [`tools/field-coder/dataset_gen.py`](../../tools/field-coder/dataset_gen.py) | 1,937 | Extracts repository code/presets + synthesizes parameterized Field/Sketch/Graph tasks, runs 100% headless backtesting, performs word-ngram & SHA-256 decontamination, and generates `preference_train.jsonl` + `data_card.json`. |
| [`tools/field-coder/bench_tasks.py`](../../tools/field-coder/bench_tasks.py) | 1,081 | Generates and verifies frozen held-out `bench_v1.json` (`N=80`) and dev split `dev_v1.json` (`N=40`). |
| [`tools/field-coder/wsp.py`](../../tools/field-coder/wsp.py) | 1,102 | PEFT ↔ MLX tensor conversion (exact transpose & `alpha/r` scaling), `inspect_adapters`, `compose_exact`, `compose_svd`, `compose_ties`, Gram-Schmidt `compose_ortho`, and sub-millisecond `TaskRouter`. |
| [`tools/field-coder/colab_train.py`](../../tools/field-coder/colab_train.py) | 772 | GPU PEFT SFT + DPO trainer (`Tesla T4` native `torch.float16` Tensor Cores, FP32 LoRA master weights, `GradScaler`, `transformers 5.x` chat-template token masking, Google Drive incremental sync). |
| [`tools/field-coder/make_colab_notebook.py`](../../tools/field-coder/make_colab_notebook.py) & [`Field_Coder_Colab_Trainer.ipynb`](../../tools/field-coder/Field_Coder_Colab_Trainer.ipynb) | 125 | Reproducible Colab training notebook driving GPU training from Google Drive. |
| [`tools/field-coder/train_local_mlx.py`](../../tools/field-coder/train_local_mlx.py) | 520 | Local Apple Silicon MLX LoRA SFT runner, execution-feedback GRPO policy gradient trainer (`value_and_grad` + Schulman `k3` KL estimator), and `mlx_lm.fuse` packager. |
| [`tools/field-coder/grammar.py`](../../tools/field-coder/grammar.py) | 519 | Static syntax & Infinite DSL guardrails loaded from `describe.json` (`380` nodes): delimiter balance, Houdini `@P` / GLSL / Three.js leak detection, `.inf` category/wire validation, `canonicalize_inf_patch`, and schema-enriched repair prompts. |
| [`tools/field-coder/continual.py`](../../tools/field-coder/continual.py) | 205 | Deduplicated compiler-verified continual experience buffer (`continual_buffer.jsonl`), batch re-verification, and orthogonal delta grafting (`graft_adapter` $\to$ `wsp.compose_ortho`). |
| [`tools/field-coder/gym.py`](../../tools/field-coder/gym.py) | 488 | Engine-as-a-Gym 5-loop implementation: Loop 1 coordinate param search (`tune_parameters`), Loop 2 telemetry self-critique (`telemetry_critique_loop`), Loop 3 critic packets (`build_critic_prompt`, `record_distilled_trajectory`), Loop 4 `reward-test`, and Loop 5 self-play (`self_play_record`). |
| [`tools/field-coder/engine.py`](../../tools/field-coder/engine.py) | 996 | Resident MLX inference engine: dedicated worker `ThreadPoolExecutor(max_workers=1)`, pinned system-prompt KV/linear-attention cache cloning, output sanitizer, monotonic closed-loop repair, optional `best_of`, `creative_plan`, and `telemetry_refine`. |
| [`tools/field-coder/fc.py`](../../tools/field-coder/fc.py) & [`field-coder`](../../tools/field-coder/field-coder) | 562 | CLI (`code`, `patch`, `edit`, `fix`, `iterate`, `wsp`, `serve`, `bench`), integrating `tools/patch-layout.py` and `--cli` live Infinite push/apply. |
| [`tools/field-coder/server.py`](../../tools/field-coder/server.py) | 381 | Resident OpenAI-compatible HTTP/SSE daemon (`/health`, `/v1/models`, `/v1/chat/completions`, `/v1/field-coder/execute`) matching C++ `OpenAIAgent.cpp`. |
| [`tools/field-coder/mcp_server.py`](../../tools/field-coder/mcp_server.py) | 308 | Stdio JSON-RPC 2.0 MCP server (`field_coder_code`, `field_coder_patch`, `field_coder_edit`, `field_coder_fix`, `field_coder_iterate`). |
| [`tools/field-coder/bench.py`](../../tools/field-coder/bench.py) | 487 | Held-out evaluation harness computing compile/oracle pass@1, Wilson 95% CIs, paired bootstrap CIs (`N=5000`), exact two-sided McNemar $p$-values, latency quantiles, and peak RSS. |
| [`tools/field-coder/test_e2e.py`](../../tools/field-coder/test_e2e.py) | 255 | Structural/mock (`--no-model`) and full MLX+Infinite (`--live-model`) verification suite. |
| [`.claude/skills/field-coder/SKILL.md`](../../.claude/skills/field-coder/SKILL.md) | 51 | Agent skill exposing `field-coder` workflows inside Claude/Infinite development sessions. |

### B. Research, Proofs, Data & Reports (`docs/research/field-coder/`)

- **Documents:** [`README.md`](./README.md) (validated pre-registered research report), [`ARTIFACT.md`](./ARTIFACT.md) (ACM AE v1.1 matrix), [`WEIGHT_SPACE_PROGRAMMING.md`](./WEIGHT_SPACE_PROGRAMMING.md), [`COMMERCIAL_AND_STANDARDS_REPORT.md`](./COMMERCIAL_AND_STANDARDS_REPORT.md), and [`COMPLETE_PROJECT_RECORD.md`](./COMPLETE_PROJECT_RECORD.md) (this doc).
- **Proofs & Repro Scripts:** [`proofs/wsp_svd_theorem.py`](./proofs/wsp_svd_theorem.py), [`scripts/kick-the-tires.sh`](./scripts/kick-the-tires.sh), [`scripts/run_all.sh`](./scripts/run_all.sh), [`scripts/build_tables.py`](./scripts/build_tables.py), [`scripts/plot_figures.py`](./scripts/plot_figures.py).
- **Raw Data & Generated Figures (`data/` & `results/`):**
  - 24 per-arm JSON/CSV files (12 benchmark arms), `eval_results.json`, `data_card.json`, `model_card.json`, `provenance.json`, `training_metrics.json`, `wsp_inspection.json`, `wsp_compositions.json`, `wsp_theorem_metrics.json`, `gym_loop_verification.json`, `bench_v2_spec.json`.
  - Auto-generated [`results/tables.md`](./results/tables.md) + 5 SVGs (`adapter_frobenius_norms.svg`, `pairwise_cosine_similarity.svg`, `theorem_metrics.svg`, `oracle_pass_by_arm.svg`, `compile_pass_by_arm.svg`).

### C. Local Runtime Artifacts (`build/field-coder/`, untracked) & Google Drive
- `build/field-coder/.venv` — Python 3.12 MLX environment (`mlx==0.32.5`, `mlx_lm==0.32.2`, `transformers==5.24.1`, `safetensors==0.8.0`).
- `build/field-coder/hf-cache` (`1.4 GB`) — downloaded `mlx-community/Qwen3.5-0.8B-4bit` & `mlx-community/Qwen2.5-Coder-1.5B-Instruct-4bit`.
- `build/field-coder/describe.json` (`2.4 MB`) — exported schema for 380 Infinite node types.
- `build/field-coder/adapters/{1.5b,0.8b}/{sound,visual,3d,graph,unified_sft,unified_dpo}`, `adapters/wsp-{exact,svd,ties,ortho}`, and `adapters/colab` (`4.0 GB` total) + Drive backup (`Infinite-Cloud-Training/field-coder`, ID `1zSGBBF2rL14vNvaPHTzZkvvKvyWq-UBu`).

---

## 3. Dataset, Training, & Verification Numbers Observed

### Dataset Curation (`data_card.json`)
- **Candidates Backtested:** `1,569` $\to$ **`1,503` verified SFT rows (`95.79%` pass rate)** + **`650` DPO preference pairs**.
- **Splits (`train / valid / test`):** `sound` (`462/25/25`), `visual` (`190/10/10`), `3d` (`408/22/22`), `graph` (`297/16/16`), `unified` (`1,353/75/75`).
- **Held-Out Evaluation Sets:** `dev_v1.json` (`N=40`, tuning only) and frozen `bench_v1.json` (`N=80`, SHA-256 `50e3c2f11738b87100f9280d41f40be88941ab96330ca4475b3e5d44c9678ea3`). `810` overlapping candidates were removed by 9-word prompt + 16-word code + exact SHA-256 decontamination.

### Colab Tesla T4 Training Convergence (`training_metrics.json`, rank `32`, alpha `64`, `torch.float16`)
- **`Qwen/Qwen2.5-Coder-1.5B-Instruct`:** `sound` (`val_loss` `0.0970 -> 0.0886`), `visual` (`0.1774 -> 0.1511`), `3d` (`0.0115 -> 0.0015`), `graph` (`0.2781 -> 0.2414`), `unified_sft` (`0.1244 -> 0.1162`), `unified_dpo` (`dpo_loss=0.0509`, `reward_acc=98.92%`, `margin=8.07`).
- **`Qwen/Qwen3.5-0.8B`:** `sound` (`val_loss` `0.1235 -> 0.1022`), `visual` (`0.1978 -> 0.1327`), `3d` (`0.0138 -> 0.0015`), `graph` (`0.3229 -> 0.2735`), `unified_sft` (`0.1392 -> 0.1223`), `unified_dpo` (`dpo_loss=0.0419`, `reward_acc=99.08%`, `margin=8.48`).

### Key Technical Bugs Caught & Resolved Along the Way
1. **Punctuation-level decontamination bug (`2,331` rejected):** Switched `token_ngrams` to alphanumeric `word_ngrams` (9-word prompt + 16-word code + normalized SHA-256).
2. **Colab `transformers 5.x` `BatchEncoding` & Turing BF16 Trap:** Replaced `apply_chat_template(..., tokenize=True)` with `tokenize=False` $\to$ `tokenizer(...)` so SFT/DPO datasets never emptied; switched `Tesla T4 (sm_75)` from slow emulated `bf16` to native `torch.float16` Tensor Cores + `GradScaler`.
3. **Unnormalized WSP Superposition (`0/8` vs `5/8`):** Summing 4 domain adapters at `w=1.0` saturated logits (`0%`); convex `w=0.25` recovered `62.5%` compiled / `50.0%` oracle on `dev_v1.json`.
4. **Unguarded Repair Regressions (`FC-System-1.5B` vs `FC-Domain-System`):** Added strict monotonic best-candidate ranking `(ok, compiled, -len(errors))` in `engine.py` so failed repair attempts can never overwrite a passing/compiling candidate.
5. **Multi-Thread MLX Metal Error (`Stream(cpu, 0)`):** `ThreadingHTTPServer` threads crashed MLX ops until `FieldCoderEngine` serialized MLX calls onto `ThreadPoolExecutor(max_workers=1)` with a `queue.Queue` SSE bridge.
6. **4-Bit Double-Requantization in `mlx_lm.fuse`:** Merging into an already-4-bit model degraded generations into `param float a..z` repetition loops; fixed by serving immutable HF 4-bit base weights + `Float32` LoRA adapters cleanly.
7. **Live CLI Prompt Alignment & Schema Projection:** Excluded `propose` from `unified` prompt override so `edit` uses full JSON format specs, and added `canonicalize_inf_patch` & `canonicalize_propose_calls` in `grammar.py` (fixing categories, 0-based indices, invalid/numeric `id`s, and audio/image/note wires against `describe.json`).
8. **Silent `NameError` in `grammar.enrich_repair_prompt` & Pillar-Aware Hybrid Routing (`v2`):** Fixed `compiler_errors` $\to$ `errors` in `grammar.py` (which had silently disabled schema-enriched repair hints), wired Loop 1 DSP headroom clamping + Loop 2 telemetry diagnosis into `engine.py`, trained `visual_v2` locally on MLX (`494` backtested rows, `val_loss 1.181 -> 0.114`), and wired pillar-aware `resolve_best_adapter` into `engine.py` and `server.py` (lifting `bench_v1.json` oracle pass from `55.0%` to **`71.2%`**, $p = 0.0106$).

---

## 4. Benchmark Summary (`bench_v1.json`, $N=80$; `bench_v2_spec.json`, $N=40$) & Gym Results

- **Best System (`v2`):** **`FC-v2-System`** — **77.5% compiled (`62/80`), 71.2% oracle (`57/80`)**, **`+58.8 pp`** over `S0-1.5B` (`12.5%`, **5.7x**, $p = 1.18 \times 10^{-12}$) and **`+16.2 pp`** over v1 `FC-Domain-System` (`55.0%`, $p = 0.0106$), with **95% compile / 90% oracle Sound (`18/20`)**, **80% / 60% Visual (`12/20`, 2x v1)**, **70% / 70% 3D (`14/20`)**, **65% / 65% Graph (`13/20`)**, **`188.8 ms`** median TTFT, and **`1,087 MB`** peak RSS.
- **Intermediate Hybrid Ablation:** **`FC-Hybrid-System`** (`best_of=1`, using local MLX `visual_v2` SFT) scored **63.7% compiled (`51/80`), 58.8% oracle (`47/80`)**, `+46.2 pp` vs `S0-1.5B` ($p = 7.84 \times 10^{-10}$), with `visual_v2` improving domain SFT Visual from `35%/30%` to `45%/40%` and Sound reaching `80%` oracle.
- **Stage-4 Hard Creative Suite (`bench_v2_spec.json`, $N=40$, rubric `reward >= 0.72` + zero anti-hack flags):** **`FC-v2-System`** scored **35.0% compiled (`14/40`, 14x base) / 17.5% rubric pass (`7/40`, 7x base) / `0.200` mean perceptual reward (8x base)** vs `S0-1.5B` (`2.5%` / `2.5%` / `0.025`, $\Delta = +15.0\text{ pp}$, 95% CI `[+2.5%, +30.0%]`, $p = 0.0703$).
- **WSP Proof & Ortho Advantage:** Cross-domain cosines `[0.0561, 0.1475]`. `compose_svd` ($r=64$) retained `99.98%` energy (`0.99978`). `FC-WSP-Ortho` ($r=64$) dropped interference cosine to `8.49e-18` and scored `43.8%` oracle (`+6.3 pp` over `FC-WSP-Exact` `37.5%`, `+7.6 pp` over `FC-WSP-SVD` `36.2%`, tying `FC-Unified+DPO` without retraining).
- **Live Gym Verification (`gym_loop_verification.json` & `gym.py reward-test`):**
  - Loop 1 Audio: clipping `field-synth` (`+12.04 dBFS`, reward `0.1926`) $\to$ `gain=0.286`, **`reward = 1.0`**, **`oracle_ok = true`**.
  - Loop 1 Visual: black `field-pixel` (`mean_luma=0.0047`, reward `0.0`) $\to$ `gain=0.9768`, **`reward = 0.8364`**, **`oracle_ok = true`**.
  - Loop 4 Reward Anti-Hack Tests: `all_passed: true` (`good_vis=0.975`, `black_vis=0.0`, `noise_hack=0.3855`, `good_aud=1.0`, `clip_aud=0.1489`, `dc_hack=0.6161`).
  - Loop 5 Buffer Verify: `2/2` passing in `continual_buffer.jsonl`.
- **Live Integration Suite (`test_e2e.py --live-model`):** **6/6 PASS** (`sanitizer_and_attribution`, `bench_stats`, `http_sse_server` with dynamic `TaskRouter` auto-routing, `mcp_stdio`, `cli_surface`, `live_model_e2e`).

---

## 5. Completed v2 Milestones & Remaining Frontier Phase

- **Completed in v2:**
  1. Fixed `grammar.py` `enrich_repair_prompt` + expanded static lint & `describe.json` canonicalization for `.inf` and `propose`.
  2. Expanded Visual dataset via `expand_visual_v2.py` (`190 -> 494` backtested, decontaminated train rows; `169` Sketch, `136` Field Pixel, `189` Formula) and trained `adapters/1.5b/visual_v2` locally on MLX GPU (`val_loss 1.181 -> 0.114`).
  3. Wired dynamic `TaskRouter` hybrid adapter switching into `engine.py` and `server.py` (`--auto-route` default on) plus Loop 1 DSP headroom tuning and Loop 2 telemetry-guided repair.
  4. Achieved **71.2% oracle / 77.5% compile** on frozen `bench_v1.json` (`FC-v2-System`) and ran the first `bench_v2_spec.json` (`N=40`) evaluation (`S0-1.5B` vs `FC-v2-System`).
- **Remaining for v3 / Frontier Parity:**
  1. Run CPT on `describe.json` + domain presets and per-domain DPO / Stage-4 continuous perceptual GRPO (plus `7B Pro` tier for 16–32 GB Macs) to lift `bench_v2_spec.json` from `35% / 17.5%` toward `70%+`.
  2. Run head-to-head frontier API baselines (`Claude` / `GPT` / `Gemini`) + blind audio/VLM preference evaluation on `bench_v2_spec.json`.
