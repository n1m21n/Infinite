---
title: Delay-free allpass phasers and BBD chorus/flanger DSP in C++
seo_title: Delay-Free Allpass Phasers & BBD Chorus/Flanger | Infinite
description: How Infinite's Phaser, Chorus, and Flanger nodes avoid sample-rate peak drift, tame comb-filter gain, and model BBD saturation in C++ without JUCE.
date: 2026-12-13
category: product
tags: [audio dsp, phaser, chorus, flanger, c++]
keywords: allpass phasers, bbd chorus flanger c++, delay-free feedback loop, hermite fractional delay, bucket-brigade reconstruction filter
image: assets/blog_delay-free-allpass-phasers-bbd-chorus-flanger-dsp.png
image_alt: Signal-flow diagram of Infinite's Phaser, Flanger, and Chorus kernels showing delay-free allpass feedback, Hermite fractional delay lines, and BBD reconstruction filtering
status: published
---

Modulation effects look deceptively simple on a block diagram: an LFO sweeps either a cascade of allpass filters or a short fractional delay line, and a feedback path sharpens the notches. In practice, three classic DSP pitfalls show up as soon as you test across sample rates and extreme knob settings: unit-delay feedback loops shift notch and peak frequencies when switching from 44.1 kHz to 96 kHz, high-feedback comb filters blow up broadband signal levels, and abrupt delay-time edits cause pitch whoops.

