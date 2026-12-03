---
title: "Natural vocal pitch correction"
slug: "natural-pitch"
status: "validated"
owner: "namansoni"
date: "2026-12-03"
prior_art: "docs/prior-art/2026-12-03-natural-pitch.md"
commit_sha: "be767fc5e248f6536fa33d93e01f369d1ed300b5"
---

# Natural vocal pitch correction

**Signed off by the owner on 2026-12-03, as written. Sections 1-7 are locked by this commit.**
Sections 8-12 are filled after sign-off. Closed 2026-12-03 as **validated** (measured, then checked once on
held-out singers): H1 holds, H2 holds on held notes only, H3 and the F0 part of H4 miss their bars, H5
untested. The owner closed the study without the blind listening test. Candidate study C5 from `docs/research/stable-modulation`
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

### Test audio

- `scripts/fetch_vocalset.py` pulls single members out of VocalSet's 2 GB zip on Zenodo with HTTP range
  requests (66 MB fetched for the 40 clips). `scripts/select_subset.py` picks, for female1-5 and male1-5,
  the first clip of `excerpts/straight`, `excerpts/vibrato`, `scales/straight` and `scales/vocal_fry`.
- `scripts/prep.py` crops each clip to its first 12 s (**natural**) and makes a **synthetic** copy detuned
  by +35 cents plus a 15-cent, 3 s drift. The detune is varispeed (resampling), so it adds no shifter
  artefacts; the curve is saved next to the clip.

### Renders

- `scripts/render.py` builds one patch per clip and condition (Audio File -> effect -> Audio Out) and
  renders it with the installed app: `Infinite --audio-summary p.inf p.json --wav out.wav --sample-rate
  44100 --duration <clip + 0.2 s>`. No build; the app is the shipped binary.
- A passthrough patch is rendered for every clip as the bench check: it matched the input bit for bit
  (lag 0, gain 1.0) on the first clip checked.
- Conditions: Key-Snap (chromatic, snap 1, mix 1) at glide 0, 60 (default) and 200 ms, on both versions;
  Pitch Shifter time-domain and spectral at +4 and -4 semitones on the natural version.

### Metrics (`scripts/metrics.py`)

- **F0 ground truth:** librosa pYIN (60-1100 Hz, hop 256 = 5.8 ms) for voicing and coarse F0. pYIN's
  F0 sits on a 10-cent grid, so each voiced frame is refined to the least-squares F0 of its measured
  partials (N=2048 STFT, parabolic peak interpolation). Infinite's own detectors are never used.
- **Alignment:** every output is lined up with its input by cross-correlating log-RMS envelopes, then
  refined to the sample on the waveform. The app compensates effect latency in offline renders (Key-Snap
  lags measured within +-60 samples).
- **Notes:** runs of one rounded semitone on the cents curve smoothed over 0.35 s (two vibrato periods,
  so a wide vibrato does not split its own note), taken from the input.

| Metric | How |
|---|---|
| `note_err_c` | per note, \|median cents - nearest A440 semitone\| (notes >= 100 ms, >= 80% voiced); clip median |
| `motion_err_c` | per note, RMS of (out - in cents) minus its median: how much the movement inside the note changed. Added after sign-off as a diagnostic (see below) |
| `vib_ratio` | vibrato clips: 3-9 Hz band of the cents curve, depth = 2*sqrt(2)*std, out / in, notes >= 0.4 s |
| `partial_dev_c` | partials 2-8 found near k x F0 (N=4096, within 40 dB of the frame peak), least-squares F0 from them, median \|cents\| off k x F0 |
| `env_db` | harmonic-peak envelope averaged over voiced frames in 1/6-octave bands, 200-5000 Hz; RMS dB difference out vs in, level removed |
| `gate_viol` | share of unvoiced frames above -50 dBFS (all frames on fry clips) that the effect changed by more than 3 dB RMS over 1/3-octave bands |

`motion_err_c` was added because the signed-off vibrato depth ratio cannot see one failure: on
`f1_caro_vibrato` (a vibrato about 220 cents wide) Key-Snap keeps the depth (ratio 1.00) but turns the
smooth sweep into a staircase of semitone steps (cents 397, 451, 507, 507, 508, 432, 303 where the input
glides 349, 361, 461, 520, 541, 490, 390). The signed-off metrics stay as written; this one is reported
beside them.

### Measurement floor

On the passthrough render: partial deviation 1.0 cent on straight singing and about 5 cents on wide
vibrato (the pitch moves inside the 93 ms analysis window), envelope 0.0 dB, gate violations 0. A method
result is only read against the floor of the same clip type.

