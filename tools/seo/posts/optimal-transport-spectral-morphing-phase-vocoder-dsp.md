---
title: Optimal transport spectral morphing in a real-time phase vocoder
seo_title: Optimal Transport Spectral Morphing DSP | Infinite
description: How Infinite's Spectrum Slide node morphs audio spectra via 1-D Wasserstein barycenters, 4096-quantile transport, identity phase locking, and stereo linking.
date: 2026-12-18
category: product
tags: [dsp, optimal transport, phase vocoder, spectral morphing, audio effects]
keywords: optimal transport spectral morphing, wasserstein barycenter audio dsp, spectrum slide phase vocoder, real time spectral morphing, identity phase locking
image: assets/blog_optimal-transport-spectral-morphing-phase-vocoder-dsp.png
image_alt: Diagram of Infinite's Spectrum Slide 1-D Wasserstein optimal transport pipeline showing cumulative energy CDFs, 4096-quantile transport, identity phase locking, and stereo-linked mid-to-channel mapping
status: published
---

Linear cross-fading between two sounds is amplitude mixing, not timbral morphing. If input A carries a steady 440 Hz sine wave and input B carries an 880 Hz sine wave, a 50/50 cross-fade produces two half-level tones at 440 Hz and 880 Hz rather than a single partial gliding through 660 Hz. Recent open-source audio discussions on GitHub around modular synthesis blocks and spectral signal-graph nodes highlight the same gap: standard effect chains offer plenty of linear mixers and filters, yet very few real-time spectral processors that move harmonic energy smoothly along the frequency axis.

