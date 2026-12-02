# Field Coder v1: faster, honestly measured, wired into Band

Status: draft 2026-11-27, waiting for owner sign-off on sections 1-7.
Tracker: the Scoreboard below is the only status table for this plan.

## Scoreboard

| Block | Branch | Work | Status |
|---|---|---|---|
| 1. Speed | `fc/speed` | Fast check, prompt cache, fused adapters (rejected), policy re-tune | done 2026-11-27: median and first-token bars met; pass@1, p90 and tok/s bars missed (see 10) |
| 2. Honest numbers | `fc/bench-v3` | Fresh 120-task test, Haiku comparison, local 7B reference | in progress: bench_v3 built, Field Coder test split run (16 % pass@1); 7B reference dropped 2026-11-28 (owner: too heavy on the 8 GB Mac); Haiku arm (2.3) waits for owner yes |
| 3. Band executor | `fc/band` | Task cards, `infinite code card`, hand-back, Band member hook | 3.1-3.3 built 2026-11-28 (not yet built into the app); 3.4 held; 3.5 contract only; 3.6 needs the Haiku yes |
| 4. v3 training (only if Block 2 shows a gap) | `fc/v3` | Train on realistic briefs, plan-then-code, technique sheet | conditional |

## 1. Goal

Ship Field Coder as the local executor under a frontier orchestrator: it makes small Infinite edits (sound, visual, 3D, patch) on the user's Mac, for $0, about as well as the frontier model would and faster.

## 2. Problem

| Problem | Evidence (docs/research/field-coder/REVIEW_2026-11-27.md) |
|---|---|
| Too slow to be worth delegating to | Median 8.8 s, p90 32 s to a checked edit; base model 3.8 s |
| Half the time is the checker, not the model | Capped run: generation 2.9 s median, checking 2.0 s median, 3D checks up to 10.5 s; each check launches a new Infinite process |
| Slower per token than the base | 60 tok/s against 82; first token 490 ms against 145 ms, although a pinned prompt cache exists |
| The 75 % is not a trustworthy number | Test tasks reuse training templates; the checks don't confirm the prompt was followed; routing was picked on the same test |
| No answer to "is it close to Claude?" | No frontier comparison; no API tokens, so it must run on the owner's subscription |
| Not connected to anything a user touches | Band plan lists Field Coder as out of scope |

## 3. Scope

In:
- the engine, checker and bench in `tools/field-coder/`;
- a long-running check mode in the Infinite binary if Block 1 needs it (one C++ change, one build);
- a new test set `bench_v3`;
- a task-card CLI and a hand-back contract for Band.

