---
title: Parallel resonator banks and formant filters with TPT SVFs in C++
seo_title: Parallel Resonator Banks & Formant Filters | Infinite
description: How Infinite's Resonator Bank and Formant Filter nodes use parallel TPT state-variable filters, white-noise gain staging, and seqlock parameter snapshots in C++.
date: 2026-12-12
category: product
tags: [audio dsp, resonator bank, formant filter, c++, filters]
keywords: parallel resonator bank, formant filter c++, tpt state variable filter, modal resonator gain staging, klatt vowel formant filter
image: assets/blog_parallel-resonator-banks-and-formant-filters-dsp.png
image_alt: Signal-flow diagram of Infinite's Resonator Bank and Formant Filter kernels showing parallel TPT SVF bandpass poles, white-noise gain staging, and seqlock ramping
status: published
---

A single bandpass filter isolates one narrow slice of a spectrum. Wire several bandpass filters in parallel and sum their outputs, and the circuit turns into a resonant body: a struck wooden bar, a metallic plate, a chordal drone, or a human vocal tract. In [Infinite](https://infinitedevices.org/), two real-time audio effect nodes share this parallel resonator bank architecture: **Resonator Bank** (`ResonatorBankKernel`) and **Formant Filter** (`FormantFilterKernel`).

Both kernels are built from the same zero-delay-feedback Topology-Preserving Transform state-variable filter (`DspMath::TptSvf`), yet they solve different musical problems. **Resonator Bank** runs up to 16 stereo-panned bandpass poles with selectable tuning structures, frequency-dependent damping, and lock-free seqlock parameter updates. **Formant Filter** runs three parallel poles per channel tuned to adult vowel formant tables (`F1`, `F2`, `F3`) with continuous `A-E-I-O-U` interpolation.

![Signal-flow diagram of Infinite's Resonator Bank and Formant Filter kernels showing parallel TPT SVF bandpass poles, white-noise gain staging, and seqlock ramping](https://infinitedevices.org/assets/blog_parallel-resonator-banks-and-formant-filters-dsp.png)

## Why TPT state-variable filters suit parallel banks

Traditional direct-form biquads can become unstable or produce zipper artefacts when their centre frequency or `Q` is modulated rapidly. A Topology-Preserving Transform state-variable filter (`TptSvf`), derived from Vadim Zavalishin's trapezoidal integration framework (covered alongside our ladder and diode topologies in [zero-delay-feedback filters](https://infinitedevices.org/blog/zero-delay-feedback-ladder-ms20-diode-filters-dsp.html)), keeps its integrator states decoupled from coefficient updates:

```cpp
INFINITE_NO_FMA
const float a1 = 1.0f / (1.0f + g * (g + k));
const float a2 = g * a1;
const float band = a1 * s1 + a2 * (in - s2);
const float low = s2 + g * band;
const float high = in - low - k * band;

s1 = 2.0f * band - s1;
s2 = 2.0f * low - s2;
```

Here $g = \tan(\pi f / f_s)$ is the pre-warped cutoff coefficient and $k = 1 / Q$ is the damping factor. Because `s1` and `s2` store physical integrator energy rather than delayed input/output samples, sweeping `g` or `k` per sample does not inject spurious energy bursts.

## The gain-staging trap in bandpass resonator banks

In `DspMath::TptSvf`, the raw `band` output is not unity-gain at resonance. Its peak magnitude at the centre frequency $f$ equals $Q$, whereas `k * band` is unity-peak.

If you sum `band` outputs across a bank without correcting for $Q$ and $f$, two things go wrong immediately:

1. **Broadband signals explode with high `Q`**. The white-noise power gain of a second-order bandpass resonator whose peak gain is $Q$ scales proportionally to $\pi f Q / f_s$. Adding an ad-hoc `Q * 0.3` makeup term on top pushes peak gain to $0.3 Q^2$ (+30 dB at `Q = 10`, +49 dB at `Q = 30`).
2. **Upper partials overpower the root**. In a resonator bank where $Q_i \propto f_i \cdot \text{decay}_i$, high-frequency poles end up hundreds of times louder than the fundamental, and if stereo `spread` pans higher poles toward one side, a mono input leans hard right.

Both Infinite kernels solve this using the white-noise power law referenced to a `48000 Hz` nominal sample rate, so a real signal with fixed spectral density outputs the same level whether the audio device runs at `44.1 kHz`, `48 kHz`, or `96 kHz`.

### Formant Filter: Klatt parallel vowel bank

`FormantFilterKernel` implements Klatt's parallel three-resonator vocal-tract branch. A lookup table stores Peterson and Barney (1952)-style average adult `[F1, F2, F3]` frequencies in hertz for five vowels (`A`, `E`, `I`, `O`, `U`):

```cpp
static const Formants kTable[5] = {
   { 730.0f, 1090.0f, 2440.0f }, // A
   { 530.0f, 1840.0f, 2480.0f }, // E
   { 270.0f, 2290.0f, 3010.0f }, // I
   { 570.0f,  840.0f, 2410.0f }, // O
   { 300.0f,  870.0f, 2240.0f }, // U
};
```

Sweeping `vowel` across `[0.0, 4.0]` linearly interpolates all three formant frequencies between adjacent vowels, allowing a single **LFO** or envelope to morph smoothly through vowel space. Instead of summing the three bands equally (which sounds thin and buzzy), the kernel weights them perceptually as `b1 * 1.0f + b2 * 0.7f + b3 * 0.5f` and applies `makeup = 2.9f / std::sqrt(q)`. That `2.9f` constant comes from $\sqrt{48000 / (\pi \cdot 1790)}$, where `1790 Hz` is the mean weighted bandwidth sum across the five vowels. Narrowing `q` (from `2.0` to `30.0`) sharpens the vowel peaks without turning the node up.

## Resonator Bank: 16 stereo poles and RT60 damping

`ResonatorBankKernel` expands the same SVF core to up to 16 parallel poles (`poles` in `[1, 16]`) driven by a mono sum of the stereo input. Four `structure` modes place the pole frequencies $f_i$ relative to `rootFreq` (`20 Hz` to `2000 Hz`):

- **Harmonic (`0`)**: integer series $f_i = f_0 (i + 1)$.
- **Odd (`1`)**: hollow, clarinet-like odd series $f_i = f_0 (2i + 1)$.
- **Chord (`2`)**: stacked major-ninth intervals `[0, 7, 12, 16, 19, 24]` semitones across octaves.
- **Metallic (`3`)**: stiff-bar dispersion $f_i = f_0 (i + 1)\sqrt{1 + 0.001(i + 1)^2}$.

A deterministic xorshift32 PRNG pre-computes `mScatterOffsets[16]` during `PrepareToPlay`, nudging each pole by up to $\pm 5\%$ via `scatter` without touching the random state on the audio thread. Equal-power panning distributes the poles across the stereo field according to `spread`.

### Frequency-dependent decay and per-pole normalisation

Real struck bars and strings lose high-frequency partials faster than the fundamental. Infinite models this with `damp` (`0.0` to `1.0`), scaling each pole's decay time by its frequency ratio to the root:

```cpp
const float freqRatio = std::min(rootFreq / f_i, 1.0f);
const float decay_i = std::clamp(decay * powf(freqRatio, damp), 0.05f, decay);
const float q_i = std::clamp(0.4547f * f_i * decay_i, 0.5f, 500.0f);
const float norm_i = sqrtf(48000.0f / ((float)M_PI * f_i * q_i));
```

The factor `0.4547f` converts a 60 dB decay time (`decay_i`, in seconds) into the equivalent second-order resonator quality factor $Q_i \approx \pi f_i \cdot \text{RT60} / \ln(1000)$. Each pole is normalised by `norm_i`, and the summed stereo output is scaled by $1 / \sqrt{N}$ because uncorrelated per-pole energies add in quadrature.

At the end of the signal chain, `analog` switches between `DspMath::SoftCeiling` (bit-identical below the `0.8` knee, catching runaway resonant peaks on sustained tones) and `AnalogDsp::AsymTanh` (an asymmetric Padé `tanh` with a `0.15` bias that adds even harmonics when driven hard).

## Lock-free seqlock updates and per-sample ramping

Computing 16 `tanf`, `powf`, and `sqrtf` calls per sample on the audio thread would waste CPU cycles. Instead, `ResonatorBankKernel::PushParams` computes the target `PoleData` array (`g`, `k`, `panL`, `panR`) on the control side and publishes it through a lock-free seqlock (`mSeq`) alongside a bitmask `mResetMask` for newly enabled poles:

1. If `poles` increases from `8` to `12`, bits `8..11` are set in `mResetMask`.
2. On the audio thread, `ProcessBlock` reads `mSeq` with acquire semantics; if an odd sequence number indicates a concurrent write, it falls back to `mLastSnapshot` without blocking or allocating.
3. Newly activated poles reset their SVF integrators (`mSvf[p].Reset()`) and snap directly to their target coefficients so stale energy never pops into the mix, while active poles linearly ramp `g`, `k`, `panL`, `panR`, and `gainScale` across the block.

This mirrors the lock-free discipline used across Infinite's [audio graph and parameter mailboxes](https://infinitedevices.org/blog/lock-free-audio-graph-pdc-and-parameter-mailboxes.html), keeping both `Resonator Bank` and `Formant Filter` strictly zero-latency (`LatencySamples() == 0`) and real-time safe.

## Try it in Infinite

You can hear both topologies in action by patching **Noise** or **Drum Sequencer** into **Resonator Bank** (try `structure` set to Metallic or Chord with `damp` around `0.5`), or routing a sawtooth from **Analog** through **Formant Filter** with an **LFO** sweeping `vowel`. [Download Infinite](https://infinitedevices.org/download.html) or explore ready-made patches in the [patch library](https://infinitedevices.org/library.html).
