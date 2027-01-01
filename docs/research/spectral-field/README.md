---
title: "Spectral Field: A Lock-Free STFT Bin-Kernel VM with Automatic Phase-Mode Selection"
slug: "spectral-field"
status: "published"
owner: "namansoni"
date: "2026-11-21"
prior_art: "docs/prior-art/2027-01-01-spectral-field.md"
commit_sha: "6ad05eb5176d77cd1d9dd68f9b8136c4fa036bdf"
---

# Spectral Field: A Lock-Free STFT Bin-Kernel VM with Automatic Phase-Mode Selection

## 1. Problem & Signal / Execution Model
- **Problem:** A user-programmable spectral effect needs FFT/IFFT framing, phase handling and cross-bin reads, and each has to run in real time without audio-thread allocations. Spectral Field asks whether one per-bin register VM can hide the framing and pick the phase mode automatically. How existing environments handle this is for the prior-art survey to establish (not written yet); this README makes no claim about them.
- **Model:**
  - Streaming STFT at $f_s = 48\text{ kHz}$ (the only rate the self-test runs; other rates untested), FFT sizes $N \in \{512, 1024, 2048, 4096, 8192\}$ (`kMinLog2 = 9`, `kMaxLog2 = 13`), Hann analysis/synthesis window, 75% overlap ($\text{hop} = N / 4$, $\sum w^2 = 1.5$), zero-phase framing, latency $= N$ samples (`SpectralFieldEngine`).
  - Execution: Lock-free, allocation-free `SampleProgram` register VM (`SampleOp::{LoadBin, LoadBins, BinAt}`) executed once per bin ($N/2 + 1$ bins) on the audio thread (`Prepare()` pre-allocates on the main thread).
- **Assumptions:** `Float32` audio buffers and bin registers, round-to-nearest-even, stereo max (`kMaxChannels = 2`), real-time deadline $< 10.67\text{ ms}$ per 512-sample block at $48\text{ kHz}$.

## 2. Formal Definitions & Theoretical Bounds
- **Definitions:**
  - Let $W$ be the kernel's written-register set inferred statically from `SampleProgram`.
  - **Synthesis-mode rule:** If `phase` $\in W$, rebuild bin $k$ from $(\text{mag}_k, \text{phase}_k)$ (**raw mode**). Otherwise, select **vocoder mode**: bins with unmodified `freq` preserve analysis phase (exact reconstruction for magnitude-only kernels); modified-`freq` bins advance synthesis phase by $2\pi \cdot \text{freq}_k \cdot \text{hop} / f_s$ and propagate peak phases across valley-to-valley regions (Laroche & Dolson, 1999).
  - **Cross-bin & temporal state:** `BinAt` reads the previous frame's immutable analysis bank; `state.at(k)` reads the previous frame's double-buffered state bank, guaranteeing order-independent bin execution.
- **Proposition (Identity Reconstruction):** When `phase` $\notin W$ and `freq` is unmodified, Hann$^2$ 75% OLA reconstructs the input signal up to `Float32` round-off (measured in `SpectralFieldTests.cpp`).
- **Floating-Point & Numerical Caveats:** `Float32` FFT/IFFT accumulation and Hann$^2$ normalization introduce a round-off floor that has not been measured yet (the current self-test only gates identity error below $-90\text{ dB}$; Phase 0 records the measured value); extreme bin-frequency shifts near DC/Nyquist wrap modulo $f_s / 2$.

## 3. Pre-Registered Hypotheses & Kill Criteria
*(Locked before running `data/` benchmarks. Amended once before any measurement, see "Pre-registration log".)*

**What the self-test covers today versus H1/H2.** `SpectralFieldTests.cpp` runs at 48 kHz only. Its identity check uses noise at $N$ = 512, 2048 and 8192 (not 1024 or 4096, no sine or impulse) and passes at error below $-90\text{ dB}$; it does not record the measured value. Phase 0 must extend it to the full H1 grid and write the measured SNR to `data/` before H1 is scored.

