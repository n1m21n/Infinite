---
title: "Flicker-free music-driven visuals: predicting temporal aliasing in Field Pixel kernels"
slug: "flicker-free-pixels"
status: "killed"
owner: "namansoni"
date: "2026-11-23"
prior_art: "docs/prior-art/2026-11-23-flicker-free-pixels.md"
commit_sha: "b0c89c503d6f5532439186cfe396833027f7fdc5"
---

# Flicker-free music-driven visuals

**Signed off by the owner on 2026-11-23, as written, with D1-D4 as recommended. Sections 1-7 are locked
by this commit.** Sections 8-12 are filled after sign-off. Paired study: `docs/research/stable-modulation`
(branch `feature/stable-modulation`). This is the visual twin of `docs/research/aliasing-aware-field`:
the same question (how much does this code widen the spectrum?) asked about **time** in a pixel kernel.

## 1. Goal

| # | Goal | Output |
|---|---|---|
| G1 | From a Field Pixel kernel's code, and the modulators wired into its knobs, predict how much it will flicker / strobe at a given frame rate | One predicted flicker level per kernel per frame rate |
| G2 | Pick the cheapest number of sub-frame samples (a "shutter") that keeps flicker under a target | A factor F in {1, 2, 4, 8, 16} per kernel |
| G3 | Show the difference on real output: point-sampled vs predicted-shutter clips, side by side | Contact sheet + clips at 60 fps live and 24/30 fps export |
| G4 | Publish the same way whether positive or null | README 1-12, scripts, data, a Web Lab Note |

Product line this earns, if it holds: visuals stay clean on a projector and in exports even when fast
music drives them, with no setting to tune.

## 2. Problem

**What fails.** A pixel kernel is a function of space and time, f(uv, t, knobs). Infinite samples it once
per frame: one `t` per frame goes to the shader (`src/nodes/FieldPixelNode.cpp:1403`) and nothing averages
inside the frame. Anything that changes faster than half the frame rate folds back: wheels turn backwards,
fast stripes crawl the wrong way, audio-rate pulses become slow random flicker. Music makes it worse: a
knob driven by a 45 Hz LFO, a fast envelope or an audio follower is shown at 60 fps as a 15 Hz wobble
that isn't in the music. Exports at 24 or 30 fps fold even more.

**Prior art** (full table: `docs/prior-art/2026-11-23-flicker-free-pixels.md`):

| Source | What it shows | Gap this study fills |
|---|---|---|
| Dorn, Barnes, Lawrence, Weimer, PG 2015 | Band-limited procedural shaders computed analytically, in **space** | No time dimension |
| Yang & Barnes, EG 2018 | A compiler smooths shader programs with a Gaussian in **space** (input σ = half a pixel); "animation" appears only as test shaders rendered per frame | Time is not smoothed; no factor is predicted; no external modulation |
| Yang, Nehab, Sander, "Amortized Supersampling" | Reuses shading across frames for procedural shaders; says it cannot handle arbitrary temporal changes | Reuse, not prediction; breaks exactly on fast change |
| Engine TAA and motion-vector blur (Unity, Unreal docs and forums) | Temporal accumulation along motion vectors; animated textures blur or ghost under TAA | No motion vectors exist for a procedural pattern changing in place |
| Stroboscopic-effect background (Blur Busters; wagon-wheel effect) | Explains the artefact | No method |

Not found: a compiler or tool that predicts temporal aliasing of a procedural kernel from its code,
including inputs modulated by audio, and picks a shutter from it. Absence in a search is not proof of
absence.

## 3. Scope

| In | Out |
|---|---|
| Field Pixel kernels: `t`, `dt`, `frame`, `age`, knobs (params) and how they are modulated | Formula and Shadertoy nodes (GLSL, not Field) |
| Temporal aliasing only: the oracle uses the same pixel centres, so spatial aliasing cancels out | Spatial bandlimiting (covered by Dorn 2015, Yang & Barnes 2018) |
| Modulated knobs: LFO, envelope, audio follower, beat clock, with their bandwidth read from the upstream node | Image / video inputs (already sampled content) |
| Frame rates 60 (live), 30 and 24 (export) | Kernels with pixel `state` (ping-pong feedback): sub-frames would change their meaning |
| A research rig that renders sub-frames and averages them (test code), then report-only prediction | Turning a shutter on in the live app or the exporter: an enhancement that needs owner approval after the results |
| | 3D render path (`Render3D`), which has its own motion blur (realtime-engine G2) |

