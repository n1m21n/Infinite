# Field Coder v1 → v2: Architecture, Training Standards, & Commercial Benchmark Report

**Attribution:** Infinite, by Naman Soni (n1m21n), https://infinitedevices.org  
**Repo Worktree:** `worktrees/field-coder` (`feature/field-coder`, Commit `6da90ecd534d0741a285f4c35dfc9651725acde8`)  
**Date:** 2026-11-26

---

## 1. Executive Scorecard (`bench_v1.json`, $N = 80$ Frozen Held-Out Tasks)

Every benchmark arm ran sequentially on an Apple Silicon M2 (8 GB Unified Memory) with deterministic Infinite compiler and media-render oracles (`--validate`, `--cli code check`, `--frame`, `--audio-summary`). No LLM-as-a-judge was used.

| Rank | Variant | Compile Pass@1 | Oracle Pass@1 | Sound | Visual | 3D | Graph | Median Total (TTFT) | Peak RSS |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | **`FC-v2-System`** | **77.5%** (`62/80`) | **71.2%** (`57/80`) | 95% / **90%** | **80% / 60%** | **70% / 70%** | 65% / **65%** | 8,028 ms (**189 ms**) | 1,087 MB |
| 2 | `FC-Hybrid-System` | 63.7% (`51/80`) | 58.8% (`47/80`) | 90% / 80% | 45% / 40% | **70% / 70%** | 50% / 45% | 8,491 ms (248 ms) | 1,098 MB |
| 3 | `FC-Domain-System` | 68.8% (`55/80`) | 55.0% (`44/80`) | **100%** / 75% | 35% / 30% | **70% / 70%** | 70% / 45% | 7,622 ms (403 ms) | 1,122 MB |
| 4 | `FC-Domain` | 63.7% (`51/80`) | 53.8% (`43/80`) | 90% / 70% | 35% / 30% | **70% / 70%** | 60% / 45% | 5,330 ms (484 ms) | 1,127 MB |
| 5 | `FC-System-1.5B` | 62.5% (`50/80`) | 45.0% (`36/80`) | 65% / 50% | 55% / 35% | 60% / 35% | 70% / 60% | 11,168 ms (228 ms) | 453 MB |
| 6 | `FC-Unified+DPO` | 63.7% (`51/80`) | 43.8% (`35/80`) | 55% / 40% | **80%** / 45% | 45% / 30% | **75%** / 60% | 4,428 ms (220 ms) | 670 MB |
| 7 | `FC-WSP-Ortho` ($r=64$) | 51.2% (`41/80`) | 43.8% (`35/80`) | 65% / 60% | 40% / 25% | 60% / 55% | 40% / 35% | 6,581 ms (549 ms) | 479 MB |
| 8 | `FC-WSP-Exact` ($r=128$) | 51.2% (`41/80`) | 37.5% (`30/80`) | 65% / 55% | 30% / 20% | 60% / 40% | 50% / 35% | 4,770 ms (521 ms) | 1,065 MB |
| 9 | `FC-WSP-SVD` ($r=64$) | 50.0% (`40/80`) | 36.2% (`29/80`) | 60% / 50% | 30% / 20% | 60% / 40% | 50% / 35% | 4,450 ms (258 ms) | 1,120 MB |
| 10 | `FC-WSP-TIES` ($r=64$) | 46.2% (`37/80`) | 31.2% (`25/80`) | 65% / 50% | 25% / 5% | 55% / 35% | 40% / 35% | 5,612 ms (524 ms) | 668 MB |
| 11 | `FC-System-0.8B` | 38.8% (`31/80`) | 27.5% (`22/80`) | 40% / 30% | 35% / 15% | 45% / 45% | 35% / 20% | 6,763 ms (120 ms) | 1,002 MB |
| 12 | `S0-1.5B` (base) | 17.5% (`14/80`) | 12.5% (`10/80`) | 50% / 35% | 0% / 0% | 20% / 15% | 0% / 0% | 3,823 ms (150 ms) | 430 MB |
| 13 | `S0-0.8B` (base) | 11.2% (`9/80`) | 11.2% (`9/80`) | 30% / 30% | 0% / 0% | 10% / 10% | 5% / 5% | 3,202 ms (94 ms) | 617 MB |
| 14 | `S0-1.5B+Docs` (RAG) | 7.5% (`6/80`) | 7.5% (`6/80`) | 5% / 5% | 5% / 5% | 5% / 5% | 15% / 15% | 4,110 ms (175 ms) | 362 MB |