### Reproduce

```
python3 -m venv ~/Infinite/datasets/.c5venv && ~/Infinite/datasets/.c5venv/bin/pip install numpy scipy librosa soundfile
S=docs/research/natural-pitch/scripts; D=~/Infinite/datasets/vocalset-c5; PY=~/Infinite/datasets/.c5venv/bin/python
$PY $S/fetch_vocalset.py list $D/members.txt && $PY $S/select_subset.py $D/members.txt > $D/subset.txt
$PY $S/fetch_vocalset.py get $D/subset.txt $D/audio
$PY $S/prep.py $D/audio $D/bench
$PY $S/render.py ~/Desktop/Infinite.app/Contents/MacOS/Infinite $D/bench $D/renders
$PY $S/metrics.py $D/bench $D/renders $D/metrics.json && $PY $S/summarize.py $D/metrics.json
# method (section 9-10): renders into the same tree, then the same metrics
$PY $S/method.py batch $D/bench $D/renders && $PY $S/metrics.py $D/bench $D/renders $D/metrics.json
$PY $S/summarize.py $D/metrics.json $D/method.md && $PY $S/f0_check.py $D/bench
$PY $S/listening.py $D/renders $D/bench $D/listening
```

## 9. Solution trajectories

Everything is in `scripts/method.py`, a Python reference of the method (no C++ yet). It renders the same
40 clips x 2 versions as the baseline and is measured by the same `metrics.py`.

### The method as it stands

| Part | What it does |
|---|---|
| Detector | YIN (CMNDF threshold 0.15, 2048 frame, hop 256). Studio: centred frames, log F0 median-filtered to remove octave slips. Live: causal frames (window ends at the hop) |
| Gate | Correct a frame only if aperiodicity < 0.25, level > -50 dBFS, F0 75-1100 Hz and steady (< 60 cents off a 5-frame median; live uses the past 2 frames). Open runs shorter than 40 ms are closed |
| Notes (studio) | Centre curve = 0.2 s moving mean of the cents. A new note starts when the centre leaves the current note's median by 70 cents for 40 ms; the boundary goes at the steepest change |
| Correction (studio DPW) | One constant correction per whole note: note median to the nearest semitone. Notes under 80 ms take the correction interpolated from their neighbours. Corrections are crossfaded over about 40 ms at note boundaries |
| Correction (live DPW) | Running mean of the current note; the target note is held with 65 cents of hysteresis; the correction slews over 30 ms |
| Reference | A440, or per take (`--tuning take`): the circular mean of all voiced cents mod 100 |
| Shifter | TD-PSOLA: two-period Hann grains at pitch marks, window-sum normalised. Unvoiced and gate-closed audio passes through untouched, with 10 ms crossfades at the edges |

Because every note moves by one constant ratio, the singer's vibrato, scoops and drift inside the note
stay exactly as sung; only the note's centre moves.

### What was tried and dropped

The first version picked a target per frame with hysteresis. On notes sung near a quarter tone, the target
flipped inside one held note (a semitone jump mid-note), so it was replaced by notes-first segmentation.
The settings below were then tried on 8 natural clips (both sexes, straight and vibrato; medians,
cents; input note error 23.17):

| Setting | Studio note_err | Studio motion_err | Live note_err | Live motion_err |
|---|---|---|---|---|
| **Jump 70 cents, window 0.2 s (kept)** | 9.81 | 10.21 | 16.41 | 18.37 |
| Jump 50 cents | 11.15 | 10.67 | 15.68 | 18.78 |
| Jump 40 cents | 11.20 | 10.79 | 14.38 | 19.16 |
| Window 0.1 s | 7.50 | 12.26 | 14.77 | 20.50 |
| Window 0.06 s | 9.10 | 15.96 | 14.26 | 22.11 |
| Vibrato-adaptive window (one vibrato period per note) | 8.77 | 12.60 | 16.94 | 18.81 |

A lower jump threshold is worse in studio on both metrics. A shorter or adaptive window buys 1-2 cents of
note error for 2-6 cents of motion error: the same trade-off moved along, with none reaching the 5-cent
bar. Live mode trades the same way. The 0.2 s window is the one with the least motion error, so it was
kept. Two tuning rounds showed nothing new, so tuning stopped there (owner rule). The 0.1 s window is
the closest alternative if the owner's ears prefer tighter tuning.

## 10. Benchmark against the baseline

### Baseline record (2026-12-03, recorded once)