| ID | Hypothesis | Metric & Statistical Bar | Kill Criterion | Held-Out Validation Plan |
|---|---|---|---|---|
| H1 | Automatic vocoder mode preserves exact reconstruction for mag-only / identity kernels | Identity round-trip SNR $\ge 95\text{ dB}$ at every $N \in \{512, 1024, 2048, 4096, 8192\}$, for sine, noise and impulse, in both raw and vocoder mode | SNR $< 90\text{ dB}$ at any supported $N$ | External dry stems (at least 10, not chosen by the author) |
| H2 | Per-bin register VM meets real-time budget with zero audio-thread allocations | 0 heap allocations in `ProcessBlock`; $\mu\text{s}$/block $< 25\%$ of $10.67\text{ ms}$ at $N = 2048, 8192$ | Any allocation in `ProcessBlock`, or block time $> 50\%$ budget | Held-out community Field presets ($N \ge 10$) |
| H3 | Identity phase-locking reduces transient smearing vs. raw phase-advance on pitch-shifted stems | Spectral-flux correlation between the shifted output and the dry stem: per-stem paired difference (locked minus raw), median > 0 with Wilcoxon signed-rank $p < 0.05$, $N \ge 10$ stems, octave-up shift | Median difference $\le 0$ or $p \ge 0.05$ | External musical transient stems (drums, plucked), not chosen by the author. A listening test (MUSHRA) is a possible follow-up, not part of H3 |

## 4. Phases & Gate Checklist
- [x] **Implementation:** `SpectralFieldEngine`, `AudioSpectralFieldNode`, `SpectralFieldTests.cpp` (`INFINITE_SPECTRALFIELDTEST=1`).
- [x] **Phase 0 (Prior Art & Baseline Export):** Prior-art survey written (`docs/prior-art/2027-01-01-spectral-field.md`); `scripts/run_all.sh` + `scripts/parse_bench.py` export `data/spectral-bench.csv`, `data/spectral-bench.log`, and `data/provenance.json` on the existing 3-size noise/preset rig.
- [x] **Phase 1 (Full H1 Grid, Held-Out & H3 Ablation):** Built `scripts/spectral_phase1_bench.cpp` (linked directly against production `SpectralFieldEngine.cpp` + `BackendRegister.cpp`), `scripts/fetch_stems.sh` (16 consecutive EBU SQAM dry plucked/percussion/keyboard stems, tracks 25–40), and `scripts/score_phase1.py`. Scored H1 (**PASS**), H2 (**PASS**), and H3 (**FAIL** — caught flat-phase peak-locking transient-smearing bug in `SpectralFieldEngine.cpp:314–316`).
- [x] **Phase 2 (Publish):** Published interactive Web Lab Note (`website/research/spectral-field.html`), 556 KB PDF (`website/research/spectral-field.pdf`), and raw data under `website/research/spectral-field/data/`. Next: fix `SpectralFieldEngine.cpp:314–316` in an engineering PR.

## 5. Results & Observations

**Phase 0 + Phase 1 complete (`data/phase1-summary.json`, `data/h1-synthetic-grid.csv`, `data/h1-external-stems.csv`, `data/h2-heldout-cpu.csv`, `data/h3-phase-locking.csv`, Apple M2 8 GB, 48 kHz, 512-sample block = 10.67 ms budget, Apple clang 21.0.0 `-O3 -std=c++20`):**

| ID | Check | Measured result | Pre-registered bar | Verdict |
|---|---|---|---|---|
| **H1a** | Synthetic grid (all 5 $N \in \{512..8192\} \times$ \{sine, noise, impulse\} $\times$ \{vocoder, raw\}) | **136.94–152.01 dB SNR** (30 / 30 rows $\ge 95$ dB; impulse 152.0 dB, sine/noise 136.9–138.7 dB) | $\ge 95\text{ dB}$ SNR at all 5 $N$ | **CONFIRMED (PASS)** |
| **H1b** | Held-out external dry stems (16 EBU SQAM tracks 25–40 $\times$ all 5 $N \times$ 2 modes) | **137.07–138.75 dB SNR** (160 / 160 rows $\ge 95$ dB) | $\ge 95\text{ dB}$ SNR on $\ge 10$ external dry stems | **CONFIRMED (PASS)** |
| **H2** | Zero-alloc & stereo CPU (8 shipped + 12 held-out spectral Field kernels at $N=2048, 8192$) | **0 heap allocations** across 200 stereo blocks on all 20 kernels; shipped CPU **1.17%–2.01%** (125–214 $\mu$s), held-out CPU **1.17%–2.31%** (124–246 $\mu$s) | 0 allocs; $< 25\%$ of $10.67\text{ ms}$ ($< 2667\ \mu$s) | **CONFIRMED (PASS)** |
| **H3** | Identity phase-locking ablation (Octave up, $N=2048$, 16 EBU SQAM transient stems) | Locked median $r = \mathbf{0.6794}$ vs. raw phase-advance $r = \mathbf{0.9778}$; median diff **−0.2804** (**0 / 16 positive**), exact one-sided Wilcoxon $W^+ = 0, p = \mathbf{1.0000}$ | Median diff $> 0$, Wilcoxon $p < 0.05$ | **FAIL (BUG CAUGHT)** |

