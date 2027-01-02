---
description: "Pre-registered evaluation of Infinite's lock-free STFT bin-kernel VM (Spectral Field) across 5 FFT sizes, 16 EBU SQAM external dry stems, and 20 spectral kernels: H1 (exact identity reconstruction, {{h1ExtRange}} SNR) and H2 (0 audio-thread heap allocations, {{h2HeldRange}} stereo CPU) pass decisively, while H3 fails ({{h3Pos}} stems positive, median diff {{h3Diff}}) and exposes a real flat-phase peak-locking transient-smearing bug in SpectralFieldEngine.cpp."
seo_title: "Spectral Field: lock-free STFT bin-kernel VM | Infinite Research"
keywords: "STFT, phase vocoder, identity phase locking, real-time audio DSP, lock-free VM, Field language, spectral audio effects, EBU SQAM"
series: "Infinite Research · Technical Report 6"
version: "1.0"
prereg_commit: "68b0b7c3"
outcome: "H1 & H2 confirmed ({{h1ExtRange}} SNR, 0 allocs, {{h2HeldRange}} CPU) · H3 failed ({{h3Pos}}, caught transient-smearing bug)"
abstract: "A user-programmable spectral audio effect requires streaming FFT/IFFT framing, overlap-add normalization, cross-bin reads, and phase resynthesis—all running on the real-time audio thread with zero heap allocations. Spectral Field executes a single per-bin register VM (SampleProgram) over a 75%-overlap Hann STFT (N in {512, 1024, 2048, 4096, 8192}) and statically inspects the kernel's written-register set to switch between raw (mag, phase) resynthesis and vocoder synthesis automatically. We evaluate three pre-registered hypotheses on an Apple M2 (48 kHz, 512-sample block = 10.67 ms budget) using all 5 FFT sizes, 16 consecutive external dry stems from the EBU SQAM CD (tracks 25–40: Harp through Harpsichord), and 20 spectral Field kernels (8 shipped + 12 held-out). H1 is confirmed: identity round-trip SNR is {{h1SynthRange}} across all 30 synthetic conditions (sine, noise, impulse; vocoder and raw) and {{h1ExtRange}} across all 160 external stem runs, over 40 dB above the 95 dB bar. H2 is confirmed: ProcessBlock performs 0 heap allocations across 200 stereo blocks on all 20 kernels and uses {{h2ShipRange}} stereo CPU on shipped presets and {{h2HeldRange}} on held-out kernels—more than 10x below the 25% real-time bar. H3 fails decisively: on octave-up pitch-shifted EBU SQAM stems at N = 2048, the shipped peak-locking loop reduces transient spectral-flux correlation on every single stem (median r = {{h3Lock}} locked vs. {{h3Raw}} raw phase-advance, median diff {{h3Diff}}, Wilcoxon p = {{h3P}}). Inspection traced the failure to a real DSP bug in SpectralFieldEngine.cpp:314–316, where stamping every bin in a peak's region with a single flat scalar phase zeroes out group delay on off-center percussive transients."
---

## Introduction

Writing custom frequency-domain audio effects normally forces the author to manage STFT windowing, overlap-add buffers, polar/Cartesian conversions, and phase-vocoder unwrapping by hand—whether in Max/MSP `pfft~` + `gen~` [@maxpfft], Csound streaming `pvs` opcodes [@csoundpvs], or SuperCollider `pvcalc` [@scpvcalc].

**Spectral Field** hides the STFT framing behind a single lock-free, allocation-free per-bin register VM (`SpectralFieldEngine`). The compiler statically checks whether the kernel writes `phase`: if it does, bins are rebuilt directly from `(mag, phase)` (**raw mode**); otherwise **vocoder mode** preserves analysis phase on untouched bins (exact reconstruction for magnitude-only effects) and advances synthesis phase with Laroche–Dolson peak phase locking [@laroche1999] on frequency-shifted bins.