Pinned to: Infinite 2.1.0 as installed (binary sha256 `baadb6e51dbcd33e...`), repo at `2cd746ae`, librosa
0.11.0, numpy 2.0.2, scipy 1.13.1. 40 clips x 11 conditions = 440 renders, 0 failed. Per-clip numbers are in
`baseline/metrics.json`; every table (split by straight / vibrato / fry) is in `baseline/tables.md`.
Medians over the 40 clips:

| Condition | note_err_c | motion_err_c | vib_ratio | partial_dev_c | env_db | gate_viol |
|---|---|---|---|---|---|---|
| Input / passthrough render | 24.22 | 0.00 | 1.00 | 1.30 | 0.00 | 0.00 |
| Key-Snap, glide 0 | 3.15 | 24.16 | 1.00 | 12.05 | 1.01 | 0.50 |
| Key-Snap, glide 60 (default) | 9.29 | 21.07 | 1.13 | 14.25 | 0.77 | 0.62 |
| Key-Snap, glide 200 | 14.78 | 20.00 | 1.12 | 14.59 | 0.85 | 0.59 |
| Pitch Shifter TD +-4 | 23.0 / 23.6 | 34.8 / 39.4 | 0.89 / 0.87 | 1.54 / 1.36 | 5.08 / 5.08 | 1.00 |
| Pitch Shifter spectral +-4 | 24.3 / 23.6 | 9.3 / 11.0 | 1.01 / 1.02 | 2.07 / 2.36 | 5.31 / 5.10 | 1.00 |

Synthetic (detuned) version, Key-Snap glide 0 / 60 / 200: note error 3.35 / 11.59 / 13.99 cents, partial
deviation 12.39 / 14.83 / 14.98 cents, gate violations 0.48 / 0.59 / 0.59: the same picture as natural.

What the baseline says, hypothesis by hypothesis:

- **H1 (partials):** Key-Snap spreads the partials 12-15 cents off harmonic (input floor 1.3), on every clip
  type. Both Pitch Shifter modes keep them within 1.4-2.4 cents. One-ratio shifting already meets <= 3 cents;
  Key-Snap's per-peak snapping is what breaks it.
- **H2 (natural correction):** Key-Snap reaches the note-centre bar only at glide 0 (3.15 cents), and there
  it rewrites the movement inside notes by 24 cents RMS (vibrato becomes a staircase). Slower glides keep
  neither: centres drift to 9-15 cents while the motion error stays at 20-21. No glide setting meets both.
  The depth ratio (1.00-1.13) passes throughout and misses the failure, which is why `motion_err_c` is
  reported beside it.
- **H3 (formants):** plain shifting at +-4 semitones moves the envelope 5.1-5.3 dB (bar 2 dB). Key-Snap's
  0.8-1.0 dB comes from shifting by under a semitone, not from formant handling.
- **H4 (gate):** Key-Snap changes 50-62% of unvoiced and fry frames by more than 3 dB (bar 0). It has no
  voicing gate; breath and consonants go through the same per-peak snapping. Gross F0 error is not
  measurable for the baseline: none of these effects has an F0 tracker.
- **H5 (live cost):** not measured here; it needs the method's code (Key-Snap's latency is 2048 samples,
  46 ms, already over the 12 ms bar).

Two facts about the test set that shape the method work:

- **The singers are not tuned to A440.** Input note-centre error is a median 24 cents on both versions,
  which is what a random offset gives. A corrector that snaps to A440 moves every note of such a take by up
  to 50 cents. The method needs a per-take reference (estimate the singer's own tuning, or follow the
  transport key), and the note-centre metric should be read against that reference as well as A440.
- **The pitch movement is wide.** Several vibrato takes swing about 200 cents peak to peak, so a note-level
  segmentation must smooth over the vibrato before deciding the note (done in `metrics.py`, needed in the
  method too).

### Method record (2026-12-03)

Same clips, same `metrics.py`, same pins as the baseline. 200 method renders, 0 failed. Per-clip numbers
in `method/metrics.json`, every split in `method/tables.md`, the detector check in `method/f0_check.md`.
Two diagnostics were added to `metrics.py` after sign-off and computed for the baseline too:
`note_err_long_c` (note error on notes >= 0.4 s, i.e. held notes) and `gate_viol_unv` (gate violations on
unvoiced frames only, without counting every frame of a fry clip).

Natural version, medians over 40 clips:

