# AI-ready engine (Block C of "Green & lean")

Branch `feature/ai-engine`. Rule: measure first, keep a change only if the C1 score goes up.

| # | Step | Done when | State |
|---|---|---|---|
| C1 | Benchmark | Today's baseline score is recorded | baseline recorded 2026-11-30: Haiku 23 / 39 (59 %) |
| C2 | One verb set (look, place, light, camera, check, undo) for 2D, 3D and Field | Same verbs work in all three | coded 2026-11-30, syntax-checked; built and self-tested at plan end |
| C3 | Headless engine: open, play, edit, render with no window, same ops as C2 | Benchmark runs fully headless in CI | coded 2026-11-30, syntax-checked; CI step proven on the first push |
| C4 | Smarter small tasks: node map, live state, one-shot examples per family | Score goes up; revert if not | kept 2026-11-30: Haiku 20 -> 30 / 39 on the same harness |
| C5 | Swarm (new feature) | Owner approves the design first; kept only if it beats one agent on complex tasks | approved 2026-12-02; `tools/ai-engine/c5_swarm.py` built, `C5_SWARM_SELFTEST OK`, `c5_av_02` multi-domain A/V merge passes headless `--edit` + `--frame` + `--audio-summary` |
| C6 | 3D parity: settle the 1085 open rows (3D View, lighting, render, layout); real-time engine milestone 1 | Probe shows 0 unresolved rows; milestone passes on the 8 GB M2 | parity 0 unresolved 2026-11-30; milestone 1 R1 and R3 pass on B4 2026-11-30 (`32d951ba`, `81e9fe5b`) |

## C1 benchmark

- Tasks: Field Coder's frozen `bench_v3` (120 tasks, frozen at `c111a8fc`), reused rather than writing a second set (owner OK 2026-11-30). Dev split 39 for tuning, test split 81 held back.
- Score: `pass` = the task's full attribute checks, graded by the same headless oracle as `tools/field-coder/bench.py` (honest mode). `close` (secondary) = how near the answer's picture (128 px frame at 1 s) or sound (audio summary) is to the reference answer's, 0..1.
- Tool: `python3 tools/ai-engine/c1_bench.py --arm reference|haiku|sonnet|opus --split dev|test`. Writes `docs/research/ai-engine/c1-<arm>-<split>.json`.
- Agent arm: one `claude -p` call per task, no tools, the Field Coder domain prompt as system prompt, the start patch inline. This is the context C4 tries to improve.
- Grader fix: `oracles.py` asks the app for `describe.json` when `build/` was cleaned. Before that, every `add` call graded as an unknown node (4 of 39 reference answers failed).

## C1 baseline (2026-11-30, dev split, 39 tasks)

| Arm | Pass | Compiled | Close | p50 | Cost |
|---|---|---|---|---|---|
| Reference answers | 39 / 39 | 100 % | 1.00 | - | - |
| Haiku 5.5, one shot | **23 / 39 (59 %)** | 64 % | 0.61 | 8.7 s | $0.82 |

| Kind | Pass | | Kind | Pass |
|---|---|---|---|---|
| sound (synth, effect, notes, equation) | 8 / 8 | | sketch | 2 / 3 |
| field-pixel, formula | 5 / 5 | | field-modifier | 2 / 5 |
| 3D (sketch3d, primitive) | 3 / 3 | | inf (whole patch) | 0 / 3 |
| | | | propose (edit a patch) | 3 / 12 |

Where the 16 fails come from:

| Cause | Count | What C2 / C4 would change |
|---|---|---|
| Edit written as a whole new patch instead of edit calls | 4 | one verb set (C2) and an example per family (C4) |
| Edit calls that name the node with `id` where the op wants `node` | 5 | C2: one name for the target in every verb |
| Field Modifier code starting with a C-style `float x = ...` | 2 | C4: example per family |
| Whole patch with a wrong node index, slot or format | 3 | C4: node map in the context |
| Picture with no colour, a missing `P.x` | 2 | - |

- Edits to an existing patch (propose 3 / 12, inf 0 / 3) are the weak spot. Field code is close to solved even one shot.
- One `inf` answer was prose because the agent reached for the Infinite MCP tools and was refused. The harness now passes `--strict-mcp-config`, so later runs see no tools. The first C4 run re-measures this baseline with the same harness before comparing.

## C2 one verb set (2026-11-30)

