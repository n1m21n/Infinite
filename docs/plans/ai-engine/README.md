# AI-ready engine (Block C of "Green & lean")

Branch `feature/ai-engine`. Rule: measure first, keep a change only if the C1 score goes up.

| # | Step | Done when | State |
|---|---|---|---|
| C1 | Benchmark | Today's baseline score is recorded | baseline recorded 2026-11-30: Haiku 23 / 39 (59 %) |
| C2 | One verb set (look, place, light, camera, check, undo) for 2D, 3D and Field | Same verbs work in all three | next |
| C3 | Headless engine: open, play, edit, render with no window, same ops as C2 | Benchmark runs fully headless in CI | |
| C4 | Smarter small tasks: node map, live state, one-shot examples per family | Score goes up; revert if not | |
| C5 | Swarm (new feature) | Owner approves the design first; kept only if it beats one agent on complex tasks | needs approval |
| C6 | 3D parity: settle the 1085 open rows (3D View, lighting, render, layout); real-time engine milestone 1 | Probe shows 0 unresolved rows; milestone passes on the 8 GB M2 | |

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
