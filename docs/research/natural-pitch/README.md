---
title: "Natural vocal pitch correction"
slug: "natural-pitch"
status: "baseline-recorded"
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
$PY $S/render.py /Applications/Infinite.app/Contents/MacOS/Infinite $D/bench $D/renders
$PY $S/metrics.py $D/bench $D/renders $D/metrics.json && $PY $S/summarize.py $D/metrics.json
```

## 9. Solution trajectories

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

## 11. Critique

## 12. Next steps