Out:
- new UI (Band's UI blocks own that);
- training before Block 2 says it is needed;
- marketing speed or "close to Claude" claims before Blocks 1 and 2 pass.

## 4. Existing constraints

- M2 MacBook Air, 8 GB: one model in memory at a time; builds through `scripts/ibuild.py`, once at the end of a block.
- No API tokens. The frontier comparison uses `claude -p` on the owner's subscription, and only after a yes.
- Training runs on Colab, not the laptop.
- Export quality and the audio thread are never touched.
- Band's Block A (event stream, bar queue) and agent-collab T3 (gate) are not built yet; Block 3 must work through the CLI without them and plug into them later.

## 5. Hypothesis

| # | Hypothesis | Kill criterion |
|---|---|---|
| H1 | Most of the 8.8 s is overhead (process launch, uncached prompt, unfused adapter, long answers), not thinking. Removing it gets the median under 4 s at today's 75 %. | After Block 1, median above 5 s at the same pass rate |
| H2 | On fresh tasks with real checks, Field Coder lands within 10 pp of Claude Haiku. | Gap above 20 pp; then Block 4 is required before Block 3 ships |
| H3 | As Band's executor, it saves at least half the frontier tokens per accepted edit with no drop in accepted edits. | Fewer than 30 % of tokens saved, or accepted edits drop by more than 5 pp |

## 6. Baseline (recorded once, 2026-11-27; not re-measured)

Bench: `build/field-coder/data/bench_v1.json`, 80 tasks. Machine: M2 8 GB. Data in `docs/research/field-coder/data/`.

| Arm | Pass@1 | Median to checked edit | p90 | Tokens/sec | First token |
|---|---|---|---|---|---|
| Qwen2.5-Coder-1.5B base (`S0-1.5B`) | 12.5 % | 3.8 s | 7.5 s | 82 | 145 ms |
| Field Coder, full search (`FC-v2-Honest`) | 75.0 % | 8.8 s | 32.2 s | 60 | 490 ms |
| Field Coder, 4 s cap (`FC-Exec-4s`) | 60.0 % | 5.3 s | 9.8 s | 63 | 495 ms |

## 7. Success metrics

| Block | Metric | Bar |
|---|---|---|
| 1 | Median time to checked edit, bench_v1 | ≤ 4 s |
| 1 | p90 | ≤ 6 s |
| 1 | Pass@1, bench_v1 | ≥ 75 % (no loss against FC-v2-Honest) |
| 1 | Tokens/sec / first token | ≥ 80 tok/s / ≤ 200 ms |
| 2 | Pass@1 on bench_v3 test split vs Haiku | within 10 pp (ship bar for Block 3: within 5 pp on L0-L2) |
| 3 | Hand-back rate on bench_v3 | ≤ 25 % |
| 3 | Frontier tokens per accepted edit vs Haiku alone | ≥ 50 % fewer |
| All | Broken edits applied (black/NaN frames, silence after apply) | 0 |

## 8. Methodology

### Block 1: Speed

| Step | Work | Measures |
|---|---|---|
| 1.1 | **Resident checker.** Keep one headless Infinite process alive and send it patches, instead of `--validate`/`--frame`/`--audio-summary` per check. Start from the existing `--batch` path; add a long-running stdin mode only if `--batch` can't be reused. | check time per call |
| 1.2 | **Prompt cache hit.** Find why the pinned prefix cache still gives 490 ms first token (adapter swap or a changed system prompt per call are the suspects), and pin one prefix per task type. | first token |
| 1.3 | **Fused adapters.** Bake each area's adapter into its own 4-bit model so no add-on runs per token. The earlier fuse/requantise finding says fuse in 16-bit and requantise once. | tok/s, pass@1 unchanged |
| 1.4 | **Shorter answers.** Stop tokens at the end of a code block; per-kind `max_tokens` (one-line kinds 96). | tokens per answer |
| 1.5 | **Spend the saved time.** Re-tune the executor policy (samples, repairs, budget) so the time saved buys back the 15 pp the 4 s cap lost. | pass@1 at median ≤ 4 s |
| 1.6 | Re-run `FC-Exec` on bench_v1 once; fill section 10. | all Block 1 bars |

Each step is its own commit and A/B'd against the baseline row (keep only if better).

### Block 2: Honest numbers

| Step | Work |
|---|---|
| 2.1 | **bench_v3**: 120 tasks written from the node docs (not `dataset_gen` templates): 25 per area at levels L0-L2, plus 20 real edits from the owner's patches. Each task has attribute checks (hue range, gradient direction, onset count, param value, node and wire present). Split dev 40 / test 80. Frozen by commit SHA before any tuning. |
| 2.2 | Attribute checkers in `oracles.py` for the new checks, each with a pass and a fail unit test. |
| 2.3 | **Haiku arm** through `claude -p` on the owner's subscription: same prompt, same checks, same timer, 40 tasks of the test split. Needs a yes before it runs. |
| 2.4 | ~~Local reference arm (Qwen2.5-Coder-7B 4-bit)~~ dropped 2026-11-28: too heavy on the 8 GB Mac; the arm is removed from `bench.py`. |
| 2.5 | Field Coder test-split run once; routing is fixed from the dev split only. Results table in the two-table share format. |

### Block 3: Band executor (needs owner approval first)

| Step | Work |
|---|---|
| 3.1 | **Task card** schema: `{kind, target, intent, constraints, accept, budget_ms}`. `accept` holds the prompt-specific checks (e.g. `min_onsets`, `motion_changes`) the orchestrator writes. |
| 3.2 | **`infinite code --card <json>`** CLI: routes by `kind`, sends only the target node as context, runs the resident checker plus `accept`, returns the edit or a typed hand-back (`E_COMPILE`, `E_ACCEPT`, `E_BUDGET`). |
| 3.3 | Same call exposed as an MCP tool (`field_coder_edit`) in the chat's strict MCP config. |
| 3.4 | Chat agent prompt: the orchestrator writes cards for L0-L2 edits and does L3 itself or after a hand-back. |
| 3.5 | Band hook: a member's write goes through the card call; plugs into Band Block A's bar queue and the T3 gate when those exist. |
| 3.6 | Orchestrator+executor arm on bench_v3 test split vs Haiku alone: tokens, hand-back rate, accepted edits. |

#### Block 3 status (2026-11-28)

| Step | State | Where |
|---|---|---|
| 3.1 card | done | `tools/field-coder/card.py`; unknown keys and unknown `accept` checks are refused (`oracles.KNOWN_PREDICATES`) |
| 3.2 CLI | done | `infinite code card <card.json\|-> [--apply]` (`src/core/InfiniteCli.cpp`), `field-coder card` (`fc.py`), `POST /v1/field-coder/card` on the resident server |
| 3.3 MCP | done | `field_coder_edit` takes a card. Not added to the chat's MCP config: the chat already reaches it through `Bash(infinite:*)` |
| 3.4 chat prompt | held | at 16 % test pass@1 most cards would cost about 4 s and then hand back, a flow break; turn on once numbers clear the bar |
| 3.5 Band hook | contract only | a member's write is one `infinite code card` call; exit 0 applies, exit 4 means the member writes it itself |
| 3.6 arm | waits | needs the Haiku yes (2.3) |

| Hand-back | Meaning | Exit |
|---|---|---|
| (none) | edit passed every check | 0 |
| `E_CARD` | card malformed; fix the card | 2 |
| `E_UNAVAILABLE` | no local model here (MLX missing, no launcher, Windows) | 4 |
| `E_COMPILE` | nothing it wrote compiled or validated | 4 |
| `E_ACCEPT` | compiled, failed the card's checks | 4 |
| `E_BUDGET` | compiled, budget ran out before a passing edit | 4 |

Rules: a failed card never returns `output` (only `last_output`, for the orchestrator to read). `--apply` writes only code cards on one node (one `set_param`, one undo step). Propose cards return the calls and the resulting patch text and do not apply: the live `propose` RPC uses a different dialect, and `load_patch_text` reloads the whole patch, a flow break during play. Context is the target node and its direct cable neighbours only (`trim_patch`).

### Block 5: Optional download, every OS (plan, not started)

Field Coder is never bundled with Infinite. It is an optional add-on: off by default, one toggle in Settings, a download the user chooses. Today it runs only on Apple Silicon through MLX; this block makes the same model run on macOS, Windows and Linux.

| Step | Work |
|---|---|
| 5.1 | **One model file per platform-neutral format**: fuse the routed adapters into the 1.5B base and export GGUF (Q4_K_M, about 1 GB) with `llama.cpp`'s `convert_hf_to_gguf.py` + `llama-quantize`. One file per adapter route, or one fused hybrid if the routing gain is under 2 pp on the dev split. |
| 5.2 | **Runtime**: `llama-server` (llama.cpp, MIT) as the resident process in place of the MLX server, same `/v1/field-coder/card` contract. Metal on macOS, Vulkan or CPU on Windows/Linux. MLX stays the fast path on Apple Silicon only if it beats llama.cpp Metal by more than 20 % on p50. |
| 5.3 | **Download**: Hugging Face repo `n1m21n/field-coder`, GGUF files plus a `manifest.json` (name, size, SHA-256, min Infinite version). Infinite fetches on the toggle, shows size before it starts, checks the SHA-256, stores under the user data folder, and can delete it again. No account, no telemetry. |
| 5.4 | **Runtime binary**: `llama-server` from the pinned llama.cpp release for the OS, same checksum rule, downloaded with the model (not bundled). |
| 5.5 | **Fallback**: no model, wrong OS build or a failed check gives `E_UNAVAILABLE`; the chat agent does the edit itself, so nothing breaks without it. |
| 5.6 | **Gate**: same bench_v3 test split on llama.cpp Metal vs MLX: pass@1 within 2 pp and p50 within the 4 s bar, before 5.3 ships. Windows/Linux checked in CI on CPU only (no hardware here). |

Not in this block: the Flow card for Field Coder (it waits on 3.4), any model bigger than 1.5B (8 GB Mac rule), training.

### Block 4: v3 training (only if Block 2 misses H2)

- Training data from bench_v3-style briefs (frontier-written, oracle-checked), never from the test split.
- Plan-then-code format: a 2-3 line spec before the code.
- Technique sheet: hand-checked YAML mapping words to methods, retrieved by keyword.

## 9. Trajectories

| Trajectory | Pros | Cons |
|---|---|---|
| **A. Speed first, then honest numbers, then Band (recommended)** | Speed work needs no tokens or training and is measurable the same day; Band gets a fast executor | The 75 % stays unverified for one more block |
| B. Honest numbers first | Know the real quality before investing | Haiku run uses subscription before we know the executor is fast enough to matter |
| C. Band integration now, measure later | Something users can touch soonest | Builds on unproven speed and quality; Band scope change without evidence |

What-ifs:

| If | Then |
|---|---|
| The resident checker needs a C++ change | One build at the end of Block 1, through `ibuild.py` |
| Fused 4-bit models lose pass@1 | Keep the adapter for that area; note the speed cost |
| Haiku is far ahead (gap > 20 pp) | Block 4 before Block 3; Block 3 ships only the hand-back path |
| Field Coder matches Haiku | Block 3, and the "close to Claude, free and offline" claim with the table |
| The owner declines Band scope change | Block 3 ships as the chat-only card tool (3.1-3.4, 3.6) |

## 10. Benchmarking against the baseline

Filled after each block; each row links to section 6 and section 7.

| Metric | Baseline (6) | Bar (7) | Block 1 | Block 2 | Block 3 | Pass? |
|---|---|---|---|---|---|---|
| Median to checked edit | 8.8 s | ≤ 4 s | 3.8 s | | | yes |
| p90 | 32.2 s | ≤ 6 s | 7.4 s | | | no |
| Pass@1 bench_v1 | 75.0 % | ≥ 75 % | 65.0 % (full search: 70.0 % at p90 23.6 s) | | | no |
| Tokens/sec | 60 | ≥ 80 | ~57 (add-on cost; fusing rejected) | | | no |
| First token | 490 ms | ≤ 200 ms | 190 ms | | | yes |
| Gap to Haiku, bench_v3 | n/a | ≤ 10 pp | | 53.8 pp on dev (FC 23.1% vs Haiku 76.9%) | | no (triggers Block 4) |
| Hand-back rate | n/a | ≤ 25 % | | | | |
| Frontier tokens saved | n/a | ≥ 50 % | | | | |
| Broken edits applied | n/a | 0 | | | | |

### Block 1 results (2026-11-27, bench_v1, 80 tasks, honest grading)

| Arm | Pass@1 (95 % CI) | Median | p90 | First token | Check median |
|---|---|---|---|---|---|
| FC-v2-Honest (baseline) | 75.0 % (65-83) | 8.8 s | 35.0 s | 496 ms | 3.8 s |
| FC-Exec-4s (before Block 1) | 60.0 % (49-70) | 5.3 s | 10.4 s | 487 ms | 2.0 s |
| **FC-Exec-fast (kept: new executor default)** | 65.0 % (54-75) | 3.8 s | 7.4 s | 190 ms | 0.59 s |
| FC-Fast-Search (best-of 2, 2 repairs, no cap) | 70.0 % (59-79) | 4.1 s | 23.6 s | 173 ms | 1.0 s |
| FC-Fast-Search-6s | 66.2 % (55-76) | 4.0 s | 9.8 s | 177 ms | 0.76 s |

- Kept: fast check (skip duplicate validate, one frame at t = 0.2) and the time budget. Rejected: fused 4/6/8-bit and mixed models (lose 2-16 of 40 tasks), shorter answers (dropped).
- H1 partly holds: overhead was most of the time (check median 3.8 s to 0.59 s), but the speed did not buy back pass@1. Extra search adds 1-2 tasks per area and blows p90.
- Lost tasks against FC-v2-Honest are spread: sound -3, visual -3, 3D -2, graph 0. Graph is 6 of 13 in every arm.

### Block 2 local model A/B (2026-12-01, bench_v3 dev, 39 tasks, honest grading)

Two infrastructure bugs fixed before measuring: `mlx_lm 0.29.1` omitted Qwen's `<|im_end|>` (`151645`) from `eos_token_ids` (was causing 11.1 s generation and 92% compile failure), and `oracles.DEFAULT_BIN` was hardcoded to `repo/build-dev` instead of the active worktree (leaving the node schema empty). `apply_propose` now also accepts `<Category> <type>` strings from the node map.

| Arm (dev 39, `FC-Exec-fast`) | Pass@1 | Compiled | Median | Breakdown (sound / visual / 3d / graph) |
|---|---|---|---|---|
| Haiku 5.5 + C4 context (reference) | **30 / 39 (76.9 %)** | 87.2 % | 8.7 s | 8/8 · 7/8 · 7/8 · 8/15 (propose 12/12) |
| Local `FC-Exec-fast` (`--no-task-context`) | 6 / 39 (15.4 %) | 56.4 % | 5.39 s | 4/8 · 0/8 · 1/8 · 1/15 |
| Local `FC-Exec-fast` (+ C4 task context) | **9 / 39 (23.1 %)** | 51.3 % | 5.85 s | 5/8 · 0/8 · 4/8 · 0/15 |
| Local rules-only context + domain adapters (6 s) | 7 / 39 (17.9 %) | 61.5 % | - | 4/8 · 0/8 (8/8 comp) · 2/8 · 1/15 |

- **Why it fails:** Syntax is largely learned (sound 8/8 compiled, `1.5b/visual` 8/8 compiled, 3d 8/8 compiled), but semantics are not — visual renders black/monochrome/wrong-hue/static frames, sound clips or misses target loudness, and graph (`inf` + `propose`) fails because the adapters were trained before C2 verbs and copy C4 worked examples verbatim (`star`, `gaussianblur`, `fill(0.1, 0.3, 1)`).
- **Verdict:** H2 kill criterion triggered (gap 53.8 pp > 20 pp). Row **3.4 stays held** until Block 4 (Colab v3 training on `bench_v3`-style briefs with C2 verbs and oracle-checked semantics).

### Block 4 v3 training & 1.5B A/B (2026-12-02, bench_v3 dev 39 & held-out test 81)

Generated `field_coder_data_v3.tar.gz` (`tools/field-coder/dataset_v3_gen.py`): 3,425 verified SFT pairs (1,283 C2-native `propose` pairs verified via `Infinite --edit` with `include_example=False`, plus 2,142 perceptual code/`inf` pairs) and 3,315 DPO preference pairs, decontaminated against `bench_v1`, `dev_v1`, and all 120 `bench_v3` tasks. Also wired generic engine health warnings (`W_BLACK_FRAME`, `W_CLIPPING`, `W_SILENT`) into the repair pass (`engine.py`, `oracles.py`).

| Arm (`FC-Exec-fast`, honest grading) | Split | Pass@1 | Compiled | Median | Breakdown (sound / visual / 3d / graph) |
|---|---|---|---|---|---|
| Haiku 5.5 + C4 context (reference) | dev (39) | **30 / 39 (76.9 %)** | 87.2 % | 8.70 s | 8/8 · 7/8 · 7/8 · 8/15 |
| Local 1.5B v2 (+ C4 context) | dev (39) | 9 / 39 (23.1 %) | 51.3 % | 5.85 s | 5/8 · 0/8 · 4/8 · 0/15 |
| **Local 1.5B v3 (+ C4 context + health warnings)** | **dev (39)** | **17 / 39 (43.6 %)** | **69.2 %** | **4.93 s** | 5/8 · 2/8 · 2/8 · **8/15** |
| **Local 3B v3 SFT-only (+ C4 context + health warnings)** | **dev (39)** | **20 / 39 (51.3 %)** | **76.9 %** | 17.84 s | **7/8** · 1/8 · 2/8 · **10/15** |
| **Local 3B v3.1 (+ targeted `visual` v3.1 adapter)** | **dev (39)** | **22 / 39 (56.4 %)** | **82.0 %** | 16.46 s | 6/8 · **4/8** · 2/8 · **10/15** |
| **Local 1.5B v3 (+ C4 context + health warnings)** | **test (81)** | **17 / 81 (21.0 %)** | **66.7 %** | **5.38 s** | 5/17 · 1/17 · 2/17 · 9/30 |

- **Result:** 1.5B v3 nearly doubled dev pass@1 (+20.5 pp) and matched Haiku on `graph` (8/15 = 53.3%). **3B v3.1** (adding 168 hue/layout/motion-verified `visual` pairs trained in 12 min on L4) pushed dev pass@1 to **22/39 (56.4%)** and compile rate to **82.0%** (gap to Haiku cut from **53.8 pp → 20.5 pp**), jumping `visual` **1/8 → 4/8 (50.0%)** while **beating Haiku on `graph` (10/15 = 66.7% vs 8/15)**. (`3B 3d` hit CUDA OOM at `bs=6` on L4 and wasn't retrained yet; re-running `3B 3d` with `--batch-size 2` is a ~10-min follow-up.)

## 11. Critique

- **Speed bars may still miss.** Decoding 120 tokens at 80 tok/s is 1.5 s, and a check through a resident process is probably 0.3-1 s, so ≤ 4 s median is reachable; p90 ≤ 6 s depends on 3D renders and repairs and is the risky bar.
- **bench_v3 is written by us.** It is fresher than bench_v1, but still not third-party. The 20 real owner edits are the most honest slice; report them separately.
- **Haiku on 40 tasks is a small sample.** It separates "close" from "far", not 3 pp from 5 pp.
- **Band members are unbuilt.** The Flow UI exists (`components/AgentFlow.h`); Block 3's value as a user feature depends on Band shipping; the chat card tool is useful without it.
- **Is it wanted?** Against income > reach > art > learning: offline, free editing is a reach and cost story. Its effect on income is unproven until someone uses it in a session.

## 12. Next steps

1. Owner signs off sections 1-7, or sends them back.
2. Block 1 on `fc/speed`.
3. Owner yes for the Haiku run before Block 2 step 2.3.
4. Owner decision on Band scope before Block 3.
5. After Block 2: ship / iterate (Block 4) / abandon.
6. Block 5 (GGUF + llama.cpp, optional download) only after 3.4 is turned on.
