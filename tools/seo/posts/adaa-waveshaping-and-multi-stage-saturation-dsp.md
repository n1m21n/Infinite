---
title: Antiderivative antialiasing and multi-stage saturation in C++
seo_title: ADAA Waveshaping and Multi-Stage Saturation DSP | Infinite
description: How Saturator in Infinite pairs closed-form ADAA waveshaping with 8x minimum-phase oversampling, Linkwitz-Riley 3-band crossovers, and feedback.
date: 2026-12-08
category: product
tags: [audio dsp, waveshaping, anti-aliasing, saturation, c++]
keywords: adaa waveshaping, antiderivative antialiasing dsp, multi-stage saturation c++, linkwitz-riley crossover dsp, minimum-phase oversampling
image: assets/blog_adaa-waveshaping-and-multi-stage-saturation-dsp.png
image_alt: Signal flow diagram of Infinite's Saturator kernel showing 8x minimum-phase oversampling, first-order ADAA waveshaping curves, five routing topologies, and dry-path phase matching
status: published
---

Applying a memoryless waveshaper such as `tanh(g * x)` directly to a digital audio signal generates harmonics well past the Nyquist frequency. When a synth lead or cymbal bus hits `24` to `36 dB` of drive, those upper partials fold back into the audible band as harsh, metallic inharmonicity. Even `8x` oversampling alone is often not enough for hard asymmetric clippers, wavefolders, or bit-crushers, whose spectra decay slowly.

