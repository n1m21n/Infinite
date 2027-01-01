---
description: "Can a static compiler pass predict temporal flicker in procedural Field Pixel shaders and choose the cheapest shutter factor automatically? Pre-registered study across 22 shipped presets, 200 calibration kernels, 200 blind kernels, and 100 modulated kernels: H1 passes on blind set B ({{h1Right}} right or +1, {{h1Under}} under, Spearman rho 0.8023), while H2, H3, and the H4 blind viewing test ({{h4Score}}, p = {{h4P}}) fail as registered—showing that a 360-degree linear-light box shutter washes out fast high-contrast procedural patterns."
seo_title: "Flicker-free music-driven visuals | Infinite Research"
keywords: "temporal aliasing, procedural shaders, motion blur, supersampling, Field language, audio-reactive visuals, static analysis, GPU rendering"
series: "Infinite Research · Technical Report 5"
version: "1.0"
prereg_commit: "5a005b46"
outcome: "Killed (negative/mixed result) · H1 confirmed on blind B ({{h1Right}}) · H4 blind eye test failed ({{h4Score}})"
abstract: "Procedural pixel shaders evaluated once per frame strobe and alias whenever patterns or audio-driven knobs move faster than half the frame rate. Rendering every frame with a fixed 8x or 16x temporal shutter eliminates the flicker, but wastes GPU time on slow shaders: on an Apple M2 at 1080p, Infinite's Perlin fBm preset costs 10.78 ms/pass and needs F=1, so a fixed 8x shutter would push it to 86.3 ms/frame (11.6 fps). We ask whether a static interval, temporal-derivative, and jump-crossing pass over Field Pixel code—combined with upstream modulator bandwidth—can predict flicker and pick the cheapest shutter factor F in {1, 2, 4, 8, 16}. Across 22 shipped Field Pixel presets (Corpus P), 4/22 exceed -40 dB RMS at 60 fps, 10/22 at 30 fps, and 14/22 at 24 fps (worst: Retro Synthwave Grid at -25.3 dB, needing F=8). Calibrated on P and 200 generated kernels (G) and locked before blind set B (200 unseen kernels, up to 6 ops deep, 30% uv+v*t motion) was generated, the predictor passes H1 on B: {{h1Right}} right or one step above, {{h1Under}} under, Spearman rho = 0.8023. H2 fails as registered on B ({{h2B}} geometric-mean saving vs 40% bar) because 62 nested step/floor chains collapse to constants that the AST cannot prove constant, though the oracle ceiling is {{h2BOracle}} on B and the locked predictor already saves {{h2P}} on real shipped presets P (oracle {{h2POracle}}). On 100 modulated blind kernels (M), reading upstream modulators eliminates under-prediction completely ({{h3UnderBlind}} -> {{h3UnderAware}}), though conservative additive rates limit the right/+1 lift to {{h3Lift}} (missing H3's 20 pp bar). Finally, in the pre-registered 20-pair blind viewing test at 24 fps (H4), the owner picked the shuttered clip only {{h4Score}} times (bar >= 15/20, p = {{h4P}}): on extreme-aliasing patterns, 360-degree box-shutter averaging washed crisp moving stripes into near-flat grey, while milder pairs were visually indistinguishable. We close the study as killed and do not ship an automatic 360-degree box shutter."
---

## Introduction

Infinite evaluates every Field Pixel shader once per frame at a single scalar timestamp `t`, uploading every modulated knob once per frame with zero sub-frame averaging (`CookFrame.cpp:174`, `FieldPixelNode.cpp:1443–1517`). When a pattern scrolls quickly or an LFO, envelope, or audio follower drives a knob faster than half the frame rate, temporal energy folds back into slow stroboscopic wobble—especially in 24 fps and 30 fps exports.

Prior band-limiting work for procedural shaders focuses on *spatial* antialiasing [@dorn2015; @yang2018] or temporal reuse that explicitly breaks under fast procedural change [@yang2009]. This study is the visual twin of Report 1 [@infinite_report1]: instead of predicting audio oversampling from Field Synth code, we predict temporal shutter factor F in {1, 2, 4, 8, 16} from Field Pixel code and wired modulators.