### Live Engineering Verifications Completed
- **Live End-to-End Integration (`test_e2e.py --live-model`, 6/6 PASS):** Real MLX generation + Infinite headless compiler validation across CLI `code`, `patch` (with `patch-layout.py` & `grammar.py` canonicalization), `edit` (`propose` JSON), `iterate`, `fix`, OpenAI SSE server (`/v1/chat/completions`, `/v1/field-coder/execute`), and stdio JSON-RPC 2.0 MCP server.
- **Engine-as-a-Gym Live Loops (`gym_loop_verification.json`):**
  - Loop 1 Audio repaired clipping `field-synth` (`+12.04 dBFS`, reward `0.1926`) to **`reward = 1.0`** (`gain=0.286`, `oracle_ok=true`) in 7 engine calls.
  - Loop 1 Visual repaired black `field-pixel` (`mean_luma=0.0047`, reward `0.0`) to **`reward = 0.8364`** (`gain=0.9768`, `oracle_ok=true`) in 7 engine calls.
  - Loop 4 Anti-Hacking unit suite passed (`0.0` black, `0.3855` white-noise hack, `0.1489` clipping, `0.6161` DC wall vs `0.975`/`1.0` clean art).
  - Loop 5 pushed verified wins to `continual_buffer.jsonl` with `2/2` oracle re-verification pass.

---

## 2. Eight-Pillar Technical Upgrade Blueprint (v1 → v2)

### Pillar 1 — Architecture & Local Runtime
- **What v1 proved:** Single shared `Qwen2.5-Coder-1.5B-Instruct-4bit` (`~950 MB`) + hot-swappable `140 MB` domain LoRAs beats both `0.8B` (`27.5%`) and monolithic unrouted weights, keeping peak RSS under `1.13 GB` on 8 GB Macs while preserving `~220–484 ms` TTFT via prefix KV caching.
- **Critical bug discovered:** Running `mlx_lm.fuse` directly onto an already-4-bit quantized checkpoint re-quantizes weights and collapses output quality into repetition loops. **Standard:** Ship exact HF 4-bit base + un-fused `Float32` LoRA adapter packs (or fuse in `BF16` prior to single-pass 4-bit AWQ/MLX quantization).
- **Thread-safe Metal Server:** Serializing all MLX calls onto a dedicated single-thread worker executor inside `FieldCoderEngine` guarantees zero `Stream(cpu, 0)` crashes under concurrent HTTP/SSE requests.
- **v2 Upgrade:** Introduce a **3-tier product matrix**: `0.8B Lite` (~500 MB, real-time inline completion), `1.5B Standard` (~1.1 GB, bundled desktop companion), and `7B Pro / Studio` (~4.2 GB on 16–32 GB Macs for zero-shot multi-node 3D/DSP reasoning).

### Pillar 2 — Continued Pre-Training (CPT)
- **Gap in v1:** `Qwen2.5-Coder` knows GLSL/JS/Python idioms so strongly that zero-shot prompts leak `@P` (Houdini), `gl_FragColor`, `atan()`, and `THREE.*`.
- **v2 CPT Standard:** Run a lightweight mid-training / CPT phase (5M–15M tokens, cosine LR `2e-5`, mix `70%` Infinite corpus + `30%` general C++/GLSL/DSP replay to prevent catastrophic forgetting) over:
  - Full `describe.json` (all 380 node specs, port types, parameter ranges),
  - Every validated `.inf`, `.field`, `.sketch.js`, `.sketch3d.js`, `.glsl` preset in `tools/universe/`, `examples/`, and `templates/`,
  - Core DSP/shader math primers (antialiasing PolyBLEP, SVF filters, SDF booleans, quaternions).

