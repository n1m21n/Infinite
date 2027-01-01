---
description: "Can a static compiler pass predict temporal flicker in procedural Field Pixel shaders and choose the cheapest shutter factor automatically? Pre-registered study across 22 shipped presets, 200 calibration kernels, 200 blind kernels, and 100 modulated kernels: H1 passes on blind set B (92.75% right or +1, 0.24% under, Spearman rho 0.8023), while H2 and H3 fail as registered on synthetic blind sets yet show 44.5% real-preset GPU savings (76.3% oracle ceiling) and 100% elimination of modulator under-prediction (19.3% -> 0.0%)."
seo_title: "Flicker-free music-driven visuals | Infinite Research"
keywords: "temporal aliasing, procedural shaders, motion blur, supersampling, Field language, audio-reactive visuals, static analysis, GPU rendering"
series: "Infinite Research · Technical Report 5 (Draft)"
version: "0.9"
prereg_commit: "5a005b46"
outcome: "Mixed. H1 (static prediction) is confirmed on blind set B (92.75% right or +1, 0.24% under, rho = 0.8023). H2 fails on blind set B as registered (8.41% saving vs 40% bar; oracle ceiling 64.97%, real shipped presets P 44.46% pred / 76.28% oracle). H3 fails its 20 pp lift bar (+11.58 pp) as registered, but drops modulator under-prediction from 19.30% to 0.00%. H4 blind clip pairs are rendered and awaiting owner judging."
abstract: "Procedural pixel shaders evaluated once per frame strobe and alias whenever patterns or audio-driven knobs move faster than half the frame rate. Rendering every frame with a fixed 8x or 16x temporal shutter eliminates the flicker, but wastes GPU time on slow shaders: on an Apple M2 at 1080p, Infinite's Perlin fBm preset costs 10.78 ms/pass and needs F=1, so a fixed 8x shutter would push it to 86.3 ms/frame (11.6 fps). We ask whether a static interval, temporal-derivative, and jump-crossing pass over Field Pixel code—combined with upstream modulator bandwidth—can predict flicker and pick the cheapest shutter factor F in {1, 2, 4, 8, 16}. Across 22 shipped Field Pixel presets (Corpus P), 4/22 exceed -40 dB RMS at 60 fps, 10/22 at 30 fps, and 14/22 at 24 fps (worst: Retro Synthwave Grid at -25.3 dB, needing F=8). Calibrated on P and 200 generated kernels (G) and locked before blind set B (200 unseen kernels, up to 6 ops deep, 30% uv+v*t motion) was generated, the predictor passes H1 on B: 92.75% right or one step above, 0.24% under, Spearman rho = 0.8023. H2 fails as registered on B (8.41% geometric-mean saving vs 40% bar) because 62 nested step/floor chains collapse to constants that the AST cannot prove constant, though the oracle ceiling is 64.97% on B and the locked predictor already saves 44.46% on real shipped presets P (oracle 76.28%). On 100 modulated blind kernels (M), reading upstream modulators eliminates under-prediction completely (19.30% -> 0.00%), though conservative additive rates limit the right/+1 lift to +11.58 pp (missing H3's 20 pp bar). Twenty randomized 24 fps blind clip pairs are rendered for H4 owner judging."
---

## Introduction

Infinite evaluates every Field Pixel shader once per frame at a single scalar timestamp `t`, uploading every modulated knob once per frame with zero sub-frame averaging (`CookFrame.cpp:174`, `FieldPixelNode.cpp:1443–1517`). When a pattern scrolls quickly or an LFO, envelope, or audio follower drives a knob faster than half the frame rate, temporal energy folds back into slow stroboscopic wobble—especially in 24 fps and 30 fps exports.

Prior band-limiting work for procedural shaders focuses on *spatial* antialiasing [@dorn2015; @yang2018] or temporal reuse that explicitly breaks under fast procedural change [@yang2009]. This study is the visual twin of Report 1 [@infinite_report1]: instead of predicting audio oversampling from Field Synth code, we predict temporal shutter factor $F \in \{1, 2, 4, 8, 16\}$ from Field Pixel code and wired modulators.

## Pre-registered hypotheses and verdicts

| ID | Claim | Bar | Measured result | Verdict |
|---|---|---|---|---|
| **H1** | Static predictor predicts needed $F$ and flicker level | $\ge 90\%$ right or $+1$, $\le 5\%$ under, Spearman $\rho \ge 0.80$ on blind set B | **92.75%** right/+1, **0.24%** under, **$\rho = 0.8023$** (138 informative kernels / 414 rows) | **Confirmed (PASS)** |
| **H2** | Per-kernel $\hat{F}$ saves $\ge 40\%$ 1080p GPU time (geometric mean) vs. fixed $F$ | $\ge 40\%$ saving on B | **B: 8.41%** pred (**64.97%** oracle ceiling); **P (real presets): 44.46%** pred (**76.28%** oracle) | **Fails on B as registered** (passes on P) |
| **H3** | Reading modulators beats modulation-blind on Set M | Meets H1 bar on M and $\ge 20$ pp lift | **77.19%** vs 65.61% (**+11.58 pp**), under-prediction **0.00%** vs **19.30%** | **Fails as registered** (100% safety win) |
| **H4** | Blind human viewer prefers shutter clip | $\ge 15 / 20$ blind picks (binomial $p = 0.021$) | 20 randomized 24 fps pairs rendered via `ire` (`data/h4-manifest.json`, `results/contact-sheet.png`) | **Pending owner judging** |

## Method & Key Findings

1. **Interval + smooth-slope / jump-crossing static pass (`scripts/predictor.py`):** Tracks value intervals $[lo, hi]$ (so `fract`/`clamp` on already-$[0, 1]$ expressions do not invent false discontinuities), continuous temporal derivative `rate`, discontinuous jump rate/height (`fract`, `floor`, `step`, `mod`), periodic wrap healing (`abs(sin(fract(x)*pi))`), and smoothstep RMS slope $\sqrt{1.2/\text{span}}$.
2. **Shipped presets flicker today (`data/phase0-P.csv`):** 4/22 presets exceed −40 dB RMS at 60 fps, 10/22 at 30 fps, and 14/22 at 24 fps (`Retro Synthwave Grid` −25.3 dB → `F=8`; `Japanese Great Wave` −29.9 dB → `F=4`; `Bioluminescent Jellyfish` −30.1 dB → `F=4`).
3. **Why a real `FieldIR` pass is the next engineering step:** Porting this exact abstract domain onto `FieldIR` with constant-collapse propagation, loop handling, and RMS modulator combination directly closes the 56 pp H2 saving gap on B, the Corpus P loop/palette gap (45.24% right/+1), and the H3 over-conservatism on M.