## 4. Existing constraints

| Constraint | Consequence |
|---|---|
| M2, 8 GB, one GPU shared with the app | Oracle renders at 640x360 for the corpus; 1080p only for the clips and the cost numbers (H2) |
| Pixel kernels compile to GLSL only; no CPU evaluator for the pixel domain was found | The predictor works on Field IR (static), not by running the interpreter as the audio study did. A CPU evaluator would be new code (trajectory choice, section 9) |
| Headless `--frame <patch> <t> <png>` renders any time t | The oracle can render sub-frame times on the real GPU path without new app code; a batched self-test rig is faster and is phase 0 work |
| How modulated knobs are sampled per frame (value at frame time, or something else) is **not yet checked** | Phase 0 confirms it in code before any modulated kernel is scored |
| Pixel `state` is capped (4 declarations) | `state` kernels are out of scope anyway |
| Research standard | Self-written presets are calibration only; "confirmed" needs a held-out set |
| Owner rule: show outputs, not scores | Every result ships with the clips and a contact sheet, plus a blind check (H4) |

### Threats to validity known before data
- A dB error is a proxy for what an eye sees; H4 is the check that it matches.
- Display-referred (sRGB) vs linear-light averaging gives different "ideal" frames; fixed in D2.
- Modulator bandwidth read from a node (e.g. LFO rate) can be wrong when that node is itself modulated;
  such chains are flagged and scored separately.

## 5. Hypothesis

Time enters a pixel kernel through a few roads: `t` (and `frame`, `age`) and modulated knobs. Each
operation widens the temporal spectrum in a way the code shows: `sin(w*t)` puts energy at w; `uv + v*t`
turns spatial frequency into temporal frequency at speed v; `fract`, `floor`, `step` and comparisons make
jumps whose tails fall about 6 dB per octave; smooth functions fall fast. The aliasing study confirmed this
smoothness-order rule for audio (174 of 174 informative kernels). The same rule applied to time, plus the
bandwidth of each modulator, predicts the flicker and the shutter factor needed.

| ID | Hypothesis | Metric and bar | Kill criterion | Held-out validation |
|---|---|---|---|---|
| H1 | **The analysis predicts** | Predicted factor F̂ equals the oracle's needed F, or is one step above, on ≥ 90% of informative kernels, and below it on ≤ 5%. Spearman ρ ≥ 0.8 between predicted and measured flicker at F = 1 | < 90%, or > 5% under, or ρ < 0.8 | Blind set B, scored once |
| H2 | **Per-kernel choice pays** | With the target met on every kernel, rendering at F̂ costs ≥ 40% less GPU time (geometric mean) than the smallest fixed F that meets it on all kernels | < 40% saving | Sets L, G, B at 1080p |
| H3 | **Reading the modulators matters** | On the modulated set M, the modulation-aware predictor meets H1's bar, and beats a modulation-blind one (knobs assumed constant) by ≥ 20 points of "right or one above" | < 20 points better | M built from B kernels |
| H4 | **People can see it** | Owner, blind, 20 clip pairs (point-sampled vs F̂ shutter, random sides): picks the shutter clip as less flickery ≥ 15 / 20 (binomial p = 0.021) | < 15 / 20 | 20 kernels from B, not seen before |

## 6. Baseline

Recorded once, before the predictor is written, at a pinned commit. Not re-measured later.

**Corpora**

| Set | What | Size | Role |
|---|---|---|---|
| P | Shipped Field Pixel presets that use `t` | all of them | Calibration; also "how much do our own presets flicker today" |
| L | Test shaders described in the Dorn and Yang & Barnes papers (checkerboard with ripples, animated sine wave, animated ripples, fire), rewritten in Field from the papers' descriptions | ~10 | Calibration |
| G | Generated kernels: random compositions of `sin`, `fract`, `floor`, `step`, `smoothstep`, `abs`, `mod` over `uv` and `t`, with speeds from slow to past Nyquist | ≥ 200, fixed seed | Calibration |
| B | Blind: same generator, different seed and settings (D4), generated after the lock | ≥ 200 | Held-out |
| M | B kernels with 1-2 knobs driven by an LFO (0.1-200 Hz), an envelope, an audio follower on real clips, or the beat clock | ≥ 100 | H3 |