### Pillar 3 — Post-Training Pipeline (SFT → DPO → Graded Perceptual GRPO)
- **Why `FC-Unified+DPO` helped Visual/Graph while `FC-Domain` won Sound/3D:** Domain SFT preserved specialized DSP/3D precision (`Sound 90%/70%`, `3D 70%/70%`), whereas DPO sharply boosted Visual (`35% -> 80%` compile) and Graph (`60% -> 75%` compile).
- **v2 Standard:** Train DPO and Stage-4 **Graded Perceptual GRPO** (`train_local_mlx.py` + `oracles.compute_perceptual_reward`) **both per-domain and unified**, replacing binary `0/1` compile reward with continuous:
  $$R = 0.35 R_{\text{compile}} + 0.25 R_{\text{media}} + 0.20 R_{\text{dynamics/detail}} + 0.20 R_{\text{headroom/motion}} - 0.40 R_{\text{clip/black}} - 0.30 R_{\text{hack}}$$

### Pillar 4 — Continual Learning Without Catastrophic Forgetting
- Implemented in `tools/field-coder/continual.py` + `gym.py` Loop 5: every verified fix, Loop 1 parameter improvement, or user-accepted generation appends deduplicated SHA-256 tuples to `continual_buffer.jsonl`, re-verifies deterministically via Infinite's headless binary, trains a small incremental delta adapter (`rank=16`), and grafts it into the orthogonal complement of existing weights via `wsp.compose_ortho`.

### Pillar 5 — Weight-Space Programming (WSP) Algebra
- **Verified theorem-to-practice result:** Cross-domain adapters occupy low-interference subspaces (`cos in [0.056, 0.148]`).
  1. Convex scaling ($\sum w_i = 1$) prevents residual saturation (`0% -> 62.5%` on `dev_v1`).
  2. Eckart–Young QR-SVD at $r=64$ retains `99.98%` energy (`compose_svd`) while halving adapter FLOPs.
  3. **Gram-Schmidt Orthogonal Projection (`compose_ortho`) is strictly superior to SVD and TIES:** cuts cross-domain cosine from `0.0958 -> 8.49e-18` and lifts single-shot merged oracle accuracy by **+7.6 pp over `compose_svd`** (`43.8%` vs `36.2%`).

### Pillar 6 — Syntax, Schema, & Grammar Guardrails
- Implemented in `tools/field-coder/grammar.py`: zero-latency static checks catch delimiter mismatches, Houdini `@P` leaks, `gl_FragColor`, `atan()`/`hsl()`, invalid `.inf` headers/wire slots, and wrong node categories (`Effects Reverb` -> `AudioEffects Reverb`) against Infinite's live 380-node `describe.json`.
- **Dual-role enforcement:** Enriches closed-loop LLM repair prompts with exact valid schema hints, and in CLI production mode (`fc.py`), deterministically projects `.inf` node categories, `Oscillator`/`Field Synth` disambiguation, and `aud`/`cable`/`note`/`geo` wire kinds to make `field-coder patch` pass live E2E checks cleanly.

### Pillar 7 — Creative Reasoning & Self-Critique (`<think>` + Loop 2 & Loop 3)
- Enable dual-mode generation in `v2`: fast `no-think` (`< 2 s`) for interactive inline completion + optional `creative_plan` / telemetry self-critique (`gym.py` Loop 2 + `engine.py` `telemetry_refine`) where the model inspects rendered luminance, range, motion diff, RMS dBFS, and peak headroom to elevate flat or harsh drafts into expressive audiovisual works.

### Pillar 8 — Training Data Engineering (`v1` Audit → `v2` Engine-as-a-Gym)
- **`v1` audit findings (`data_card.json`):** `1,503` SFT rows (`3d` converged to `val_loss=0.0015` — sign of narrow synthetic templates; `visual` only had `190` SFT rows, limiting `FC-Domain` visual to `35%/30%`).
- **`v2` 5k–10k target recipe:** Combine `gym.py` Loop 1 (`(bad_params -> telemetry -> tuned_params)`), Loop 2 (`v1 -> telemetry -> critique -> v2`), Loop 3 (`tools/universe/` + rendered `.png`/`.wav` distilled through multimodal frontier critic), and expand `visual` (`field-pixel`, `sketch`, `formula`, `shadertoy`) from `190 -> 1,500+` backtested diverse examples.

---

## 3. Commercial Assessment & Industry Marketing Benchmarks

