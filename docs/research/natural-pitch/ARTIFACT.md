# Artifact Evaluation & Reproducibility: Natural vocal pitch correction (C5)

Follows **ACM Artifact Review and Badging v1.1**. Badges sought: Artifacts Available, Results Reproduced.

## 1. Provenance
- **Git Commit SHA:** see `data/provenance.json` (`commit_sha` holds the last scored output; earlier commits listed there)
- **Archival DOI (on release):** none; no paper submitted
- **OS / Hardware:** macOS 27.2 arm64, Apple M2, 8 GB RAM
- **Toolchain:** Python 3 venv at `~/Infinite/datasets/.c5venv` (numpy 2.0.2, scipy 1.13.1, librosa 0.11.0, soundfile). No build: renders use the shipped Infinite 2.1.0 binary (sha256 `baadb6e51dbcd33e...`, full hash in `data/provenance.json`) through `--audio-summary --wav`
- **Determinism / Seeds:** no randomness in the method or metrics. The listening set's A/B order uses seed 5 (`scripts/listening.py`). The test subsets are fixed by rule (`scripts/select_subset.py`), not sampled

## 2. Quick Verification ("Kick the Tires", about 15 seconds)
```bash
./scripts/kick-the-tires.sh
```
Reruns DPW studio on 2 clips (one straight, one vibrato), measures them, and compares note error, motion
error, partial deviation and envelope distance with `method/metrics.json` (tolerance 0.05). Prints
`0 failed` and exits 0 when everything matches. Needs the bench from `scripts/prep.py`.

## 3. Full Reproduction (a few hours on the M2)
```bash
INFINITE_BIN=~/Desktop/Infinite.app/Contents/MacOS/Infinite ./scripts/run_all.sh
```
Fetches the 80 VocalSet clips (about 130 MB of range requests), preps them, renders the baseline and the
method, measures everything, builds the held-out tables and the listening set, all under
`~/Infinite/datasets/vocalset-c5-rerun` (never over this folder).

## 4. Claim-to-Artifact Matrix

| Claim | Command | Raw data | Runtime | Tolerance |
|---|---|---|---|---|
| Baseline: Key-Snap moves partials 12-15 cents off harmonic, gate violations 0.50-0.62; Pitch Shifter moves the envelope 5.1-5.3 dB at +-4 | `scripts/render.py`, `scripts/metrics.py`, `scripts/summarize.py` | `baseline/metrics.json`, `baseline/tables.md` | ~1 h | ±0.01 |
| H1: DPW studio partial deviation 1.35 cents (input 1.30) | `scripts/method.py batch`, then `scripts/metrics.py` | `method/metrics.json`, `method/tables.md` | ~30 min | ±0.01 |
| H2: held notes 4.99 cents, all notes 11.33, vibrato ratio 1.00, motion error 10.89 (Key-Snap glide 0: 24.16) | same | same | same | ±0.01 |
| H3: PSOLA envelope 2.37 / 2.16 dB at +4 / -4 (Pitch Shifter 5.08-5.31) | same | same | same | ±0.01 |
| H4: 0.00 gate violations on unvoiced frames; gross F0 error 1.87% studio, 1.33% live | same, and `scripts/f0_check.py` | `method/metrics.json`, `method/f0_check.md` | ~5 min | ±0.01 |
| Held-out: 40 unseen singers' clips, DPW studio partials 1.58, held notes 4.17, all notes 10.27; PSOLA 2.12-2.17 dB; gross F0 error 2.93% studio, 2.15% live | `scripts/select_subset.py --held-out`, then the same render, method, metrics and `scripts/f0_check.py` steps (`run_all.sh` does it) | `data/heldout-metrics.json`, `data/heldout-tables.md`, `data/heldout-f0_check.md` | ~1.5 h | ±0.01 |
| Tuning trials (section 9): jump 40/50/70, window 0.1/0.06, vibrato-adaptive on 8 clips | trial settings in `scripts/method.py` constants | section 9 table | ~10 min | exploratory |
| Listening set (10 pairs, DPW studio vs Key-Snap glide 60; not judged, owner closed without it) | `scripts/listening.py` | `~/Infinite/datasets/vocalset-c5/listening/` (audio, not in the repo) | ~10 s | exact |