**Oracle.** For each kernel and frame rate, render 64 sub-frames per frame on the real GPU path and
average them with the shutter in D1. Flicker at factor F = RMS over pixels and 4 s of frames of
(F-sample render − oracle), in display values 0-1, as dB. "Needed F" = smallest F in {1, 2, 4, 8, 16}
under the target (D3). "Informative" = kernels whose needed F is not 1 at every frame rate.

**Baseline numbers recorded**

| # | Number | Why |
|---|---|---|
| B1 | Flicker at F = 1 (today) for every kernel at 60, 30, 24 fps | The size of the problem, incl. our own presets |
| B2 | GPU ms per frame at F = 1, 2, 4, 8, 16, 1080p, per kernel | Denominator for H2 |
| B3 | The smallest fixed F that meets the target on all of L+G, and on B | H2's competitor |
| B4 | How modulated knobs reach the shader per frame (code reading, `file:line`) | Fixes the model of modulated inputs before M is scored |

## 7. Success metric to be achieved

| Hypothesis | Bar | Verdict rule |
|---|---|---|
| H1 | ≥ 90% right or one above, ≤ 5% under, ρ ≥ 0.8 | Confirmed only if B also passes |
| H2 | ≥ 40% less GPU time than the best fixed F | On B at 1080p |
| H3 | ≥ 20 points better than modulation-blind, and H1's bar on M | Both |
| H4 | ≥ 15 / 20 blind picks | One session, owner only |

The study ships as research when H1 and H4 pass. H2 decides whether per-kernel choice is worth it over one
fixed shutter (it may not be, as in the audio study). H3 decides whether the Infinite-specific part
(reading modulators) is needed.

### Held-out validation (Blind set B, scored once)

Predictor (`scripts/predictor.py`), scorer (`scripts/score_h1.py`), and calibration constants (`data/model_cal.json`, fit only on P + G) were locked at commit `b0c89c503d6f5532439186cfe396833027f7fdc5` **before** blind set B (`corpus/B.json`, D4: seed `20261123`, 200 kernels, up to 6 ops deep, 60 kernels with `uv + v*t` motion terms) was generated or rendered. Scored once (`data/phase4-B.csv`, `data/phase4-B-pred.csv`): **H1 passes on blind set B** (92.75% right or one step above, 0.24% under, Spearman ρ = 0.8023 across 138 informative kernels / 414 rows). H2 (8.41% saving on B vs 40% bar), H3 (+11.58 pp lift on M vs 20 pp bar), and H4 (**8 / 20** blind picks vs ≥ 15 / 20 bar, one-sided binomial p = 0.8684) all **fail as registered**. Per Section 7 ("The study ships as research when H1 and H4 pass"), the study is closed as `killed` and published transparently as a negative/mixed result.

**Deliverables**
- `data/`: per kernel and frame rate: flicker at each F, needed F, predicted F̂, GPU ms.
- Contact sheet of the 20 worst kernels (point-sampled vs F̂, stills and clips), and the H4 clip pairs.
- `scripts/`: generator, oracle rig, scorer, table builder; `kick-the-tires.sh` under 5 minutes.
- A Web Lab Note with the before/after clips.

## Decisions needed at sign-off

| ID | Decision | Recommendation |
|---|---|---|
| D1 | Oracle shutter | 360° box (the whole frame interval), as live visuals have no film convention; 180° also reported for the exports |
| D2 | Where sub-frames are averaged | In linear light (as light mixes in a camera), then encoded to sRGB; error measured on display values |
| D3 | Flicker target | −40 dB RMS (about 2.5 / 255 of an 8-bit grey level). H4 checks whether that is the visible line |
| D4 | Blind set B | Seed 20261123, up to 6 ops deep (G stops at 4), 30% of kernels with `uv + v*t` motion terms |

## 8. Best and optimised methodology

**Phase 0, B4 — How modulated knobs and time reach the shader (code reading, verified 2027-01-01):**
1. `src/app/frame/CookFrame.cpp:174–194` (`ApplyModulationAndPalette`): Once per frame on the main thread, calls `Transport::Instance().BeginFrameClock()`, pinning a single frame timestamp, then evaluates every modulator (LFO, envelope, audio follower, beat clock) once at that timestamp and writes the scalar result into each bound `ParamRef` (for `FieldPixelNode`, `Field::ParamEntry::value` in `mParamTable`).
2. `src/nodes/FieldPixelNode.cpp:1443–1458`: Reads one scalar `clock = Transport::Instance().Seconds()` and `dt = clock - mLastEvalT` per frame, and evaluates CPU-hoisted prologue expressions once per frame.
3. `src/nodes/FieldPixelNode.cpp:1477–1517`: Uploads `clock` (`mLocT`), `dt` (`mLocDt`), `frame`, `age`, hoisted values, and every `mParamTable.Find(slot.varName)->value` via `glUniform1f` — **once per frame, point-sampled, with zero sub-frame averaging**.

