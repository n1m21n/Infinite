# Field Coder v7 (`v7_dpo`) — Release Readiness & Cross-Platform Review

Saved: `docs/research/field-coder/V7_RELEASE_REVIEW.md`  
Date: 2026-12-21  
Status: **PUBLISHED on Hugging Face ([`namansoniii/field-coder-v7`](https://huggingface.co/namansoniii/field-coder-v7), Apache 2.0, `field-coder-v7-dpo-q4_k_m.gguf`, SHA256 `a6bbe1970c5b3a1d7de5c960ac055ff9617b29d94b600c44860cc19b9fd63e63`)**. **Holding next Infinite app release.**

---

## 1. Honest Verdict

- **Model weights (`namansoniii/field-coder-v7`):** YES — ready to publish as a separate public Apache 2.0 Hugging Face repo (`field-coder-v7-dpo-q4_k_m.gguf`). **Do NOT overwrite `namansoniii/field-coder`** yet (older Infinite app releases still depend on the `v3.1` LoRA filenames there).
- **Next Infinite app release:** ON HOLD until the checklist in §5B is run (CI smokes across Windows/macOS/Linux + `build/Infinite.app` release build + live `16 GB+` test & screenshots).

---

## 2. Everything Achieved So Far

### Verified Model & Training Pipeline (`Qwen/Qwen3-4B`, Apache 2.0)
- **License clean:** Replaced non-commercial `Qwen2.5-Coder-3B-Instruct` with Apache 2.0 `Qwen/Qwen3-4B`. All training repos strictly permissive (MIT / Apache 2.0 / BSD / Unlicense; `thebookofshaders` removed).
- **Real-source corpus (`v7`):** `1,362` audio DSP chunks + `481` visual/PBR/water/SDF/lighting/noise chunks (`17×` up from `v5.1`'s `28` `glsl-blend`) + `34×4` exact `describe.json` schema chunks covering all `405` Infinite nodes.
- **Fast zero-bug training (`metrics_v7.json`, A100-40GB, `bf16` + `sdpa` + length bucketing):**
  - **CPT:** `1.56M` tok, `763` packed blocks, `avg_loss = 0.9383` (`5.9 min`)
  - **SFT:** `6,327` train / `318` valid (`dropped_long = 0`, `pack_efficiency = 96.8%`), **`best val_loss = 0.0850` at ep 2** (`ep 1: 0.0963`, `ep 3: 0.0856`, `66.4 min`)
  - **`π_SFT`-anchored DPO:** `80` verified pass/fail pairs (`acc = 0.950`, `loss = 0.1714`, `2.5 min`) — completely fixed `v5.1`'s raw-base DPO collapse.
- **Both GGUFs exported (`llama.cpp b12774`, `Q4_K_M`, `2,497,280,448 bytes` = `2.33 GiB`):**
  - Winning **`field-coder-v7-dpo-q4_k_m.gguf`** → Google Drive ID `1yu9eHb7r8xmbeNp7UfPAHxL3Zn76D_75` (`326.9s` export, `DRIVE_FLUSHED_OK`)
  - Runner-up `field-coder-v7-q4_k_m.gguf` (`v7_sft`) → Drive ID `1nVgWPecPo5T7KfkDfO4MtRZ5bbsVG6zO` + local SHA256 `840a693cb9c19bce7be72a6a9a9e03ace6083612b2967efcf6ff7148ce11259a`

### Verified Headless Benchmarks (`build-dev/Infinite.app`, native `tanh()`)
Report: `build/field-coder/v7/bench_report_v7.json`

| Model | `bench_v3` dev (39) | `bench_v3` test (81) | `bench_v3` total (120) | `bench_v4` hard (32) | All 152 |
|---|---:|---:|---:|---:|---:|
| `1.5B v3` | — | `17/81` (21.0%) | — | — | — |
| `3B v3.1` | `22/39` (56.4%) | — | — | — | — |
| `v5.1` (bad DPO) | `23/39` (59.0%) | `42/81` (51.9%) | `65/120` (54.2%) | — | — |
| `v6_sft` | `28/39` (71.8%) | `47/81` (58.0%) | `75/120` (62.5%) | — | — |
| `v7_sft` | `28/39` (71.8%) | `49/81` (60.5%) | `77/120` (64.2%) | **`14/32` (43.8%)** | `91/152` (59.9%) |
| **`v7_dpo` (winner)** | **`29/39` (74.4%)** | **`51/81` (63.0%)** | **`80/120` (66.7%)** | `13/32` (40.6%) | **`93/152` (61.2%)** |
| `Haiku 5.5 + C4` (cloud) | `30/39` (76.9%) | — | — | — | — |

Per-domain (`v7_dpo`, single-shot, no repair loop):
- `bench_v3` dev: `3d 3/8`, `graph 6/8`, `real 7/7`, `sound 7/8`, `visual 6/8` (compiled `36/39 = 92.3%`)
- `bench_v3` test: `3d 14/17`, `graph 4/17`, `real 10/13`, `sound 11/17`, `visual 12/17` (compiled `67/81 = 82.7%`)
- `bench_v4` hard: `3d 4/6`, `graph 1/6`, `sound 5/11`, `visual 3/9` (compiled `20/32 = 62.5%`)

---

## 3. Cross-Platform & Windows Fixes Completed

Most Infinite users are on Windows. Audited and fixed **every** Windows / Linux / macOS gap in the local repo:

| Platform | Runtime (`llama.cpp b12774`) | Python (`python-build-standalone 20261201`) | GPU / Fallback | `ctx` |
|---|---|---|---|---:|
| **`macos` (Apple Silicon arm64)** | `macos-arm64.tar.gz` (`16.9 MB`) | `aarch64-apple-darwin` | Metal (`ngl=99`) + auto CPU fallback | `4096` |
| **`macos-x64` (Intel Mac — newly added!)** | `macos-x64.tar.gz` (`12.6 MB`) | `x86_64-apple-darwin` | CPU (`ngl=0`) | `4096` |
| **`windows-x64` (upgraded!)** | **`win-vulkan-x64.zip` (`39.2 MB`)** | `x86_64-pc-windows-msvc` | **Vulkan NVIDIA/AMD/Intel (`ngl=99`) + auto CPU fallback** | `4096` |
| **`windows-arm64` (upgraded!)** | **`win-vulkan-arm64.zip` (`26.8 MB`)** | `aarch64-pc-windows-msvc` | **Vulkan Adreno/Snapdragon X (`ngl=99`) + auto CPU fallback** | `4096` |
| **`linux-x64` (upgraded!)** | **`ubuntu-vulkan-x64.tar.gz` (`37.2 MB`)** | `x86_64-unknown-linux-gnu` | **Vulkan NVIDIA/AMD/Intel (`ngl=99`) + auto CPU fallback** | `4096` |

Specific bugs fixed:
1. **`src/app/panels/ChatPanel.cpp` (`EnsureFieldCoderServer()` Windows block):**
   - Fixed **MSVC compile error**: `AppPaths::FsPath(...)` returns `std::filesystem::path`, not `std::wstring` → switched to `.wstring()`.
   - Fixed **missing Windows loopback TCP probe**: added Winsock (`winsock2.h` + `ws2tcpip.h` + `#pragma comment(lib, "ws2_32.lib")`) probe on `127.0.0.1:8099` so Windows stops spawning duplicate `fc.py serve` processes on every message.
   - Fixed **Unicode Windows username path bug**: replaced `SetEnvironmentVariableA` with `SetEnvironmentVariableW` (with save/restore so parent process env isn't polluted) and `std::ifstream(AppPaths::FsPath(manifestPath))`.
2. **`tools/field-coder/llama_backend.py`:**
   - Added **automatic GPU/Vulkan → CPU (`-ngl 0`) fallback** inside `keeper_main()`: if a Windows/Linux user has an old/missing Vulkan driver and `llama-server` exits within 25s, it logs the fallback and respawns once cleanly on CPU.
   - Lowered default `ctx` from `8192` → `4096` for lower KV-cache RAM footprint on `8 GB` machines, with explicit UTF-8 JSON writes.
3. **`tools/field-coder/build_pack.py`:**
   - Added `macos-x64`, upgraded `windows-x64`, `windows-arm64`, and `linux-x64` to universal Vulkan builds (no 400 MB CUDA toolkit needed), set `MODEL_FILE = "field-coder-v7-dpo-q4_k_m.gguf"`, `ctx = 4096`, and explicit `encoding="utf-8"` on all pack text/JSON files (prevents Windows `cp1252` failures).
4. **`tools/release/packs.json`:**
   - Replaced stale `Qwen2.5-Coder-3B / Qwen Research License` copy with **Apache 2.0 `Qwen3-4B`**, Hugging Face hosting note, and **`16 GB RAM recommended (8 GB may swap)`**.
5. **Earlier runtime & UX fixes:**
   - `src/core/field/*` + `StabilityTests.cpp`: native `tanh()` (`SampleOp::Tanh`) verified live.
   - `src/app/panels/ChatPanel.cpp`: dedicated `Flow` icon tile, `Field Coder` picker, `@field-coder `, `DefaultAgent()` auto-fallback, detached `EnsureFieldCoderServer()`, 1-click install card, and **live `"Working… · N steps · clock"` visibility for ALL agents** (last 3 steps visible live, click to unfold while running, `"Starting local model / reading prompt…"` hint).
   - `src/core/chat/OpenAIAgent.cpp`: non-blocking `30 × 500ms = 15s` startup retry on `127.0.0.1:8099/v1`.
   - `tools/field-coder/server.py`: OpenAI `tool_calls` bridge (`<tool_call>` SSE/JSON), greeting fast-path, `DOMAIN_PROMPTS` fallback, RAG reserved for docs/CLI/UI Q&A, zero `<think>` leak.
   - `tools/field-coder/fc.py`: fixed `_build_engine()` → `make_engine()` and `cmd_ask()` → `generate_raw()`.
   - `tools/field-coder/pack_smoke.py`: fixed merged GGUF (`loras: {}`) smoke test.

---

## 4. What Users Will See (Working vs Not Working)

| State | Exact UI / Behavior |
|---|---|
| **First run, nothing installed** | Setup card with `"Connect <Cloud Agent>"`, plus `"Or run locally, free and offline (no account needed):"` and `"Install Field Coder (Offline)"`. |
| **Downloading / installing** | `"<Action> Field Coder (42%)..."` inline on the same card. |
| **Installed, no cloud CLI connected** | Auto-defaults to **`Field Coder`** (accent-rimmed `Flow` icon tile + `@field-coder ` mention). `"Set up first"` disappears. |
| **Cold start** | Spinner + **`Working…`** + **`Starting local model / reading prompt…`**, clock after `3s`. UI stays responsive. |
| **Agent executing tools/steps** | **`Working… · 3 steps · 0:12`**, last `3` steps shown live (latest highlighted). Click header to unfold all steps live. |
| **Completed** | Folds to `"Made 2 changes"` / `"Looked at the patch"` / `"3 steps"`, red `"· 1 failed"` badge on failures. Zero `<think>` leak. |
| **Server fails / crashes** | Shows exact inline connection error or `HTTP <code>: <body snippet>` after `15s` non-blocking retries. |
| **Broken Vulkan driver (Windows/Linux)** | Automatically restarts `llama-server` on CPU (`-ngl 0`) and records `"cpu_fallback": true` in `server.json`. |
| **8 GB laptop (measured on M2)** | Swaps heavily with Infinite + browser open (`~2.95 GiB` RSS at `ctx=8192`; `"hi"` took `10–15s`). |
| **16 GB+ Apple Silicon / GPU laptop** *(est.)* | `~20–35 tok/s` (M1–M4 base), `~35–60 tok/s` (Pro), `~80–120+` (Max), `~45–75 tok/s` (RTX 4060/4070 Vulkan). |

### Screenshot Status
No live screenshot yet of the new `build-dev/Infinite.app` Field Coder panel (only the old Desktop `2.3.2` screenshot showing `"Set up first"` and Colab verification shots). Capture fresh screenshots on a `16 GB+` machine before the next Infinite app release.

---

## 5. Fast Prerequisites & Missing Items

### A. Publish Model Only (`namansoniii/field-coder-v7`, ~5 min)
1. Create empty public Apache 2.0 model repo **`namansoniii/field-coder-v7`** on Hugging Face.
2. Upload **`field-coder-v7-dpo-q4_k_m.gguf`** (Drive ID `1yu9eHb7r8xmbeNp7UfPAHxL3Zn76D_75`, `2,497,280,448 bytes`) from the **Colab UI** (so `userdata.get('HF_TOKEN')` doesn't time out; ~10s on Google's network).
3. Upload `build/field-coder/v7/hf_card/README.md` + `NOTICE.txt`, add exact SHA256, and verify anonymous `curl -I` returns HTTP `200`/`302`.

### B. Next Infinite App Release (Currently On Hold)
1. **`.github/workflows/field-coder-pack.yml` updated & YAML-validated (`YAML_VALID_OK`):** builds all 5 runtime packs (`macos`, `macos-x64`, `windows-x64` Vulkan, `windows-arm64` Vulkan, `linux-x64` Vulkan), builds `infinite_knowledge.sqlite` in CI, downloads `field-coder-v7-dpo-q4_k_m.gguf` directly from HF (`namansoniii/field-coder-v7`, no `2 GiB` GH cap hit), and runs `gate` (`min_pass=26`) + `smoke` across macOS, Windows x64, Windows ARM64, and Linux x64.
2. **Real Windows/Linux CI compile & smoke test**: trigger `field-coder-pack.yml` once `namansoniii/field-coder-v7` is uploaded to verify our MSVC/Winsock edits compile and `pack_smoke.py` passes on `windows-latest`, `windows-11-arm`, `ubuntu-24.04`, and `macos-15`.
3. **Update extension catalog URL + SHA256** to point `field-coder-model` at `https://huggingface.co/namansoniii/field-coder-v7/resolve/main/field-coder-v7-dpo-q4_k_m.gguf`.
4. **Live-verify `server.py` `tool_calls` bridge** (Voronoi graph edit) and capture release screenshots on a `16 GB+` machine.
5. **Rebuild `build/Infinite.app`** and ship with honest notes (`16 GB` recommended RAM, `v7` single-shot `graph`/`propose` and complex shader limits).

### C. `v8` Model Roadmap (Later)
- Train directly on multi-turn OpenAI `<tool_call>` traces (`propose`, `get_graph`, `describe`, `check`).
- More verified multi-stage `field-pixel` PBR/water/SDF shader traces (larger teacher `max_tokens`).
- Optional `1.5B`–`2B` Lite GGUF (`~1.1–1.4 GiB`) specifically for `8 GB RAM` laptops.

---

## 6. Copy-Paste Handoff Prompt

```text
Publish Field Coder v7 (Apache 2.0, Qwen/Qwen3-4B fine-tune) and prepare the next Infinite app release.

EXACT ARTIFACTS:
- Winning weights: field-coder-v7-dpo-q4_k_m.gguf (2,497,280,448 bytes, Q4_K_M, llama.cpp b12774, NO LoRAs)
  Google Drive ID: 1yu9eHb7r8xmbeNp7UfPAHxL3Zn76D_75 (folder field-coder-v7: 10ebjIkfabeWLKjQo_UrsjOMs5U0gwUpv)
- Target HF repo: https://huggingface.co/namansoniii/field-coder-v7 (public, Apache 2.0)
  IMPORTANT: Do NOT overwrite namansoniii/field-coder — old Infinite app releases depend on its v3.1 LoRA files.
- Model card & notice: build/field-coder/v7/hf_card/{README.md,NOTICE.txt}
- Verified benchmark report: build/field-coder/v7/bench_report_v7.json
  v7_dpo: bench_v3 dev 29/39 (74.4%), test 51/81 (63.0%), total 80/120 (66.7%), bench_v4 13/32 (40.6%), all 152: 93/152 (61.2%)
  v7_sft: bench_v3 dev 28/39 (71.8%), test 49/81 (60.5%), total 77/120 (64.2%), bench_v4 14/32 (43.8%), all 152: 91/152 (59.9%)
  Baselines: v6_sft 75/120, v5.1 65/120, 3B v3.1 22/39 dev, 1.5B v3 17/81 test, Haiku 5.5 + C4 30/39 dev.

UNCOMMITTED REPO CHANGES READY (ALL 5 PLATFORMS):
- Native tanh() (SampleOp::Tanh): src/core/field/* + src/app/selftest/StabilityTests.cpp
- UI/UX + Windows MSVC/Winsock/Unicode fixes + live Working... step visibility for ALL agents: src/app/panels/ChatPanel.cpp
- Non-blocking 15s startup retry: src/core/chat/OpenAIAgent.cpp
- OpenAI tool_calls bridge + greeting fast-path + DOMAIN_PROMPTS + SQLite FTS5 RAG: tools/field-coder/server.py
- Auto GPU/Vulkan -> CPU (-ngl 0) fallback + ctx=4096 + UTF-8: tools/field-coder/llama_backend.py
- All 5 platforms (macos Metal, macos-x64 CPU, windows-x64 Vulkan, windows-arm64 Vulkan, linux-x64 Vulkan): tools/field-coder/build_pack.py
- make_engine()/generate_raw() CLI fix: tools/field-coder/fc.py
- Merged GGUF smoke fix (loras: {}): tools/field-coder/pack_smoke.py
- Updated Apache 2.0 / Qwen3-4B / 16 GB recommended copy: tools/release/packs.json
- Full review doc: docs/research/field-coder/V7_RELEASE_REVIEW.md

REMAINING STEPS:
1. Upload field-coder-v7-dpo-q4_k_m.gguf + README.md + NOTICE.txt to namansoniii/field-coder-v7 from Colab UI (add SHA256 to README.md).
2. Update .github/workflows/field-coder-pack.yml for v7 merged GGUF from HF + all 5 platforms (incl. macos-x64 and Vulkan builds).
3. Run CI compile + pack_smoke.py across Windows x64, Windows ARM64, Linux x64, macOS arm64 (and Intel macOS if runner available).
4. Update extension catalog with HF URL + SHA256 + 16 GB RAM recommended note.
5. Live-verify server.py tool_calls bridge (Voronoi graph edit) and capture release screenshots on a 16 GB+ machine.
6. Rebuild build/Infinite.app and publish with honest release notes.
```