In [Infinite](https://infinitedevices.org/), the **Phaser** (`PhaserKernel`), **Flanger** (`FlangerKernel`), and **Chorus** (`ChorusKernel`) audio effect nodes solve these issues directly in dependency-free C++, with zero-sample latency (`LatencySamples() == 0`) and selectable digital and bucket-brigade (BBD) analog modes.

![Signal-flow diagram of Infinite's Phaser, Flanger, and Chorus kernels showing delay-free allpass feedback, Hermite fractional delay lines, and BBD reconstruction filtering](https://infinitedevices.org/assets/blog_delay-free-allpass-phasers-bbd-chorus-flanger-dsp.png)

## Delay-free feedback in allpass phasers

A textbook digital phaser chains $N$ first-order allpass stages (`order` from 2 to 8 even stages in `PhaserKernel`) and feeds the chain output back into the input through a single-sample delay `z^-1`. Because `z^-1` represents 22.68 microseconds at 44.1 kHz and 10.42 microseconds at 96 kHz, that implicit unit delay changes the loop phase response with sample rate. In our measurements, a `z^-1` feedback phaser shifted its 6 kHz feedback peaks by 1.4 dB between 44.1 kHz and 96 kHz.

`PhaserKernel` eliminates the unit delay in digital mode (`analog == 0`) by solving the instantaneous loop analytically, just as zero-delay-feedback ladder and SVF topologies do (discussed in [zero-delay-feedback filters](https://infinitedevices.org/blog/zero-delay-feedback-ladder-ms20-diode-filters-dsp.html)).

Each first-order `AllpassStage` computes $y = a x + s$, where $a = (\tan(\pi f_c / f_s) - 1) / (\tan(\pi f_c / f_s) + 1)$ and $s = x_1 - a y_1$ is the state already fixed by past samples. Across $N$ identical stages, the cascade output is an affine function of its input $u$:

$$y = G u + S$$

Here $G = a^N$ is the product of stage coefficients and $S$ is the accumulated past state. Substituting the feedback equation $u = x + k y$ gives the closed-form instantaneous output without a `z^-1` delay:

```cpp
float gL = 1.0f, sL = 0.0f;
for (int s = 0; s < stages; s++)
{
   gL *= aL;
   sL = aL * sL + mStagesL[s].State(aL);
}
const float yL = (gL * inL + sL) / (1.0f - kFeedbackDigital * gL);
float xL = inL + kFeedbackDigital * yL;
for (int s = 0; s < stages; s++)
   xL = mStagesL[s].Process(xL, aL);
```

Because `|aL| < 1` for every valid cutoff (`20 Hz` to `0.45 * sampleRate`) and `kFeedbackDigital = 0.55f`, the denominator `1.0f - kFeedbackDigital * gL` is always strictly positive and unconditionally stable. In `analog` mode, `PhaserKernel` swaps the linear algebraic loop for per-stage asymmetric saturation (`AnalogDsp::AsymTanh`) with `kFeedbackAnalog = 0.62f` and slow LFO frequency drift (`mDriftLfo`), keeping per-channel feedback separate so stereo `spread` never collapses.

## Fractional delay lines and slew-limited sweeps

**Chorus** and **Flanger** share `DelayLine`, a circular buffer read via 4-point (3rd-order) Hermite/Catmull-Rom interpolation:

```cpp
const float c0 = y1;
const float c1 = 0.5f * (y2 - y0);
const float c2 = y0 - 2.5f * y1 + 2.0f * y2 - 0.5f * y3;
const float c3 = 0.5f * (y3 - y0) + 1.5f * (y1 - y2);
return ((c3 * frac + c2) * frac + c1) * frac + c0;
```

Two details matter in real-time modulation:

1. **NaN-safe clamping**: `std::clamp` passes `NaN` through on many standard library implementations, and casting `NaN` to `int` is undefined behaviour. `DelayLine::Read` tests `delaySamples >= 1.0f ? delaySamples : 1.0f` before clamping to `[1.0f, size - 3.0f]`, ensuring invalid modulation inputs land safely on the shortest delay.
2. **Delay and depth slewing**: Jumping a delay line's base time (`delay` up to `60 ms` in `ChorusKernel` or `20 ms` in `FlangerKernel`) sweeps the read pointer by dozens of samples in a single frame, producing an audible pitch whoop. Both kernels pass `delayMs` (and `depthMs` in `FlangerKernel`) through a 50 ms `DspMath::OnePole` smoother (`SetTimeConstant(0.05f, sampleRate)`) initialised on the first sample so patch load does not ramp from zero.

## Comb-filter gain compensation in FlangerKernel

A feedback comb filter with feedback $f \in [-0.95, 0.95]$ has a white-noise power gain of $1 / (1 - f^2)$. At `feedback = 0.95`, broadband power rises by +10 dB and resonant peaks hit +26 dB, pushing a `0 dBFS` input to roughly eight times full scale.

`FlangerKernel` keeps the comb peaks and notches at full depth while holding perceived loudness steady by multiplying the wet output by `fbComp`:

```cpp
const float fbComp = std::sqrt(1.0f - feedback * feedback);
```

Both digital and analog modes also insert a fixed `7000 Hz` one-pole lowpass (`AnalogDsp::OnePoleLP`) inside the feedback loop (`mFbDampL`, `mFbDampR`). Real bucket-brigade and tape flanger loops lose top end on every pass; without that damping, high-feedback comb teeth sound harsh and metallic.

## Multi-tap voices and BBD reconstruction filtering

`ChorusKernel` runs 2 or 3 parallel taps per channel (`taps`), evenly spaced in LFO phase by `k / taps`, with `spread * 0.5f` offsetting the right channel's phase. When `analog` is enabled on either **Chorus** or **Flanger**, three BBD stages engage:

1. **LFO wander**: `AnalogDsp::DriftLfo` perturbs the LFO phase slightly to break up sterile cyclic repetition.
2. **Compander saturation**: `AnalogDsp::AsymTanh` shapes the wet tap sum (and feedback write path) with a small DC-compensated bias (`0.10f` to `0.15f`), adding subtle second-harmonic warmth without leaving a DC offset at silence.
3. **4th-order reconstruction filter**: Two cascaded `DspMath::TptSvf` stages (`Q = 0.707f`) form a 24 dB/octave Butterworth lowpass at `7500 Hz` in `ChorusKernel` and `9000 Hz` in `FlangerKernel`, matching the clock-noise anti-imaging filters in classic analog BBD pedals.

All three kernels receive smoothed control updates through Infinite's lock-free `ParamMailbox` (covered in [our audio graph and parameter mailbox post](https://infinitedevices.org/blog/lock-free-audio-graph-pdc-and-parameter-mailboxes.html)) and support tempo-locked `sync` via `MusicTime::HzForRateDivision`. You can test all three nodes by patching **Analog** into **Phaser**, **Chorus**, or **Flanger** and toggling `analog` on and off. [Download Infinite](https://infinitedevices.org/download.html) or browse ready-made patches in the [patch library](https://infinitedevices.org/library.html).