- One name for the target: `node` (an index, `selected`, a title or type only one node has, or an `id` given to `add` earlier in the batch). `src` / `dst` / `slot` for wires and modulation, `key` for the setting. The old names (`index`, `name`, `id`, `srcIndex`, `dstSlot`, `create_node`, `set_param` ...) still work. One lookup at the RPC entry (`agentargs` in `src/app/graph/Rpc.cpp`).
- Short edit verbs run in the app as they are taught: `add` (loose type name, optional `params`, `id`), `remove`, `set`, `connect`, `disconnect`, `mod`, `expr`, `bypass`. The grader (`tools/field-coder/oracles.py`) reads the same names, and the propose prompt (`prompts.py`) and `docs/headless/GUIDE.md` show the same calls.
- New shared verbs: `look`, `place`, `camera`, `light`. `check` already existed. `undo` from an agent takes back only an agent's step (every undo entry made during an agent call is marked); `undo any` takes back one made by hand, and the owner's typed chat `undo` stays plain. `camera` and `light` on a patch with no Render 3D say they do not apply. Each write is one batch, so one undo step.
- `infinite look | place | camera | light` in the Terminal. Surface check: 88 verbs, 0 gaps.
- Self-test: 13 new checks in RPCBATCHTEST, run at plan end.

Same Haiku answers, regraded after the naming change (no new model calls): **23 -> 28 / 39**. All 5 `id` failures now pass. Still failing: 4 edits written as whole patches, 3 whole patches, 2 Field Modifier `float x`, 2 colour / `P.x`. Those are for C4.

## C3 headless engine (2026-11-30)

- Open, play and render with no window already existed (`--frame`, `--render`, `--audio-summary`, `--explain`). The missing piece was edit.
- New `Infinite --edit patch.inf calls.json out.inf`: loads the patch, runs the calls as one `batch` through the same RPC the open window's agents use (the C2 verbs), writes the edited patch, and reports `results` and `check`. A failing call writes nothing and exits 3 with `E_EDIT`.
- The bench grades edits through the app: `c1_bench.py --engine app` (grader: `oracles.apply_propose`, or `INFINITE_PROPOSE_ENGINE=app`). The Python stand-in stays the default for Field Coder's tools.
- `c1_bench.py --replay c1-haiku-dev.json` regrades stored answers with no model calls; `--min-pass N` fails below N. Replay with the Python engine on today's build: 28 / 39, same as C2.
- CI (Linux, Xvfb, clang): reference arm must be 39 / 39 and the replay must hold 28 / 39, both with `--engine app`. The macOS runner has no GPU, so the bench runs on Linux only.
- `headless_smoke.sh`: 5 new `--edit` checks (good batch, results and check, output validates, node added, bad call writes nothing).

## C4 smarter small tasks (2026-11-30)

- `tools/field-coder/context.py` `for_task(kind, prompt, start_patch)` adds, under the ask:
  - live state: every node of the current patch with index, id, `<Category> <type>`, its keys and input slots
  - node map: the types the ask names (whole words, aliases and types already in the patch left out), same line format, plus Output and Audio Out for whole patches
  - one worked example for the kind: propose (calls, never a whole patch), inf, field-modifier / field-primitive / field-pixel (locals have no type word), sketch, sketch3d (colours 0..1, no background), equation
- Bench: `c1_bench.py --context`. The grader now matches loose type names the way the app does (`Gaussian Blur` = `gaussianblur`).
- Field compiler: `float h = ...` now says the type word is not needed instead of suggesting `attrib float float = 0`.

| Run (dev 39, Haiku 5.5, `--strict-mcp-config`) | Pass | Compiled | Close |
|---|---|---|---|
| Baseline re-measured, same harness | 20 / 39 | 54 % | 0.52 |
| With C4 context | **30 / 39** | 87 % | 0.84 |

- Propose (edit a patch) 3 -> 12 / 12: every edit now comes back as calls. inf 0 -> 1 / 3, sketch3d and field-primitive fixed.
- 3 tasks that had no new context flipped to fail (a loudness range, a Formula, an Equation using `fract`): run-to-run noise of a one-shot model; the baseline itself moved 23 -> 20 between C1 and now.
- Still failing (6): 3 sketch (an echoed header, two picture-size ranges), 2 inf (`Modulators Random` taken for random notes, `Square` is not a shapeType option), 1 equation (no `abs`).
- The context is used by the bench only. Field Coder's local model and the in-app agent do not see it yet.

## C6 3D parity and engine milestone 1 (2026-11-30)

