---
title: "Cheap looking: a check that draws only the frames it looks at, with the same result"
slug: "cheap-looking"
status: "validated"
owner: "naman"
date: "2026-12-26"
commit_sha: "853e99b5ff198b8a6251c3b70317f370db6a068d"
prior_art: "docs/prior-art/2026-12-24-cheap-senses.md"
---

# Cheap looking

## 1. Problem and execution model

- **Question:** `proof.make` plays two seconds of a piece and looks at 5 moments, but draws all 61 frames. Can the frames nobody looks at be left undrawn without changing one bit of the result?
- **Why it matters:** on a machine without a graphics card, which is where cloud agents run, 15 of 20 user pieces need over 30 seconds a check (`docs/research/proof-of-done`) and 16 of 44 held-out patches could not be measured at all (`docs/research/clean-merge`).
- **Where the time goes:** three slow practice patches were stopped 65 times during a check. 62 stops were inside the drawing of a picture (3D, effects, layers).
- **Model:** drawing is by pull: a node draws when something asks for it. On an unseen frame every node gets `CookUnseen`. The default draws as before. A node whose picture depends only on the present moment does nothing. A node that remembers (trails, simulations, motion blur, any node nobody has declared) still draws, and pulls whatever feeds it, so it sees every frame it would have seen.

## 2. Definitions

| Term | Meaning |
|---|---|
| all | every node draws on every frame (`INFINITE_DRAW_UNSEEN=1`, the behaviour before) |
| seen | the new way |
| steady | two runs of `all` in two processes give the same hash for every output |
| same | `seen` gives the same hashes as `all`, for every output, sound included |
| time | wall time of one `proof.make` of the unchanged piece, 2 seconds of play, opening the app not counted |

## 3. Pre-registered hypotheses and kill criteria

Locked 2026-12-24, before the engine was changed. Patches: the split of `docs/research/proof-of-done/data/corpus.json` (26 to debug on, 44 held out). Same build, same machine, same number of runs at once.

| ID | Hypothesis | Bar on held-out patches | Kill criterion |
|---|---|---|---|
| H1 | Nothing changes | every steady patch is the same | one steady patch differs by a fault of the idea or its declarations |
| H2 | It is much cheaper where it hurts | median speed-up at least 5x over patches where `all` needs over 30 s | under 2x |
| H3 | It opens patches that were closed | at least 80 % of the patches are checked in 30 s | under 10 points more than with `all` |
| H4 | It never costs | no patch is more than 10 % and half a second slower | more than 10 % of the patches are |

- `all` is run for at most 60 minutes a patch. When it does not finish, H1 cannot be judged for that patch (counted), and its speed-up is counted as at least 60 minutes over the time of `seen`.
- A held-out patch that differs is a failure of H1 even if it can be repaired afterwards. The repair is reported apart.
- Patches that are not steady are counted and shown, not used for H1.

Intervals: 95 %, bootstrap over patches.

### 3.1 Settled on the practice patches

- **Declared as drawing nothing on an unseen frame:** filters, Output (unless it records), Blend, Layer Stack, Color Ramp, Curves, Shape, Ramp, Noise, Formula (not Shadertoy mode), Field Pixel without state, Render 3D and 3D View without motion blur, path tracing or the live engines. Everything else keeps the default and draws.
- **Left at the default on purpose:** Text (draws differently once it has stood still for a while), Switcher (a launch waiting for the beat), every simulation, Trails.
- Field Pixel was still drawn on every frame at first, by the loop that keeps thumbnails alive. The test of the engine found it: a declaration broken on purpose was not noticed. That loop now follows the same rule. The first practice rows are kept in `data/calibration_first_build.jsonl`; the `seen` rows were measured again, the `all` rows are from the first build, whose old way is the same.
- `tests/headless/session/test_unseen.py` holds one piece per trap. With the declarations of motion blur, kernel state and kernel `dt` broken on purpose it fails for each.
- A patch whose first `all` run does not finish gets no second one: it could not be judged anyway.
- **Method locked** after the second practice run: 20 of 20 steady patches the same, median speed-up 11.9 on the 9 slow ones (`data/calibration_scores.json`). Held-out patches are measured with the app and scripts of the commit that adds this line.