**Phase 0, Oracle & Corpora (`scripts/extract_presets.py`, `scripts/gen_kernels.py`, `scripts/oracle.py`):**
- **Exact sub-frame rendering on the real GPU path:** Headless `--frame` steps `Transport` in integer `1/fps` increments (max 240 fps). For stateless kernels (Section 3 scope), `scripts/oracle.py` rewrites bare `t` to `(t_frame + (t * 60.0 + 0.5) / (64.0 * fps))` in a temporary `.inf` wrapper and renders all 64 sub-frames in one `--isolated --frame ... --fps 60` pass on Infinite's real OpenGL shader, averaging in linear light (D2) for both 360° (D1) and 180° shutters and scoring $F \in \{1, 2, 4, 8, 16\}$ against the 64-sample oracle on display sRGB RMS (D3 target: −40 dB).
- **Corpus P (`corpus/P.json`):** Extracted all 45 shipped `FieldPixelNode::Presets()` entries from `src/nodes/FieldPixelNode.cpp` — **22 in scope** (use time, no `state`, no `input pixel image`; 6 excluded for `state`, 9 for `input pixel image`, 14 static).
- **Corpus G (`corpus/G.json`):** Generated 200 calibration kernels (fixed seed `20261122`, depth 1–4, speeds 0.25–80 Hz; 164 with discontinuous ops, 66 with speed ≥ 12 Hz). Blind set B (D4) is intentionally **not** generated yet (locked until the predictor is written).

## 9. Proposed solution trajectories

- **T1 (built & tested in Phase 1 — `scripts/predictor.py`):** Static interval + temporal-derivative + jump-crossing abstract interpretation over Field Pixel source (`lo/hi` interval bounds, continuous derivative `rate = |dx/dt|`, discontinuous crossing `jump_rate` & `jump_amp`, continuity healing when `abs(sin(fract(x)*pi))` or `sin(fract(x)*2*pi)` maps endpoints 0 and 1 to the same value, and smoothstep RMS slope $\sqrt{1.2/\text{span}}$). Predicts 360° box-shutter RMS over $\Delta t = 1/(F\cdot\text{fps})$ as $\sqrt{(c_s \min(\text{cap}, \text{rate}\cdot\Delta t))^2 + (c_j \cdot \text{jump\_amp}\cdot\sqrt{\min(1, \text{jump\_rate}\cdot\Delta t)})^2}$. Calibrated on P + G only (`data/model_cal.json`: `c_smooth=0.4`, `c_jump=0.5`, `amp_cap=0.35`, `db_margin=2.0 dB`).
- **T2 (next step for real artist presets P):** Full Field IR / CFG pass handling `for` loops, multi-layer blend weights, and vector/SDF expressions so artist shaders match G/B accuracy.

## 10. Benchmarking against the baseline

**Phase 0 baseline B1 & B3 on Corpus P (`data/phase0-P.csv`, `data/provenance.json`, 640×360, 4 sampled frames over [0.5, 3.5] s × 64 sub-frames = 256 sub-frames per preset × fps, Apple M2 8 GB):**

| Frame rate | Presets exceeding −40 dB at F=1 (360° shutter) | Worst shipped presets at F=1 | Smallest fixed F covering all 22 presets (B3 on P) |
|---|---|---|---|
| **60 fps** (live) | **4 / 22** | `P-38 Retro Synthwave Grid` (−32.3 dB, F=4), `P-39 Japanese Great Wave` (−33.9 dB, F=4), `P-32 Bioluminescent Jellyfish` (−36.5 dB, F=2), `P-03 Voronoi Caustics` (−40.0 dB, F=2) | **F = 4** (18/22 need F=1) |
| **30 fps** (export) | **10 / 22** | `P-38` (−26.9 dB, F=8), `P-39` (−30.9 dB, F=4), `P-32` (−31.5 dB, F=4), `P-03` (−34.1 dB, F=2), `P-36` (−36.4 dB, F=2), `P-22` (−37.6 dB, F=2), `P-14` (−37.9 dB, F=2) | **F = 8** (12/22 need F=1, 7/22 need F=2) |
| **24 fps** (film) | **14 / 22** | `P-38` (−25.3 dB, F=8), `P-39` (−29.9 dB, F=4), `P-32` (−30.1 dB, F=4), `P-03` (−32.2 dB, F=4); 10 more presets need F=2 | **F = 8** (8/22 need F=1, 10/22 need F=2) |