- The "1085 open rows" were not open. The map moved to the private `internal/plans/3d-view/` (`458a1dd3`) and the probe kept reading the old `docs/plans/3d-view/` path, so every row counted as unresolved. The probe, `3dview_parity_mark.py` and `3dview_parity_out.py` now find the map there, also from a worktree (through the shared `.git`).
- Truly open: 10 rows Blender 5.2.3 added after the map was made from 5.1.0. Settled the way their neighbours were: 2 done (anisotropic filtering always at the GPU maximum, `Geometry3DNodes.cpp:121`; outliner scrolls to the active item, `View3DPanel.cpp:6325`), 8 out (ray visibility, light probe, transport x2, library overrides, VR, file writing, render size). Probe: **0 unresolved**; map 468 done, 627 out.
- Engine milestone 1 (R0-R3, `docs/plans/realtime-engine/README.md` section 10): every gate passes on the test scenes, and the engine dropdown on Render 3D is built (row 8.1). Two gates are still open on the real patch B4: R1 speed (1.17x after row 8.3, gate 1.5x) and R3 30 fps over 10 minutes with every feature on (7.5 fps measured before rows 8.3 and 8.4; MetalFX cut the boat frame 36 %). These need measure-and-keep speed work, which needs builds.
- B4 re-measured 2026-11-30 (release, M2): RT reflections at m were 172 ms a frame, RT shadows 242 ms. Cause: row 7.2 merges scatter copies into world-space ray clusters, and B4's copies move every frame, so all 28 clusters (442 k tris) were rebuilt and waited on every frame. Clusters are now built only for copies that held still since the last frame (`MetalDevice.mm` BuildTlas); a still scene still merges from its second frame. Reflections at m 172 -> 45 ms, shadows 242 -> 85 ms, all three 274 -> 118 ms. Measured with the owner's own Infinite window open (GL itself read 26-28 ms vs 14.5 on 2026-11-10), so the absolute numbers are high; the soak waits for a quiet machine.
- R3 soak (10 min, B4 m, RT reflections, audio 128, release build, M2 8 GB), 2026-11-30:

  | Build | Frames | p50 | p95 | p99 | Footprint 5 / 10 min | Audio xruns (deadline / os / gaps) |
  |---|---|---|---|---|---|---|
  | `5a0b3183` (clusters fix) | 18032 | 43.2 | 50.1 | 54.5 | 3005 / 5050 MB | 0 / 3 / 5 |
  | `6617e4b4` (+ autorelease pools) | 18032 | 44.2 | 73.6 | 103.3 | **947 / 947 MB** | 0 / 1 / 2 |

  - Leak: the engine runs from C++ with no Cocoa loop draining an autorelease pool, so every frame's command buffers, encoders and descriptors stayed alive (+420 MB a minute; GL flat). Each per-frame device entry point now drains its own pool. Footprint flat.
  - One earlier rerun exited 139 at frame ~4800 with no crash report; it did not repeat under lldb (9032 frames) or in the plain rerun above. Most likely the wrapper shell, not the app; watch for it.
  - The second run's tail (p95 73.6) came with other load on the machine (a scheduled headless Infinite job runs every 6 hours), so it is not a regression measurement.
  - Still open for milestone 1: R3 fps (44 ms p50, gate 33 ms) and R1 speed (1.08-1.19x, gate 1.5x). Both share the GL-side slowdown since 2026-11-10 (GL 26.5 vs 14.6 ms at m), which is the open "Bisect the B4 2x difference" row.
- Bisect of the B4 slowdown since 2026-11-10 (release builds of old commits, alternating runs, same machine state):
  - It is code, not the machine: GL at m `5e77cd9b` 13.5 ms vs today 26.7 ms, measured back to back.
  - GL: biggest single step `df613773` (Render gap Block A: raster probe GI, sheen) 14.3 -> 17.7 ms, then smaller steps through 2026-11-17. GL-only quality features (probes are off on the engine path); not a bug.
  - Engine raster (the gates): all of it is `df613773`, 12.8 -> 21.2 ms (3 runs each); today ~20 ms. The same commit grew the Metal surface shader `r_fs` (sheen lobe and tables, triplanar and bump map taps, hair / strand paths). B4 uses none of them, so the branches are not taken: the cost is the larger shader itself (registers, fewer threads in flight). Engine GPU time now 10.5-17 ms of a 14-23 ms render; the CPU also waits on the GPU every frame (`WaitChecked`), so encode and GPU never overlap.
  - `INFINITE_ENGINE_PROF` now prints the live frame's GPU ms (`gpu=`).
  - Next speed try: compile `r_fs` variants with function constants (maps, sheen, hair) chosen from what the frame's instances use, like `kMrt` / `kRay` already are; keep only if B4 measures better.

## C6 speed tries: R1 and R3 pass on B4 (2026-11-30, bench build, M2 8 GB)