| Condition | note_err | note_err_long | motion_err | vib_ratio | partial_dev | env_db | gate_viol | gate_viol_unv |
|---|---|---|---|---|---|---|---|---|
| Input | 24.22 | 16.83 | - | - | 1.30 | - | - | - |
| Key-Snap, glide 0 | 3.15 | 2.89 | 24.16 | 1.00 | 12.05 | 1.01 | 0.50 | 0.49 |
| Key-Snap, glide 60 (default) | 9.29 | 5.24 | 21.07 | 1.13 | 14.25 | 0.77 | 0.62 | 0.65 |
| **DPW studio (A440)** | 11.33 | 4.99 | 10.89 | 1.00 | 1.35 | 0.34 | 0.05 | 0.00 |
| DPW studio (take tuning) | 24.46* | 20.71* | 9.97 | 1.00 | 1.30 | 0.28 | 0.03 | 0.00 |
| DPW live (A440) | 18.47 | 11.41 | 16.98 | 1.03 | 1.44 | 0.33 | 0.08 | 0.01 |
| Pitch Shifter TD / spectral +4 | - | - | - | 0.89 / 1.01 | 1.54 / 2.07 | 5.08 / 5.31 | 1.00 | 1.00 |
| **PSOLA +4 / -4** | - | - | - | 1.00 / 0.99 | 1.56 / 1.50 | 2.37 / 2.16 | 0.33 / 0.34 | 0.03 / 0.04 |

\* Take tuning is scored against A440 here, so a high number is expected: it tunes each take to its own
reference, not to A440.

Synthetic version (known +35 cents and drift): DPW studio note 12.12 / held 6.01 / motion 11.94 / partials
1.46 / gate_unv 0.00; DPW live 19.22 / 11.82 / 17.07. Key-Snap glide 0: 3.35 / 2.93 / 24.70 / 12.39 / 0.47.

Detector against pYIN (`scripts/f0_check.py`, frames the gate opens on that pYIN calls voiced):

| Detector | gross error (> 20%) | > 50 cents | gate opens on voiced | gate opens on unvoiced |
|---|---|---|---|---|
| Studio (centred) | 1.87% | 3.86% | 95.0% | 0.00% |
| Live (causal) | 1.33% | 2.89% | 92.9% | 0.00% |

The > 50 cent errors gather on the fry takes (worst `f4_scales_vocal_fry_a`, 26%). Studio mode
median-filters the F0 after this check, so its rendered error is lower than shown.

### Hypotheses