**Phase 1 H1 evaluation (`scripts/predictor.py` + locked `data/model_cal.json`, commit `b0c89c503`):**

| Corpus | Role | Informative kernels (rows) | Exact | One above | Right or +1 (bar ≥ 90%) | Under (bar ≤ 5%) | Spearman ρ (bar ≥ 0.80) | H1 verdict |
|---|---|---:|---:|---:|---:|---:|---:|---|
| **G** (`phase0-G.csv`, 160×90) | Calibration | 165 (495) | 388 | 63 | **91.11%** | **0.81%** (4) | **0.8017** | Calibration pass |
| **B** (`phase4-B.csv`, 160×90, D4) | **Held-out blind (scored once)** | **138 (414)** | **325** | **59** | **92.75%** | **0.24%** (1) | **0.8023** | **CONFIRMED (PASS)** |
| **P** (`phase0-P.csv`, 640×360) | Shipped artist presets | 14 (42) | 8 | 11 | 45.24% | 9.52% (4) | 0.6200 | Gap (loops/palettes) |

**Phase 2 H2 evaluation (1920×1080 GPU cost & geometric-mean saving vs. smallest fixed F, `scripts/bench_h2.py`, `data/phase2-cost-P.csv`, `data/phase2-h2-summary.json`):**

Measured pure 1920×1080 GPU ms/pass on all 22 shipped presets (P) via differential unrolling (1× vs 16×, Apple M2): heaviest presets are `P-02 Perlin fBm` (**10.78 ms/pass**, needs `F=1` — fixed `F=8` would cost **86.3 ms/frame**), `P-03 Voronoi Caustics` (**5.17 ms/pass**), `P-23 Quasicrystal` (**1.63 ms**), `P-30 Robot` (**1.62 ms**), `P-31 Nebula` (**1.62 ms**), and `P-38 Retro Synthwave Grid` (**1.45 ms**).

| Corpus | Fixed F (B3: 60 / 30 / 24 fps) | Locked predictor F̂ saving (95% CI) | Oracle F ceiling saving (95% CI) | H2 verdict (bar ≥ 40%) |
|---|---|---|---|---|
| **B** (200 blind, D4) | 16 / 16 / 16 | **8.41%** `[5.61%, 11.42%]` | **64.97%** `[61.40%, 68.21%]` | **FAILS as registered** (constant-collapse & `F=8→16` margin) |
| **G** (200 calibration) | 16 / 16 / 16 | **19.34%** `[15.52%, 23.33%]` | **56.77%** `[52.75%, 60.41%]` | Calibration fail (oracle ceiling passes) |
| **P** (22 shipped presets, 1080p) | 4 / 8 / 8 | **44.46%** `[28.52%, 57.29%]` | **76.28%** `[72.52%, 79.31%]` | Passes on real presets (46.8% @ 24 fps, 51.6% @ 30 fps, 33.6% @ 60 fps) |

**Phase 3 H3 evaluation (Modulated set M, 100 blind-set kernels wired to 1–2 modulators, locked at `7fbc8d558`, `data/phase3-M.csv`, `data/phase3-h3-summary.json`):**

| Predictor | Informative kernels (rows) | Exact | One above | Too high | Under (bar ≤ 5%) | Right or +1 (bar ≥ 90%) | Spearman ρ (bar ≥ 0.80) | H3 verdict |
|---|---:|---:|---:|---:|---:|---:|---:|---|
| **Modulation-aware** | 95 (285) | 176 | 44 | 65 | **0.00%** (0) | 77.19% | 0.3244 | **FAILS as registered** (+11.58 pp lift < 20 pp bar; misses H1 bar on M) |
| **Modulation-blind** | 95 (285) | 147 | 40 | 43 | **19.30%** (55) | 65.61% | 0.2538 | Unsafe (19.3% under-prediction) |