### Held-out validation
- **External audio stems (H1 & H3):** 16 consecutive solo plucked, percussion, and keyboard tracks from the official **EBU SQAM (EBU Tech 3253)** test CD (tracks 25–40: Harp, Claves, Castanets, Side Drum, Bass Drum, Kettle Drums, Cymbal, Triangles, Gong, Tubular Bells, Glockenspiel, Xylophone, Vibraphone, Marimba, Grand Piano, Harpsichord; first 10 s resampled to 48 kHz mono float32 WAV via `scripts/fetch_stems.sh`; zero cherry-picking).
- **Held-out kernels (H2):** 12 spectral Field kernels written outside the 8 shipped presets (`H01 Spectral Tilt EQ` through `H12 Gate + Tilt + Blur`, exercising `BinAt` 5-tap blur, `state` feedback delay, harmonic exciter, formant warp, spectral comb, compressor, phase scramble, octave down, chorus, and dual bandpass).
- **Root cause of H3 failure (`SpectralFieldEngine.cpp:314–316`):** Under zero-phase framing, a stationary sinusoid has flat phase across its main lobe, **but an off-center percussive transient at offset $t_0 \ne 0$ has a linear phase ramp $\phi_k = -2\pi f_k t_0$ across frequency**. Overwriting every bin $j \in [lo, hi]$ in a valley-to-valley region with the single scalar peak phase `c.outPhase[j] = php` zeroes out group delay across the entire region, pulling transient energy toward the center of each STFT window and smearing attacks (e.g., Castanets spectral-flux correlation drops from **0.9976** raw to **0.5218** locked; Glockenspiel **0.9963 → 0.5759**). Rigid Laroche–Dolson (1999) locking instead preserves the relative analysis phase offset $\phi_j^s = \phi_p^s + (\phi_j^a - \phi_p^a)$, and pitch-shifting requires reading the source bin's phase difference.

## 6. Threats to Validity & Caveats
- **Internal validity:** Single-machine Apple M2 timing. The zero-allocation check counts the macOS default malloc zone (`malloc_zone_statistics`): it sees nothing on Windows or Linux, and misses allocations from other zones. `spectral_phase1_bench.cpp` links directly against production `SpectralFieldEngine.cpp` and `BackendRegister.cpp` (stubbing unused BCI globals), bypassing `AudioSpectralFieldNode`'s `ParamMailbox` smoothing layer (~50 $\mu$s overhead seen in Phase 0 `spectral-bench.csv`: 1.64%–2.54% vs. 1.17%–2.01% bare engine).
- **External validity:** EBU SQAM tracks 25–40 are solo studio recordings; full-mix polyphonic electronic masters may show different spectral-flux dynamics under H3.
- **Construct validity:** Spectral-flux Pearson correlation measures attack envelope alignment, not tonal phasiness on sustained notes; a future fix for `SpectralFieldEngine.cpp:314–316` should evaluate both transient flux correlation and tonal listening (MUSHRA / blind A/B).

## 7. Pre-registration log
- 2026-11-21, commit 68b0b7c3: hypotheses first committed as written.
- 2026-11-21, before any measurement: H1 grid spelled out (every $N$, three signals, both modes); H3 narrowed to one metric (spectral-flux correlation, Wilcoxon) instead of "flux or MUSHRA"; unmeasured claims (other sample rates, round-off floor, other environments) removed. No data existed when these changes were made.