### What Top AI Labs & Developer Tools Lead With
| Company / Product | Flagship Claim Pattern | Primary Metric & Trust Signal | Infinite Field Coder Comparison & Lesson |
|---|---|---|---|
| **Anthropic (Claude Sonnet/Opus)** | *Agentic coding + tool use* | **SWE-bench Verified**, Terminal-Bench, transparent scaffolding disclosure | **Lesson:** Frontier models market *verified agentic loops*, not raw zero-shot tokens. Lead Infinite marketing with **headless closed-loop compile + audio/render oracle pass rate**, never cherry-picked prompts. |
| **OpenAI (GPT-4.5 / Codex / o-series)** | *Verifiable reasoning + test-time compute* | LiveCodeBench, SWE-bench, pass@1 vs consensus/search | **Lesson:** Publish clear curves showing `single-shot` vs `closed-loop repair` vs `Gym Loop 1` parameter tuning. |
| **Cursor (Tab / Composer)** | *Latency + workflow integration* | Sub-200 ms TTFT, diff-apply acceptance rate, edits-per-second | **Commercial Fit (corrected 2026-11-27):** TTFT is `94–220 ms`, but the user waits for a verified change, and that takes **`8.1 s` median / `26 s` p90** for `FC-v2-System`, slower than the untuned base (`3.9 s`). Do not market speed until time-to-verified-change beats a frontier-alone baseline (see REVIEW_2026-11-27.md). |
| **Qwen / DeepSeek / Mistral (Codestral)** | *Open weights + fill-in-the-middle + permissiveness* | HumanEval / EvalPlus / BigCodeBench, exact tok/s & VRAM footprint table | **Commercial Fit:** Publish a full **Efficiency Frontier** table (`Oracle Pass@1` vs `Peak RAM MB` vs `TTFT ms`) showing how a `1.5B` 4-bit adapter jumps **4.4x** (`12.5% -> 55.0%`) at `< 1.15 GB` RAM. |
| **Adobe / Ableton / TouchDesigner Ecosystem** | *Artist workflow control without slop* | Deterministic non-destructive edits (`propose` JSON ops), zero audio clipping, controllable `param float` knobs | **Infinite's Moat:** Unlike generic chat LLMs or diffusion audio/video generators that output uneditable flat stems, Field Coder authors **live, deterministic, real-time procedural patches & GPU/DSP code** that expose playable knobs and pass real audio/render checks. |

### Honest Commercial Readiness Today (November 2026)

| Claim Area | Allowed Today (`v1`) | Required Before Marketing Claim (`v2`) |
|---|---|---|
| **Compiler-Verified Local Copilot** | **Yes:** `+42.5 pp` over base (`55.0%` vs `12.5%`, $p=1.95\times 10^{-8}$), `100%` compile on Sound (`75%` oracle), `70%` Sound/3D oracle, `< 2 GB` RAM, offline MLX SSE + MCP. | Expand Visual (`35% -> >=75%`) & Graph (`45% -> >=70%`) oracle pass rates. |
| **Weight-Space Programming Innovation** | **Yes:** Verified `Float64` proofs (`1e-16`), `99.98%` rank-64 SVD retention, `compose_ortho` cuts collision cosine to `8.49e-18` (`+7.6 pp` over SVD). | Train Domain-specific DPO & GRPO to let composed models beat single-domain routing on hybrid audio-reactive 3D tasks. |
| **"Beats Frontier Models on Infinite"** | **NO — Do not claim yet.** We measured a **4.4x** win over `Qwen2.5-Coder-1.5B` base, not against Claude/GPT/Gemini APIs. | Execute Stage 4 **`bench_v2_spec.json`** (`N=40` harder creative tasks) head-to-head against frontier models + blind audio/VLM preference eval. |

### Recommended Commercial Go-To-Market Packaging
1. **Default Desktop Copilot (`Infinite 1.5B Field Coder`):** Bundled `Qwen2.5-Coder-1.5B-Instruct-4bit` + Weight-Space modular adapters (`sound`, `visual`, `3d`, `graph`, `unified-dpo`) wired to Infinite's resident OpenAI/MCP daemon and `grammar.py` guard — **zero cloud cost, offline, `< 1.2 GB` RAM**.
2. **Pro Hybrid Architecture (`Local Fast + Optional Cloud Critic`):** Use Local `1.5B` for instant `propose` graph wiring, Loop 1 parameter hill-climbing, and syntax-verified code tweaks, escalating only initial open-ended `sketch3d`/`field-pixel` hero architectures to a `7B Pro` local tier or Loop 3 cloud critic while automatically distilling every verified win back into Local via Loop 5 continual grafting.