**Phase 4 H4 evaluation (Owner blind 20-pair viewing check at 24 fps, `data/h4-manifest.json`, `data/h4-result.json`, `results/contact-sheet.png`):**

| Judge | Blind pairs (24 fps, seed `20261125`) | Shutter picked | Pass bar | One-sided binomial p | H4 verdict |
|---|---:|---:|---:|---:|---|
| **Owner (`namansoni`)** | 20 (from blind set B) | **8 / 20** | ≥ 15 / 20 | **0.8684** | **FAIL (KILLED)** |

## 11. Critique
- **H1 holds on blind set B (92.75% right-or-one-above, 0.24% under, ρ = 0.8023)**, including deeper 6-op chains and 30% `uv + v*t` motion terms unseen during calibration.
- **H4 fails decisively (8 / 20 vs. ≥ 15 / 20 bar, one-sided binomial p = 0.8684) — and exposes a fundamental construct flaw in the 360° box-shutter + −40 dB RMS metric:**
  1. **Contrast washout on fast synthetic patterns:** On extreme-aliasing pairs (e.g., Trial 20, `B-115`, −8.86 dB at `F=1`), a 360° linear-light box shutter (`F=16`) mathematically removes temporal aliasing by averaging fast-moving high-contrast bars into near-flat grey, whereas point sampling (`F=1`) keeps crisp black/white contrast. To the human eye, the shutter clip looks washed out rather than "cleaner".
  2. **Sub-threshold differences on moderate pairs:** On milder pairs, the owner noted many clips looked visually indistinguishable at 24 fps — meaning −40 dB RMS over-triggers relative to the human flicker threshold.
  3. **Product takeaway:** Shipping an automatic 360° temporal box shutter driven by a −40 dB RMS target would actively degrade fast graphic shaders while spending extra GPU time on invisible differences. Killing the study before any app integration saved real engineering and UX debt.
- **H2 fails as registered on blind set B (8.41% saving vs. 40% bar), even though the oracle ceiling is 64.97% on B and 76.28% on shipped presets P** (and the predictor itself saves 44.46% on P). Two concrete causes explain the 56 pp gap on B: (1) 62 of 200 blind kernels collapse to a constant output via nested `step`/`floor` chains (`needed_F = 1`), which our static AST cannot prove constant and conservatively assigns `F = 16`; (2) the `+2.0 dB` safety margin pushes borderline `F = 8` kernels to `F = 16`.
- **H3 fails as registered (+11.58 pp lift vs. 20 pp bar, 77.19% right/+1, ρ = 0.3244), but proves modulator-reading is essential for safety:** the modulation-blind predictor under-predicts **19.30%** of modulated rows (55/285), whereas reading the upstream modulator eliminates under-prediction completely (**0.00%**, 0/285). Over-conservative additive peak rates on combined modulators (`too_high = 65/285`) compressed Spearman ρ and kept right/+1 below 90%.
- **Real artist presets (Corpus P) expose the parser limit:** the line-by-line Python AST pass skips `for` loops and multi-layer blend/mask attenuation, causing conservative over-prediction (19/42 too high) and 4/42 under-predictions on loop-driven presets.
- **Oracle resolution & sampling:** Corpus G, B, and M were rendered at 160×90 (2 frames: 0.75 s, 2.25 s) to fit the 8 GB M2 budget; a 5-kernel parity check against 640×360 agreed within ~0.1 dB (0.5 dB on 1 borderline kernel), though very slow jumps (< 0.1 px/frame) can sit between pixel centers on coarse grids.

## 12. Next steps
1. **Do not ship an automatic 360° temporal box shutter in Infinite.** Per Section 7, H4 failed (8 / 20), so this study closes as `status: killed` with zero app-code changes.
2. **Publish transparently as a negative/mixed Web Lab Note (`web/note.md`, `web/references.json`):** Document both the positive result (H1 static temporal-aliasing prediction works on unseen kernels, 92.75% right/+1) and the negative perceptual result (H4 8/20: 360° box-shutter averaging washes out fast high-contrast procedural patterns).
3. **If revisited in a future study:** Replace the 360° box shutter + raw −40 dB RMS target with a perceptual flicker metric (e.g., temporal contrast sensitivity / FLIP-video) and a shorter shutter angle (≤ 180° or artist-controlled motion-blur exposure) evaluated on real artist presets (`FieldIR` pass with loop & constant-collapse analysis).
