# Next session: feature/ai-engine (written 2026-12-01)

Worktree: `/Users/namansoni/Infinite/worktrees/ai-engine`, branch `feature/ai-engine`. Nothing pushed (waiting for owner OK).

## Where the four fronts stand

| Front | Status | Evidence / Commit |
|---|---|---|
| **1. Field Coder** | **Block 4 1.5B v3 done; 3B training on Colab** | `1.5B v3` (`field_coder_data_v3.tar.gz`, 3,425 SFT + 3,315 DPO, health-warning repair pass): `bench_v3` dev **9/39 (23.1%) → 17/39 (43.6%)** (+20.5 pp; `graph` **0/15 → 8/15**, matching Haiku), held-out test **17/81 (21.0%, 66.7% compiled)**. `Qwen2.5-Coder-3B-Instruct` (`--use-4bit`) actively training on Colab. |
| **2. Headless engine** | **Green & hardened** | `2e79f9c2`: empty-patch `--edit`, same-batch live `disconnect`, same-batch `mod`/`expr` via pre-probing added types, authored `.inf` `id` lookup (`GraphNode::patchId`), nested `BatchIds()` fix for `place`/`camera`/`light`. `RPCBATCHTEST OK`, full `headless_smoke.sh` (with 3 new regression checks) exit 0, `0/255` round-trip frame diff. |
| **3. 2D View** | **Green; M3 passes** | `2a0c8252`: M3 dropped **4.56 → 3.78 ms** (< 4.0 ms budget) via CPU affine `uArea`, Normal/transparent fast-path, and zero-copy `mOut` swap. Full `VIEW2DTEST OK` (M3b 0.000000, M3c 0.000977, M4 1.71 ms / p95 2.63 ms, M5 pass, Block 7 leftovers verified). |
| **4. 3D engine & Blender parity** | **Closed out** | `internal/plans/3d-view/parity-map.tsv`: **471 done, 624 out, 0 unresolved** (3 stale Metal RT rows moved to `done`, 24 stale EEVEE reasons refreshed). Side-by-side **Infinite vs Blender 5.2.3 LTS (EEVEE)** A/B renders (`materials`, `shadows`, `glass`) verified visually. R1 (3.6x/3.1x/2.0x) and R3 soak (p50 25.8 ms, flat 959 MB) pass. |

## What to do next

1. **Field Coder Block 4 (v3 dataset + Colab training, 1.5B + 3B-4bit):**
   - **Quick local win (~15 min):** Feed generic engine health warnings (`W_BLACK_FRAME`, `W_CLIPPING`, `W_SILENT` — no task predicates) into the 1 repair pass in `engine.py` and re-measure on dev.
   - **C2-native graph dataset (~3,000 pairs):** Build `(start_patch + C4 live_state + C4 node_map + ask) -> C2 JSON call array` from real patches (patch universe + library templates), verified end-to-end with headless `Infinite --edit` + `--frame` / `--audio-summary`. No fixed worked example in training prompts so the model stops copying `gaussianblur`/`star`.
   - **Perceptual visual/3D/sound SFT + DPO (~2,500 pairs):** Diverse briefs disjoint from `bench_v3` test; passing outputs go to SFT, compiled-but-failed outputs (black, wrong hue, static, clipping) paired against passing outputs go to DPO.
   - **Train on Colab** (`tools/field-coder/colab_train.py`) on both **Qwen2.5-Coder-1.5B-Instruct** (~1 GB) and **Qwen2.5-Coder-3B-Instruct** (~1.8 GB), pull back via Drive, convert with `wsp.py convert-peft`, and A/B against Haiku on `bench_v3` dev (39) and held-out test (81).
   - Adapters currently live in `build/field-coder/adapters/1.5b/{3d,graph,sound,unified_dpo,unified_sft,visual}` and `build/field-coder/describe.json` (405 types) is cached.
2. **C5 Swarm (still needs owner approval):** Present design before coding anything.
3. **Before any push (needs owner OK):**
   - Run `CHATTEST`, `golden.py --update` (on `ui/one-kit`), and verify `origin/main` CI is green before merging/pushing `ui/one-kit` and `feature/ai-engine`.
   - Remember: build only via `python3 scripts/ibuild.py build`, mute Mac before tests, no attribution lines in commits, no push without owner OK.