### 3.2 The held-out run was interrupted

The run is stopped by the machine every two hours and carried on with `--resume`, the last third of it (`all again`) on a second machine with the app of the same commit. Patches at work at that moment start again; no finished row is dropped or measured twice.

## 4. Results

**In short:** leaving out the frames nobody looks at changed nothing, on every patch where that can be judged. It makes the typical slow patch 4.5 times cheaper, under the bar of 5. It does **not** open patches that were closed: of 44 held-out patches 29 are checked in 30 seconds, against 28 before. It is worth having, and it is not the answer to slow checks on a machine without a graphics card.

Practice set, 26 patches: 20 of 20 steady patches the same, median speed-up 11.9 on the 9 slow ones, no patch slower. The held-out set gave a much smaller gain. The practice patches were kinder, and the number to quote is the held-out one.

## 5. Held-out validation

44 patches, three runs each (`data/held_out.jsonl`). One, `blue-cube.inf`, went over the 60 minutes with the old way: it cannot be judged for H1 and counts as at least 3,600 s for the times.

| ID | Measured (95 %) | By the registered bar | What it is worth |
|---|---|---|---|
| H1 | 38 of 38 steady patches the same, sound and picture | met | **Supported.** 5 more patches are not steady: the old way does not agree with itself there, so they say nothing |
| H2 | median speed-up 4.54 (1.09 to 7.50) on the 16 slow patches | bar of 5 missed, not killed | Real but uneven: from 0.9 to 17 times, see 5.1 |
| H3 | 65.9 % (52 to 80) in 30 s, against 63.6 % (50 to 77) | **killed**, 2.3 points where 10 were asked | One patch opened, `3d.inf`, from 112 s to 16 s |
| H4 | 2 of 44 patches slower, 4.5 % (0 to 11) | bar of none missed, not killed | Both by 10 to 11 %, each timed once |

All patches together: 12,276 s against 22,050 s, so 44 % less.

### 5.1 Why the gain is uneven (looked at after the score)

| Slow patches | Count | Speed-up | What the cables show |
|---|---|---|---|
| gained | 9 | 5.8 to 17.3 (`blue-cube` at least 3.3) | nothing needs the pictures in between |
| gained nothing | 7 | 0.9 to 1.4 | 3 have a synth that makes its sound from the picture (Wave Terrain, Spectral Synth), so it reads every frame; 3 have a picture that feeds itself (Feedback, Trails); 1, `stretched-blend`, is not explained |

None of the nine has either. So the limit is in the pieces: where sound listens to a picture there is no frame nobody looks at.

**One cost stands out.** Four of the seven were stopped 14 to 16 times during a check (`scripts/where.py`). In `shifted-blend`, `lens-spectral` and `stretched-blend` 12 to 14 of 16 stops were inside one step, the light probes of Render 3D; in `trail-glitch` 5 of 14. An offline run traces them again from nothing whenever anything in the scene has moved.

### 5.2 Why H3 failed

The new way still draws the frames it looks at. On a slow patch without a graphics card one frame alone takes seconds, so few frames are still too many: of the nine patches that gained, eight still need between 58 and 1,092 seconds. Leaving out frames has given what it can. What is left is the price of one frame, and most of that is the light probes of 5.1. A cheaper frame changes the result, so it needs a study of its own.

### 5.3 Two machines

`seen` and `all` were timed on one machine. `all again` ran on a second one of the same kind, slower that day. The second machine gave the same bits as the first on four light practice patches in all three ways (checked before resuming), and on all 38 steady patches here. No time from the second machine is used.

## 6. Threats to validity (known in advance)

- One machine, software graphics. With a graphics card drawing is cheap and the gain is smaller.
- Equality is shown on these patches. It is not a proof for every node: a wrong declaration on a node type that is in none of them is not found.
- 5 looks in 2 seconds. A check that looks at every frame gains nothing.

## 7. What is not new

Drawing only what is asked for is how TouchDesigner cooks and how pull graphs work in general; skipping frames between observations is standard in simulators for reinforcement learning. What is tested here is narrower: that a graph mixing nodes with and without memory can do it with a bit-identical result, by each node declaring what it needs on an unseen frame, with the slow and safe way as the default.
