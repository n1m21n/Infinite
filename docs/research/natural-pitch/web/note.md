---
description: "Can Infinite tune a solo vocal onto the note while keeping vibrato, scoops, and formants intact? Evaluated across 80 VocalSet clips (40 tuning + 40 held-out singers): single-ratio F0 shifting keeps partials harmonic ({{dpwPartial}} cents vs. Key-Snap {{ksPartial}} cents, H1 confirmed), Dynamic Pitch Warping tunes held notes to {{dpwHeld}} cents with half Key-Snap's motion error and {{dpwGateUnv}} unvoiced gate violations, while PSOLA formant distance ({{psolaDnEnv}}–{{psolaUpEnv}} dB) and fry-take F0 errors miss their bars."
seo_title: "Natural vocal pitch correction | Infinite Research"
keywords: "vocal pitch correction, TD-PSOLA, Dynamic Pitch Warping, YIN, pYIN, VocalSet, formant preservation, vibrato, audio DSP"
series: "Infinite Research · Technical Report 7"
version: "1.0"
prereg_commit: "2cd746ae"
outcome: "Validated (mixed) · H1 holds ({{dpwPartial}} c) · H2 holds on held notes ({{dpwHeld}} c) · H3/H4 miss narrowly · H5 untested"
abstract: "Infinite's shipped Key-Snap node snaps each spectral peak independently to the nearest semitone, pulling a voice's 5th and 7th harmonics apart (11.9–13.8 cents off harmonic) and flattening expressive motion. We test whether a single-F0 YIN tracker with a voicing gate, Dynamic Pitch Warping (correcting each note's centre while preserving vibrato and scoops around it), and TD-PSOLA shifting can tune solo vocals naturally. Across 40 tuning clips and 40 held-out singer clips from VocalSet (straight, vibrato, and vocal-fry takes), H1 holds cleanly: single-ratio shifting keeps partials harmonic at {{dpwPartial}} cents vs. {{ksPartial}} cents for Key-Snap. H2 is mixed: DPW studio tunes held notes (>= 0.4 s) to {{dpwHeld}} cents (bar <= 5 cents) with vibrato ratio 1.00 and half Key-Snap's motion error ({{dpwMotion}} vs. {{ksMotion}} cents), while short passing notes keep overall note error at {{dpwAll}} cents. H3 misses its 2 dB bar narrowly: TD-PSOLA at +-4 semitones holds spectral envelope distance to {{psolaDnEnv}}–{{psolaUpEnv}} dB (2.5x better than Infinite's Pitch Shifter at 5.1–5.3 dB). H4 holds on the unvoiced gate ({{dpwGateUnv}} violations) but fails on gross F0 error on held-out vocal-fry takes (2.15–2.93% vs. 2% bar). H5 (real-time C++ budget) and blind owner listening were left untested when the study closed."
---

## Introduction

Classic pitch correctors face a structural trade-off: snapping spectral peaks individually breaks vocal harmonicity, while fast single-speed retuning flattens vibrato and scoops. Infinite's existing `KeySnapKernel` shifts peaks independently (leaving partials 12–14 cents off harmonic), and neither of Infinite's pitch shifters tracks notes or preserves formants.

We built and evaluated a two-mode Python reference—**DPW studio** (centred look-ahead) and **DPW live** (causal)—combining YIN F0 tracking [@yin2002], a voicing/sibilance gate, Dynamic Pitch Warping (separating note-centre error from vibrato/scoop motion), and TD-PSOLA formant-preserving shifting [@psola1990], benchmarked against independent pYIN ground truth [@pyin2014] on 80 clips from VocalSet [@vocalset2018].

## Pre-registered hypotheses and verdicts

The method was frozen at commit `7fd0b993` and scored once on 40 unseen singer clips (`female6–9`, `male6–11`). [[fig:hypotheses]] summarizes all five hypotheses across both tuning and held-out sets.

<div data-fig="hypotheses"></div>

## Held-out results on 40 unseen VocalSet clips

[[fig:heldout]] reports medians across all 40 held-out natural takes (`data/heldout-metrics.json`):

<div data-fig="heldout"></div>

### Key takeaways

1. **Harmonicity (H1 — holds):** Moving every partial by one F0 ratio keeps partials at **{{dpwPartial}} cents** off harmonic (essentially identical to dry input at 1.39 cents), compared to **{{ksPartial}} cents** for Key-Snap.
2. **Note centres vs. expressive motion (H2 — mixed):** On held notes (≥ 0.4 s), DPW studio reaches **{{dpwHeld}} cents** (under the 5-cent bar) while preserving vibrato depth (ratio 1.00) and cutting motion error in half (**{{dpwMotion}}** vs. **{{ksMotion}}** cents for Key-Snap). Short passing notes under 0.4 s leave overall note error at **{{dpwAll}} cents**.
3. **Formants (H3 — fails narrowly):** TD-PSOLA at ±4 semitones keeps spectral envelope distance at **{{psolaDnEnv}}–{{psolaUpEnv}} dB**—just above the 2.0 dB bar, yet 2.5× cleaner than Infinite's Pitch Shifter (5.1–5.3 dB).
4. **Voicing gate vs. vocal fry (H4 — gate holds, F0 fails):** Unvoiced frames see **{{dpwGateUnv}}** false corrections, but gross F0 error rises to 2.15–2.93% on held-out vocal-fry takes (bar ≤ 2%).

## Threats to validity and next steps

- **Offline Python reference:** H5 (≤ 12 ms latency, ≤ 2% CPU per voice at 128 samples) requires a C++ port before any live DAW node ships.
- **No blind listening yet:** Ten randomized A/B listening pairs (`DPW studio` vs. `Key-Snap`) were generated, but the owner closed the study without blind listening; no perceptual claim is made.
- **Single corpus:** VocalSet contains dry conservatory singing; pop takes with reverb, breathiness, or vocal doubling are not covered.