| ID | Verdict | Evidence |
|---|---|---|
| H1 | **Holds** | Partials 1.35 cents off harmonic (input 1.30, bar 3), Key-Snap 12.05 |
| H2 | **Mixed** | Held notes 4.99 cents (bar 5), vibrato ratio 1.00, motion error half of Key-Snap's. Over all notes 11.33: short passing notes and slides are mostly left alone. No setting reached <= 5 cents over all notes with low motion error. Key-Snap reaches 3 cents only by flattening the motion (24 cents) |
| H3 | **Better, short of the bar** | PSOLA 2.16-2.37 dB at +-4 semitones vs 5.1-5.3 for Pitch Shifter; bar 2 dB |
| H4 | **Holds on unvoiced, fry not tested** | 0.00 corrections on unvoiced frames (bar 0), gross F0 error 1.33-1.87% (bar 2%). The signed-off fry measure fails (0.25 on fry clips) because those takes are mostly modal singing, not fry; see section 11 |
| H5 | **Untested** | Needs the C++ port. Known costs: PSOLA needs one period of look-ahead (12.5 ms at 80 Hz, at the bar's edge); live DPW adds 30 ms of correction slew but no latency |

Live mode lags studio by 7 cents on all notes and 6 on held notes: without look-ahead it can only follow a
note after it has started.

### Held-out validation (2026-12-03, run once)

The method was frozen at commit 7fd0b993, then run once on 40 clips from singers it never saw: female6-9
and male6-11, same four kinds, same prep, same metrics (`scripts/select_subset.py --held-out`). Nothing was
tuned after. Raw: `data/heldout-metrics.json`, `data/heldout-tables.md`, `data/heldout-f0_check.md`.

Natural takes, medians over 40 clips:

| Condition | note_err_c | note_err_long_c | motion_err_c | vib_ratio | partial_dev_c | env_db | gate_viol_unv |
|---|---|---|---|---|---|---|---|
| Input | 21.89 | 15.84 | - | - | 1.39 | - | - |
| Key-Snap, glide 0 | 2.93 | 2.78 | 23.88 | 1.02 | 11.86 | 0.86 | 0.50 |
| Key-Snap, glide 60 | 9.51 | 5.80 | 19.87 | 1.13 | 13.75 | 0.68 | 0.69 |
| DPW studio (A440) | 10.27 | 4.17 | 9.90 | 1.00 | 1.58 | 0.36 | 0.00 |
| DPW live (A440) | 15.15 | 11.72 | 17.27 | 1.04 | 1.70 | 0.29 | 0.01 |
| PSOLA +4 | - | - | - | 1.00 | 1.57 | 2.17 | 0.02 |
| PSOLA -4 | - | - | - | 0.98 | 1.64 | 2.12 | 0.07 |

Synthetic takes (+35 cents and drift): DPW studio 11.20 / 4.74 / 11.79 (note / held / motion), partials
1.53; Key-Snap glide 0 3.30 / 2.85 / 23.89, partials 11.43.

Detector on held-out: gross F0 error 2.93% studio, 2.15% live (bar 2%); recall 95.8% / 93.3%; false
opens 0.00%. Worst clip `m6_scales_vocal_fry_a` (44% of frames > 50 cents off).

| ID | Tuning set | Held-out | Final |
|---|---|---|---|
| H1 | 1.35 | 1.58 (input 1.39) | **Holds** |
| H2 | held 4.99, all 11.33 | held 4.17, all 10.27 | **Mixed**: holds on held notes, not over all notes |
| H3 | 2.16-2.37 dB | 2.12-2.17 dB | **Fails narrowly** (bar 2 dB); 2.5x better than Pitch Shifter |
| H4 | unvoiced 0.00, F0 1.33-1.87% | unvoiced 0.00-0.07, F0 2.15-2.93% | **Fails on F0**: the gate holds, the detector does not generalise to the fry takes |
| H5 | untested | untested | **Untested** (needs the C++ port) |

### Owner blind listening (not run)

`scripts/listening.py` writes 10 pairs, DPW studio vs Key-Snap at its default glide 60: 6 s each, one RMS
level, A/B order random, the key hidden in `.key.json`. Clips: 5 female, 5 male; straight, vibrato and
one fry take. Bar: ours picked in >= 8 of 10. The owner closed the study on 2026-12-03 without listening,
so no perceptual claim is made; the set stays in `~/Infinite/datasets/vocalset-c5/listening/`.

## 11. Critique and threats to validity

- **The fry metric measures the wrong thing.** VocalSet's `scales/vocal_fry` takes are mostly modal
  singing with fry onsets, so "all frames of fry clips" counts sung notes that should be corrected. On
  unvoiced frames the gate is clean (0.00). A real fry test needs frames labelled as fry; that detector is
  not built (fry is periodic but irregular, so YIN's aperiodicity alone does not catch it).
- **`motion_err_c` overstates small disagreements.** It is an RMS over a note; where the gate closes for a
  few frames inside a note (about 3% for PSOLA +-4), those frames are unshifted and count 400 cents each.
  PSOLA +4's motion error of 46 is this, not a bad shift: its shift is 400.1 cents median, p10-p90 +-3.
- **Short notes are the gap in H2.** Notes under 0.4 s carry most of the remaining error. Correcting them
  harder brings the staircase back; this is the trade-off Key-Snap shows at the other end.
- **The A440 bar does not fit these singers.** Half the takes sit 15-50 cents off A440 throughout. Per-take
  tuning keeps the most motion (9.97) and the cleanest envelope, but it can only be scored by ear or by a
  per-take reference, which the signed-off metric does not have. Its tuning estimate agreed with the
  singers' measured offset only weakly (R 0.33).
- **The method runs offline in Python.** The listening set and every number come from a reference, not
  from Infinite. A C++ port can differ (block sizes, look-ahead, float precision).
- **The F0 bar was met on the tuning singers only.** On held-out singers gross F0 error rose to 2.15-2.93%,
  driven by fry takes. The tuning-set pass was partly luck of which singers were in it.
- **No listening test.** Every result is a metric; whether DPW sounds more natural than Key-Snap was not
  judged by ear.
- **One dataset.** VocalSet is conservatory singers in a dry room. Pop takes with reverb, doubling or
  breathy tone are not covered.

## 12. Next steps

1. **Owner listening** (optional, any time): 10 pairs in `~/Infinite/datasets/vocalset-c5/listening/`.
   Pick per pair the one that sounds more like a real singer in tune; then the key is read.
2. **H3:** phase vocoder with true-envelope formant preservation as the second shifter trajectory; keep
   whichever of PSOLA and PV meets 2 dB.
3. **Fry:** a fry detector (subharmonic / period-jitter test) and frame-level fry labels on 10 clips, so H4
   can be judged as signed off.
4. **Short notes:** try a target that depends on note length (full correction on held notes, a share on
   passing notes) and report both note errors.
5. **C++ port and H5**, only after the owner's yes (a new effect is a feature): CI measures latency and CPU
   at a 128-sample block; this Mac does not build.