## Pre-registered hypotheses and verdicts

Every bar and kill rule was locked before running the blind evaluation. [[fig:hypotheses]] summarizes all four hypotheses.

<div data-fig="hypotheses"></div>

## Method and measurements

### Static interval, derivative, and jump-crossing pass (H1)

The locked predictor (`scripts/predictor.py`, commit `b0c89c503`) tracks value intervals `[lo, hi]` (so `fract` and `clamp` on already-`[0, 1]` expressions do not invent false discontinuities), continuous temporal derivative `rate`, discontinuous jump rate and height (`fract`, `floor`, `step`, `mod`), periodic wrap healing (`abs(sin(fract(x)*pi))`), and smoothstep RMS slope. Calibrated only on shipped presets P and 200 generated kernels G, it passes H1 on the unseen 200-kernel blind set B (**{{h1Right}}** right or +1, **{{h1Under}}** under, Spearman ρ = **0.8023**).

Across Infinite's 22 in-scope shipped presets (Corpus P), 4/22 exceed −40 dB RMS at 60 fps, 10/22 at 30 fps, and 14/22 at 24 fps (`Retro Synthwave Grid` −25.3 dB → `F=8`; `Japanese Great Wave` −29.9 dB → `F=4`; `Bioluminescent Jellyfish` −30.1 dB → `F=4`).

### 1080p GPU cost and savings (H2)

Pure 1920×1080 GPU pass times were measured on Apple M2 via differential unrolling (1× vs. 16×). Heaviest shipped presets are `Perlin fBm` (10.78 ms/pass, needs `F=1` — fixed `F=8` would cost 86.3 ms/frame) and `Voronoi Caustics` (5.17 ms/pass). As shown in [[fig:costs]], per-kernel prediction saves **{{h2P}}** on real shipped presets P (oracle **{{h2POracle}}**), but fails as registered on blind set B (**{{h2B}}** vs. 40% bar, oracle **{{h2BOracle}}**) because 62 nested `step`/`floor` chains collapse to constants that the AST cannot prove constant.

<div data-fig="costs"></div>

### Modulated inputs (H3)

On 100 blind-set kernels wired to 1–2 modulators (LFO, envelope, audio follower, beat clock), reading upstream modulator bandwidth completely eliminates under-prediction (**{{h3UnderBlind}} → {{h3UnderAware}}**, [[fig:h3]]), but over-conservative additive peak rates cap the right/+1 lift at **{{h3Lift}}**, missing H3's 20 pp bar.

<div data-fig="h3"></div>

## Why the 360° box shutter failed the human eye (H4)

In the pre-registered 20-pair blind viewing test at 24 fps (randomized sides, [[fig:contact]]), the owner picked the shuttered clip only **{{h4Score}}** times (pass bar ≥ 15/20, one-sided binomial p = **{{h4P}}**).

<div data-fig="contact"></div>

Two clear visual mechanisms explain why a mathematically "correct" −40 dB 360° linear-light box shutter fails human preference:

1. **Contrast washout on fast graphic patterns:** On extreme-aliasing pairs such as Trial 20 (`B-115`, −8.86 dB at `F=1`), a 360° box shutter (`F=16`) removes temporal aliasing by averaging fast-moving black-and-white stripes into near-flat grey. Point sampling keeps crisp black/white contrast, which the eye prefers.
2. **Sub-threshold differences on milder pairs:** On moderate pairs, many clips looked visually indistinguishable at 24 fps, meaning −40 dB RMS over-triggers relative to the human flicker threshold.

## Conclusion and next steps

Per Section 7 of the pre-registration, H4's failure closes this study as **killed** with zero app-code changes: shipping an automatic 360° temporal box shutter driven by raw −40 dB RMS would wash out fast procedural graphics while spending extra GPU time on invisible differences. If temporal antialiasing is revisited in Infinite, it should target a perceptual flicker metric and a shorter shutter angle (≤ 180° or artist-controlled exposure) compiled directly on `FieldIR`.
