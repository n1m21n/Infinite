---
title: "Natural vocal pitch correction"
slug: "natural-pitch"
status: "phase-0-framing"
owner: "namansoni"
date: "2026-12-03"
prior_art: "docs/prior-art/2026-12-03-natural-pitch.md"
commit_sha: "2cd746ae"
---

# Natural vocal pitch correction

**Signed off by the owner on 2026-12-03, as written. Sections 1-7 are locked by this commit.**
Sections 8-12 are filled after sign-off. Candidate study C5 from `docs/research/stable-modulation`
section 12.

## 1. Goal

- Find out whether Infinite can tune a solo vocal onto the note while it still sounds like the same
  singer: vibrato, scoops and formants kept, nothing metallic or robotic.
- Output: this report plus two Python reference methods (live and studio). An in-app node only after
  the study, and only on the owner's approval.

## 2. Problem

| What exists | What it does to a voice |
|---|---|
| Key-Snap (`src/audio/dsp/KeySnapKernel.*`) | Snaps every spectral peak on its own. A voice's 5th and 7th harmonics sit about +14 and -31 cents off equal temperament, so the harmonics move apart and the voice turns inharmonic |
| Pitch Shifter, time-domain (`PitchShiftKernel.*`) | Shifts by one fixed amount, does not track notes, no formant handling |
| Pitch Shifter, spectral (`SpectralPitchShifter.*`) | Phase vocoder, good for chords, no formant handling |
| F0 tracking on the audio path | None. No voiced / sibilant / silence / fry gate |

## 3. Scope

- **In:** mono solo vocal, 44.1/48 kHz. F0 tracking with a fry-aware confidence gate; voiced / sibilant /
  silence gate; Dynamic Pitch Warping (correct each note's centre, keep the movement around it);
  formant-safe shifting (live: TD-PSOLA + LPC; studio: phase vocoder + true envelope).
- **Out:** polyphonic material, generating harmony voices, graphical note editing, ML models (DSP
  first), a shipped node.

## 4. Existing constraints

- No local builds or test suites on the 8 GB Mac: Python, the installed app's headless render, and CI.
- Clean room: GPL code may be read to understand, never copied; papers cited freely.
- The live path must pass RTSan (`feature/rtsan`) and the audio-thread rules, on all 3 platforms.
- Test audio: VocalSet (Wilkins et al., ISMIR 2018, CC BY 4.0; straight, vibrato, fry and breathy takes).
  The owner's own stems are optional.
- Audio quality is judged by the owner's ears on real renders, not by scores alone.

## 5. Hypotheses

| ID | Hypothesis |
|---|---|
| H1 | One F0, every partial moved by one ratio, keeps partials harmonic: deviation <= 3 cents, where Key-Snap is >= 10 cents on the same clips |
| H2 | Dynamic Pitch Warping gets note centres to <= 5 cents and keeps vibrato depth within +-20%; a classic retune-speed corrector cannot do both at any speed |
| H3 | Formant-safe shifting keeps the spectral envelope within 2 dB of the original up to +-4 semitones; plain shifting does not |
| H4 | The gate makes 0 corrections on unvoiced, sibilant and fry frames, with gross F0 error <= 2% of voiced frames |
| H5 | The live path fits <= 12 ms latency and <= 2% of one core per voice at a 128-sample block |

## 6. Baseline

Recorded once, before any method work, pinned to the commit in the front matter.

- Key-Snap and both Pitch Shifter modes on a fixed VocalSet subset, every H1-H4 metric.
- About 40 clips: 10 singers, mixing straight, vibrato, fry and sibilant-heavy takes.
- Two versions of each clip: natural (the singer's own drift) and synthetic (detuned by a known curve, so
  the right answer is known).
- F0 ground truth from an independent offline tracker (pYIN), never our own detector.

## 7. Success metrics

| Metric | Bar |
|---|---|
| Note-centre error after correction | median <= 5 cents |
| Vibrato depth ratio, after / before | 0.8 to 1.2 |
| Harmonic partial deviation | <= 3 cents |
| Envelope distance at +-4 semitones | <= 2 dB |
| Corrections on unvoiced / sibilant / fry frames | 0 |
| Gross F0 error | <= 2% |
| Live latency / CPU | <= 12 ms, <= 2% of one core per voice |
| Owner blind listening, ours vs Key-Snap | ours picked in >= 8 of 10 pairs |

## 8. Methodology

*(after sign-off)*

## 9. Solution trajectories

## 10. Benchmark against the baseline

## 11. Critique

## 12. Next steps