## Pre-registered hypotheses and verdicts

All three hypotheses and kill criteria were locked before running the Phase 1 benchmarks. [[fig:hypotheses]] summarizes the results across synthetic signals, 16 external EBU SQAM dry stems [@ebusqam], and 20 spectral Field kernels.

<div data-fig="hypotheses"></div>

## Exact reconstruction and real-time budget (H1 & H2)

### Identity round-trip SNR (H1)

Across all 5 supported FFT sizes (512, 1024, 2048, 4096, 8192), all 3 synthetic signals (440 Hz sine, white noise, unit impulse), and both synthesis modes (`vocoder` and `raw`), latency-aligned round-trip SNR ranges from **{{h1SynthRange}}** (30/30 passing the 95 dB bar; impulse reaches 152.0 dB). On the held-out external corpus—16 consecutive solo plucked, percussion, and keyboard stems from EBU SQAM tracks 25–40—round-trip SNR is **{{h1ExtRange}}** across all 160 stem × size × mode runs.

### Zero allocations and stereo CPU (H2)

[[fig:costs]] reports macOS default malloc-zone allocation counts and median stereo CPU per 512-sample block (10.67 ms deadline at 48 kHz) across all 8 shipped presets and 12 held-out community-style kernels exercising 5-tap `BinAt` blur, `state` feedback delay, harmonic exciters, formant warping, spectral combs, and dual bandpass banks. Every single kernel records **0 heap allocations** and uses **{{h2ShipRange}}** (shipped) to **{{h2HeldRange}}** (held-out) of one core—over 10× below the 25% bar.

<div data-fig="costs"></div>

## Why H3 failed: a real transient-smearing bug caught by ablation

On octave-up pitch-shifted stems (`mag = mag.at(bin / 2); freq = freq.at(bin / 2) * 2`, N = 2048), we expected peak phase locking to sharpen percussive attacks relative to raw per-bin phase advance. Instead, [[fig:h3]] shows that the shipped peak-locking loop *degraded* spectral-flux correlation on **all 16 of 16** EBU SQAM stems (median r = **{{h3Lock}}** locked vs. **{{h3Raw}}** raw, median diff **{{h3Diff}}**, exact one-sided Wilcoxon p = **{{h3P}}**). On Castanets (`27_castanets`), flux correlation dropped from **0.9976** to **0.5218**.

<div data-fig="h3"></div>

### Root cause in `SpectralFieldEngine.cpp:314–316`

Under zero-phase framing, a stationary sinusoid shares one flat phase across its 3–5 main-lobe bins—but an **off-center percussive transient** at time offset t₀ ≠ 0 has a **linear phase ramp** φ(f) = −2π f t₀ across frequency. Lines 314–316 of `SpectralFieldEngine.cpp` overwrite every bin j in a valley-to-valley peak region with a single flat scalar `c.outPhase[j] = php`. That zeroes out group delay across the entire region, pulling transient energy toward the center of each STFT frame and creating audible pre-ringing and attack smearing. Rigid Laroche–Dolson identity phase locking [@laroche1999] instead preserves the relative analysis phase offset around each peak rather than flattening it to a constant.

## Threats to validity and next steps

- **Allocation scope:** `malloc_zone_statistics` inspects the macOS default malloc zone; Windows and Linux are not measured here.
- **Standalone harness vs. full node:** Linking `SpectralFieldEngine.cpp` directly omits `AudioSpectralFieldNode`'s `ParamMailbox` smoothing (~50 µs/block seen in Phase 0: 1.64%–2.54% vs. 1.17%–2.01% bare engine).
- **Immediate engineering follow-up:** Replace the flat-phase assignment in `SpectralFieldEngine.cpp:314–316` with group-delay-preserving phase propagation (or transient-safe rigid locking) and re-verify on the same 16 EBU SQAM stems and `INFINITE_SPECTRALFIELDTEST=1`.