In [Infinite](https://infinitedevices.org/), the **Spectrum Slide** node (`SpectrumSlideKernel` in the `AudioEffects` palette) implements **optimal transport spectral morphing** in real time. Instead of blending bin magnitudes in place, it treats both short-time Fourier transform (STFT) magnitude spectra as one-dimensional probability distributions over frequency, computes their 1-D Wasserstein barycenter via cumulative energy quantiles, and synthesises the transported spectrum through an identity phase-locked phase vocoder.

![Diagram of Infinite's Spectrum Slide 1-D Wasserstein optimal transport pipeline showing cumulative energy CDFs, 4096-quantile transport, identity phase locking, and stereo-linked mid-to-channel mapping](https://infinitedevices.org/assets/blog_optimal-transport-spectral-morphing-phase-vocoder-dsp.png)

## Why linear cross-fading is not spectral morphing

In an STFT frame, each bin `k` holds a magnitude `mag[k]` and phase `phase[k]`. Interpolating bin-by-bin with `(1 - s) * magA[k] + s * magB[k]` leaves every peak anchored to its original bin index. Formants do not shift, harmonic series do not glide into one another, and percussive transients smear into overlapping echoes of both sources.

True spectral morphing requires moving mass horizontally across frequency rather than scaling it vertically at fixed bins. Optimal transport gives a direct mathematical recipe for that horizontal displacement: find the minimum-cost plan that rearranges the energy distribution of spectrum A into spectrum B, and evaluate that plan at intermediate fraction `s` in `[0, 1]`.

## 1-D Wasserstein barycenters on cumulative energy

In general multi-dimensional spaces, computing an optimal transport plan requires iterative Sinkhorn scaling or linear programming, both too heavy or unpredictable for a real-time audio callback. Along a single 1-D axis such as frequency, however, optimal transport has a closed-form solution (Villani, *Optimal Transport: Old and New*, ch. 2; Bonneel et al., *Sliced and Radon Wasserstein Barycenters of Measures*, 2015).

If two spectra are normalised into probability mass functions over bins `1 .. N/2 - 1`, the optimal transport map matches their cumulative distribution functions (CDFs). Equivalently, the Wasserstein barycenter at morph position `s` is the linear interpolation of their inverse CDFs (quantile functions):

```text
Q_s(u) = (1 - s) * Q_A(u) + s * Q_B(u)
```

For a 440 Hz peak in A and an 880 Hz peak in B, `Q_A(0.5)` sits at the 440 Hz bin and `Q_B(0.5)` sits at the 880 Hz bin. At `s = 0.5`, `Q_s(0.5)` lands squarely on 660 Hz, carrying the full energy of the quantile rather than splitting it into two half-amplitude peaks.

## Quantile transport and instantaneous frequency

In `SpectrumSlideKernel::AnalyseBins`, each input channel is framed with a `2048`-sample periodic Hann window (`kFftSize = 2048`, `kHopSize = 512`, `75%` overlap, `kNumBins = 1024`). For each bin `k`, the kernel computes magnitude `mag`, phase `ph`, and instantaneous frequency `inst[k]` in fractional bin units by unwrapping the phase advance against the expected hop rotation `k * 2 * pi * kHopSize / kFftSize`. It simultaneously accumulates squared magnitude `mag * mag` into a normalised energy CDF `cdf[k]`.

Inside `SpectrumSlideKernel::ProcessFrame`, the kernel walks `kQuantiles = 4096` uniform energy slices `u = (q + 0.5) / 4096` across both CDFs in a single linear pass (`O(kQuantiles + kNumBins)` with zero heap allocations):

```cpp
const float qa = std::clamp((float)ia - 0.5f + (u - dA.cdf[ia - 1]) / mA_, 1.0f, (float)(kNumBins - 1));
const float qb = std::clamp((float)ib - 0.5f + (u - dB.cdf[ib - 1]) / mB_, 1.0f, (float)(kNumBins - 1));
const float x = (1.0f - s) * qa + s * qb;

const int ra = std::clamp((int)lroundf(qa), 1, kNumBins - 1);
const int rb = std::clamp((int)lroundf(qb), 1, kNumBins - 1);
const float inst = x + (1.0f - s) * (dA.inst[ra] - (float)ra) + s * (dB.inst[rb] - (float)rb);

const int j = std::clamp((int)lroundf(x), 1, kNumBins - 1);
mHist[j] += w;
mInstNum[j] += w * inst;
```

Two details matter here for audio quality. First, the kernel deposits each quantile into its nearest whole bin `j` while keeping the sub-bin frequency offset inside `inst`. That keeps each spectral peak's main lobe compact so neighbouring bins remain coherent during overlap-add. Second, if one input falls below the silence threshold `kSilence = 1e-8f`, the silent side borrows the active spectrum's shape so the morph reduces cleanly to a level fade instead of dragging energy toward noise-floor bins. Output magnitude per bin is reconstructed from transported energy `sqrtf(mHist[j] * energy)`, where `energy = (1 - s) * mA.energy + s * mB.energy`.

## Identity phase locking and stereo-linked synthesis

Moving magnitude peaks without updating phase coherently produces metallic phasing and cancellation. Once `mOutMag` and `mOutInst` are populated, `ProcessFrame` detects up to `256` spectral peaks above `maxMag * 0.003f` and partitions the spectrum into valley-to-valley regions around each peak, matching the identity phase-locking scheme used in [Infinite's Key-Snap pitch quantiser](https://infinitedevices.org/blog/polyphonic-peak-locked-pitch-quantisation-phase-vocoder-dsp.html).

For each peak `p`, one phase accumulator advances by `hopAdv * mOutInst[p]`. Every neighbouring bin `k` inside that peak's valley-to-valley region locks its synthesis phase to `pPhase + (phaseSrc.phase[srcBin(k)] - phaseSrc.phase[srcBin(p)])`, preserving the local phase skirt of the dominant source (`A` for `s < 0.5`, `B` for `s >= 0.5`).

Running that transport independently on left and right channels introduces a subtle stereo bug: when L and R pick slightly different peaks or step discretely across bins, their synthesis phases random-walk apart and the stereo image collapses in mono. In `SpectrumSlideKernel::ProcessBlock`, the transport and phase locking run once per frame on the mid spectrum `mMid` (the complex average of L and R). `ApplyToChannel` then reconstructs each stereo channel from the mid result by scaling `mOutMag[j]` by that channel's level ratio relative to the mid and offsetting `mMid.synthPhase[j]` by `(chSrc.phase[src] - midSrc.phase[src])`.

## Patching Spectrum Slide and honest limits

**Spectrum Slide** exposes a main `audio` input, a secondary `to` pin (sidechain target), and two parameters: `slide` (`0.0` to `1.0`, default `0.5`) and `mix`. The `slide` control is modulatable, so wiring an **LFO** or **Envelope Follower** onto its modulation dot sweeps one timbre into another in real time. Typical chains such as **String** -> **Spectrum Slide** -> **Audio Out** with an **Analog** pad patched into `to` turn static chords into continuous formant and harmonic transitions.

Several practical limits apply by design:

- **Framing latency:** `LatencySamples()` reports `2048` samples (`42.7 ms` at `48 kHz`) to Infinite's [lock-free audio graph](https://infinitedevices.org/blog/lock-free-audio-graph-pdc-and-parameter-mailboxes.html) so plugin delay compensation aligns parallel chains automatically.
- **Uncabled target pin:** When nothing is patched into the `to` pin, **Spectrum Slide** mirrors input A into B so `slide` acts as a pass-through.
- **Project scope:** Infinite is an active project under development; hardware audio inputs are refused in headless CLI renders, and Pro Tools AAX is not supported.

Infinite's self-test fixture (`RunSpectrumSlideFixture` in `src/app/selftest/DspFixtures2.cpp`) verifies both endpoints (`slide = 0` and `slide = 1`) and confirms that morphing a `440 Hz` tone into an `880 Hz` tone at `slide = 0.5` places the dominant spectral peak at `660 Hz`, more than `15 dB` above either endpoint.

## Next steps in Infinite

You can test **Spectrum Slide** and Infinite's other spectral processors, including **Spec Blur** and **Key-Snap**, by [downloading Infinite](https://infinitedevices.org/) or browsing ready-to-play patches in the [Infinite preset library](https://infinitedevices.org/library.html). Drop two contrasting sources into `audio` and `to`, modulate `slide` slowly with an **LFO**, and hear optimal transport move harmonics across frequency without cross-fade doubling.