- Try 1, `32d951ba`: `r_fs` compiled per frame's surface features (function constants 2-5: maps, sheen, hair, layers), chosen from what the frame's instances use; a dropped feature switches after 120 frames. Same binary, variants vs `INFINITE_ENGINE_FSALL=1` at m: 14.2-17.5 vs 19.6-23.6 ms. Pictures: `tools/perf/b4/fs_variants_ab.py`, 15 raster + 9 RT feature cases, max diff 1/255. Kept.
- Try 2, `81e9fe5b`: live frames overlap CPU and GPU. Render 3D renders into one image and shows the other, finished last frame (one frame of latency); the device commits without waiting and waits at its next call. Export stays in step. `INFINITE_ENGINE_SYNC=1` waits every frame. Static scene bit-identical; with the upscaler 0.016 % of pixels differ by over 4/255 (jitter phase). Kept.

| B4 p50 ms | GL | Engine, sync | Engine, deferred | R1 ratio (gate 1.5x) |
|---|---|---|---|---|
| s | 21.3 / 21.8 | 11.2 / 12.8 | 6.0 / 6.1 | **3.6x** |
| m | 26.0 / 26.6 | 15.3 / 15.0 | 8.7 / 8.4 | **3.1x** |
| l | 35.9 / 36.1 | 33.0 / 27.4 | 17.5 / 19.1 | **2.0x** |

- RT reflections at m: sync 30.3 / 28.9, deferred 26.8 / 25.7 ms (gate 33). All three RT features at m: 104-110 ms (not a gate).
- R3 soak (10 min, B4 m, RT reflections, audio 128, `81e9fe5b`): 24032 frames, p50 **25.8**, p95 32.3, p99 36.0, max 196 ms. Footprint 957 / 959 MB at 5 / 10 min (flat). Audio: 0 deadline misses, 1 OS xrun, 3 gaps (same as the earlier soaks). A git merge ran on the machine during it.

## 2026-12-01 four-front pass (`c07218f1` .. `2a0c8252`)

- **Front 1 (Field Coder, `c07218f1`):** Fixed `mlx_lm 0.29.1` missing `<|im_end|>` (`151645`) in `eos_token_ids` (`engine.py`) and worktree `DEFAULT_BIN` / `<Category> <type>` in `oracles.py`. Re-measured `FC-Exec-fast` on `bench_v3` dev (39 tasks, real 405-node schema): **6/39 (15.4%)** without context → **9/39 (23.1%)** with C4 context (sound 5/8, 3d 4/8, visual 0/8, graph 0/15); Round 2 (rules-only context + domain adapters) reached **61.5% compile** (8/8 sound, 8/8 visual) but **7/39 (17.9%)** pass@1. Gap to Haiku (30/39 = 76.9%) is **53.8 pp** (> 20 pp kill criterion). Row **3.4 stays held** until Block 4 (Colab v3 training).
- **Front 2 (Headless engine, `2e79f9c2`):** Fixed five real headless `--edit` bugs: empty-patch build from `infinite-patch 1\n`, live-wiring `disconnect` in the same batch (`DisconnectDstPin`), probing newly added node types into `gParamJoin` so `mod`/`expr` work in one batch, preserving authored `.inf` `id`s on `GraphNode::patchId`, and preserving outer `BatchIds()` across nested `place`/`camera`/`light` batches. Verified bit-identical `0/255` round-trip frames, `RPCBATCHTEST OK`, and full `headless_smoke.sh` (including 3 new regression checks) exit 0.
- **Front 3 (2D View, `2a0c8252`):** Cut M3 (20 layers @ 1080p) from **4.56 ms → 3.78 ms** (under the 4.0 ms bar) via CPU affine `uArea` flag, Normal-blend/transparent fast-path, and zero-copy `mOut` swap when `!linear && !headroom`. Full `VIEW2DTEST OK` (M3b `0.000000`, M3c `0.000977`, M4 1.71 ms median / 2.63 ms p95, M5 pass, all Block 7 leftovers verified).
- **Front 4 (3D parity & Blender A/B):** Audited all 627 `out` rows in `internal/plans/3d-view/parity-map.tsv`: moved 3 stale Metal RT rows (`use_raytracing`, `ray_tracing_options`, `use_taa_reprojection`) to `done` and refreshed 24 stale EEVEE-internal reasons (**471 done, 624 out, 0 unresolved**). Rendered a side-by-side **Infinite vs Blender 5.2.3 LTS (EEVEE)** visual A/B board (`materials`, `shadows`, `glass`): shadows and roughness progression match closely, and Infinite's refractive/dispersive glass renders cleanly out of the box.