In [Infinite](https://infinitedevices.org/), the **Saturator** node (`SaturatorKernel` in `src/audio/dsp/SaturatorKernel.h`) combines two complementary defences: `8x` [minimum-phase oversampling](https://infinitedevices.org/blog/minimum-phase-vs-linear-phase-oversampling-dsp.html) via `MinPhaseOversampler` (`5` to `6` samples of base-rate latency, roughly `0.12 ms` at `48 kHz`) and closed-form first-order **antiderivative antialiasing (ADAA)** on every shaping stage. On top of that core, it wires three independent stages across five routing topologies, including a phase-flat Linkwitz-Riley 3-band split and a drive-normalised feedback loop.

![Signal flow diagram of Infinite's Saturator kernel showing 8x minimum-phase oversampling, first-order ADAA waveshaping curves, five routing topologies, and dry-path phase matching](https://infinitedevices.org/assets/blog_adaa-waveshaping-and-multi-stage-saturation-dsp.png)

## Why first-order ADAA needs double precision

First-order ADAA (introduced by Parker, Zavalishin, and Le Bivic at DAFx-16) replaces point-sampling `f(x[n])` with the continuous average of the shaping curve over the straight line segment connecting the previous sample `prevX` and the current sample `x`:

```cpp
const double F = c.Antiderivative((double)x);
const double dx = (double)x - prevX;
double y;
if (!primed)
   y = c.Value((double)x);
else if (std::fabs(dx) < 1.0e-5)
   y = c.Value(0.5 * ((double)x + prevX));
else
   y = (F - prevF) / dx;
```

Because integrating a function before sampling attenuates high-frequency components by `6 dB/octave`, ADAA suppresses aliasing above the oversampled Nyquist limit before downsampling even runs, at the cost of half a sample of delay at the oversampled rate.

There are two practical traps in C++ implementations, and `SaturatorDsp::Adaa` handles both explicitly:

1. **Catastrophic cancellation in 32-bit float**: when `x` and `prevX` are close together, `F - prevF` subtracts two nearly equal numbers and divides by a tiny `dx`. In single-precision `float`, the quotient loses most of its mantissa bits to rounding noise. Keeping `prevX`, `prevF`, and `Curve::Antiderivative` in `double` preserves precision down to the `std::fabs(dx) < 1.0e-5` fallback threshold, where the midpoint evaluation `c.Value(0.5 * (x + prevX))` takes over cleanly.
2. **Parameter modulation discontinuities**: if a user turns a knob or modulates `amount` with an LFO, `F` and `prevF` would come from two different antiderivative functions, creating a spike in `(F - prevF) / dx`. Before computing `F`, `Adaa::Process` checks `if (primed && c != prevCurve)` and recomputes `prevF = c.Antiderivative(prevX)` on the new curve. Turning a stage `off` also resets `primed = false` so re-enabling it later never averages across a silent gap.

## Six unit-slope curves and closed-form antiderivatives

Unlike **Drive**, which is a single-knob unit, **Saturator** gives each of its three stages (`model1`, `model2`, `model3`) a choice of `off`, `tube`, `tape`, `diode`, `fold`, `rectify`, or `crush`. Every shaping curve is normalised so that `f(0) = 0` and its small-signal slope `f'(0) = 1`. That lets `amount` (`0.0` to `1.0`) map directly to `0..36 dB` of drive (`gain = pow(10, 36 * amount / 20)`) into a curve whose small-signal gain is unity (`crush` instead maps `amount` to bit depth from `16` down to `2` bits).

Each curve carries an exact closed-form antiderivative in `SaturatorDsp::Curve::ShapeAntiderivative`:

- **tube**: a biased rational `FastTanhD(u + 0.2)` shifted and divided by its slope at `0.2`, adding even harmonics while keeping zero crossings and small-signal gain exact. Its antiderivative uses `DspMath::FastTanhAntiderivative`, which integrates the rational polynomial `x(27 + x^2) / (27 + 9x^2)` into `x^2 / 18 + (4 / 3) * ln(9x^2 + 27)` and joins linearly past `|x| = 3`.
- **tape**: `u / sqrt(1 + u^2)`, a softer knee than `tanh` that never clips completely flat, with antiderivative `sqrt(1 + u^2) - 1`.
- **diode**: asymmetric exponential clipping, `1 - exp(-u)` above zero and `-0.5 * (1 - exp(2u))` below, modelling unequal diode pair thresholds.
- **fold**: `sin(u)` with antiderivative `1 - cos(u)`, folding peaks smoothly back through zero at high drive.
- **rectify**: `|FastTanhD(u)|` with piecewise signed antiderivative for octave-up full-wave rectification.
- **crush**: a staircase quantiser `q * round(clamp(x, -1, 1) / q)`. On each step `n = round(c / q)`, its antiderivative is `n * q * c - 0.5 * n^2 * q^2`, extended linearly past full scale so step boundaries join continuously and ADAA smooths out quantisation aliasing.

## Five routing topologies and phase-coherent 3-band crossovers

All three stages run inside the `8x` oversampled loop and can be wired in five configurations (`serial`, `parallel`, `mid-side`, `3-band`, and `feedback`):

- **Serial** passes `s3(s2(s1(x)))` per channel.
- **Parallel** sums every active stage on the same input and divides by the active stage count.
- **Mid-side** encodes `(L + R) * 0.5` and `(L - R) * 0.5` inside the oversampled domain, sends mid through stage 1, side through stage 2, decodes back to stereo, and runs stage 3 across both channels. Encoding inside the oversampled loop ensures a mono input produces zero side energy and stays strictly mono.
- **3-band** splits the oversampled signal at `250 Hz` and `2.5 kHz` using two 4th-order Linkwitz-Riley crossovers (`Crossover`, built from cascaded Butterworth TPT state-variable filters with `Q = 1 / sqrt(2)`). To keep the three bands phase-aligned when summed, the low band also passes through an allpass section tuned to `2.5 kHz` (`x - 2 * k * band`). With every stage turned `off`, the three bands sum back to a flat allpass response.
- **Feedback** runs the serial chain and feeds the downsampled output back through a `1 ms` delay line and a `3 kHz` one-pole low-pass filter. Crucially, the smoothed `feedback` parameter (`0.0` to `0.95`) is divided by the combined drive `gain` of all active shaping stages. Even at `36 dB` of drive, small-signal loop gain stays strictly below `1.0`, so the feedback loop adds resonant colour rather than howling into self-oscillation.

Switching between routings at audio rate changes the filter and delay graph, which in early testing produced a `+31 dB` transient step on hard switches. `SaturatorKernel` avoids this by cross-fading wet gain down to zero over `5 ms`, resetting crossover and feedback state via `ClearRoutingState()`, switching `mActiveRouting`, and fading back up.

## Matching the dry path at every frequency

When a user blends wet and dry signals with the `mix` knob, summing a `MinPhaseOversampler` wet path against an unprocessed dry path creates comb filtering because the polyphase elliptic stages introduce frequency-dependent group delay near `20 kHz`.

To keep wet and dry phase-locked at any mix ratio, `SaturatorKernel::ProcessDry` runs the dry signal through a second `MinPhaseOversampler` (`Up` straight into `Down`). When `3-band` routing is active, `ProcessDry` also passes the oversampled dry signal through matching `250 Hz` and `2.5 kHz` Linkwitz-Riley allpass sections (`mDryAllpassLow` and `mDryAllpassHigh`). Notice what it intentionally leaves out: the `DspMath::DcBlocker` runs only on the wet path so that at `mix = 0`, even DC offsets pass through unaltered.

You can explore **Saturator** alongside Infinite's other [virtual-analog and aliasing-free DSP nodes](https://infinitedevices.org/blog/aliasing-free-virtual-analog-dsp-blep-zdf-oversampling.html) by downloading the desktop app at [infinitedevices.org/download.html](https://infinitedevices.org/download.html) or browsing ready-to-patch presets in the [Infinite Library](https://infinitedevices.org/library.html).
