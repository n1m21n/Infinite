---
title: Zero-delay feedback ladder, MS-20, and diode filters in C++
seo_title: ZDF Ladder, MS-20, and Diode Filter DSP | Infinite
description: How Infinite implements zero-delay feedback Moog ladder, MS-20 Sallen-Key, and TB-303 diode ladder filters in C++ using trapezoidal integration and Newton iteration.
date: 2026-12-09
category: product
tags: [audio dsp, virtual analog, zdf filter, c++, synthesis]
keywords: zero-delay feedback filter, virtual analog filter dsp, moog ladder filter c++, ms20 sallen key filter, diode ladder thomas algorithm
image: assets/blog_zero-delay-feedback-ladder-ms20-diode-filters-dsp.png
image_alt: Block diagram of Infinite's three zero-delay feedback analogue filter topologies: 4-pole Moog ladder, 2-pole MS-20 Sallen-Key, and 4-pole coupled diode ladder with Newton loop limiter
status: published
---

Digitising an analogue resonant filter by inserting a unit delay in the feedback path warps both the cutoff frequency and the resonance peak as the cutoff climbs toward Nyquist. Replacing those naive delays with a **zero-delay feedback filter** built from trapezoidal integrators preserves the continuous-time prototype's phase and frequency response, but adding realistic stage saturation turns the implicit loop into a coupled nonlinear system.

In [Infinite](https://infinitedevices.org/), the **Audio Filter** node (`AudioFilterKernel` in `src/audio/dsp/AudioFilterKernel.h`) and the **Analog** synthesiser (`VoiceLanes.h`) share a single header-only implementation in `src/audio/dsp/FilterModels.h`. It models three classic topologies: a 4-pole **Moog transistor ladder**, a 2-pole **MS-20 Sallen-Key** filter, and a 4-pole **TB-303 diode ladder**. Rather than running a full multi-dimensional Newton solver per sample, each topology linearises its internal stage nonlinearities at the previous sample's operating point, reduces the linear network analytically, and solves only the single remaining loop limiter with three steps of Newton's method.

![Block diagram of Infinite's three zero-delay feedback analogue filter topologies: 4-pole Moog ladder, 2-pole MS-20 Sallen-Key, and 4-pole coupled diode ladder with Newton loop limiter](https://infinitedevices.org/assets/blog_zero-delay-feedback-ladder-ms20-diode-filters-dsp.png)

## Why zero-delay feedback and stage linearisation

Each integrator stage in `FilterModels.h` is a trapezoidal (TPT) OTA-style one-pole that saturates on the differential input it integrates: `y' = wc * h * tanh((in - y) / h)`. Because the nonlinearity acts on the difference `(in - y)`, the DC gain stays exactly `1` at any signal level: small signals see the clean linear filter, while hot signals push the stages into smooth compression.

Solving four coupled `tanh` stages simultaneously with a 4x4 Jacobian every sample is expensive, especially inside a polyphonic synth. Instead, `FilterModels.h` applies a cheap per-stage linearisation:

```cpp
// tanh(v) ~= v * Slope(v_prev), where Slope(v) = tanh(v) / v
const T gt = g * Slope(d[i] * invH);
const T den = one / (one + gt);
a[i] = gt * den;
b[i] = s[i] * den;
```

With the stage slopes `Slope(d[i] * invH)` held from the previous sample `d[i]`, every stage reduces to an exact linear affine relation `y = a * prev + b`. That lets the entire filter chain collapse into a single scalar equation for the feedback loop, which is fast, branchless, and free of dynamic allocations.

## Why the loop limiter needs Newton's method

You might wonder why the feedback loop's own `tanh` limiter is not linearised from the previous sample as well. In `FilterModels::SolveLimiter`, the code explicitly avoids a one-sample-late slope on the feedback path:

```cpp
template <class T>
inline T SolveLimiter(T C, T E, T guess)
{
   INFINITE_NO_FMA
   T z = guess;
   for (int it = 0; it < 3; it++)
   {
      const T f = z - C - E * Tanh(z);
      const T fp = Lit(z, 1.0f) - E * TanhDeriv(z);
      z = z - f / fp;
   }
   return z;
}
```

A slope taken from the previous sample is a one-sample-late gain, and inside a self-oscillating feedback loop that one-sample lag reads as phase error. During testing in Infinite, linearising the loop limiter pulled self-oscillation up to `34` cents sharp at `10 kHz` and `96 kHz`. Solving `f(z) = z - C - E * tanh(z) = 0` directly via Newton's method eliminates that phase lag. Because `f'(z) = 1 - E * tanh'(z) >= 1 - E` is strictly positive for all negative-feedback loops (`E < 0`) and for MS-20 positive-feedback loops below `k < 4`, the function is monotone, and three iterations seeded from the previous sample's root converge to float rounding.

Notice also the `INFINITE_NO_FMA` guard: fused multiply-add contraction is disabled around `Slope`, `TanhDeriv`, and `SolveLimiter` so that scalar and SIMD lanes compute bit-identical arithmetic across platforms.

## The three topologies: ladder, MS-20, and diode

Each topology in `FilterModels.h` collapses its linearised stages into `SolveLimiter(C, E, guess)` differently:

| Model | Poles | Feedback | Critical loop gain `k` | Oscillation ratio `m` | Stage headroom `h` |
|---|---|---|---|---|---|
| `Ladder` | 4-pole | Negative (`u = x - k * tanh(y3)`) | `4.0` | `1.0` | `16.0` |
| `Ms20` | 2-pole | Positive high-passed (`v = y1 + k * tanh(hp)`) | `2.0` | `1.0` | `16.0` |
| `Diode` | 4-pole coupled | Negative (`u = x - k * tanh(y4)`) | `22.1049383` | `0.726483157` | `64.0` |

1. **Moog ladder (`Ladder`)**: Four OTA one-poles sit in series. Walking the cascade forward folds `a[i]` and `b[i]` into `y3 = A * u + B`. Substituting `u = x - k * tanh(y3)` gives `y3 = (A * x + B) - A * k * tanh(y3)`, solved once by `SolveLimiter`, followed by a single forward pass to update the four integrator states `s[i]` and differences `d[i]`.
2. **MS-20 Sallen-Key (`Ms20`)**: Two OTA one-poles sit in series, and the output `y2` is high-passed by a third linear one-pole (`hp = gamma * y2 - gamma * s3`) before feeding back positively into the second stage through the diode clipper. Because the high-pass gain and second-stage gain multiply to at most `1/4`, `E = gamma * a2 * k` remains below `1` for `k < 4`, keeping `SolveLimiter` strictly monotone.
3. **Diode ladder (`Diode`)**: Four capacitors are coupled through diode pairs so each stage loads its neighbours, creating a tridiagonal system in `y1..y4` plus the feedback input `u`. `Diode::Process` runs the **Thomas algorithm** across two right-hand sides simultaneously (the state vector `s` and the `u` column), yielding `y4 = ds[3] + du[3] * u`. That reduces the 4x4 coupled ladder to one `SolveLimiter` call, followed by back-substitution once `u` is known.

## Cutoff prewarping, headroom, and passband makeup

Because the coupled diode ladder's analogue prototype oscillates at `0.726483157 * wc` rather than `wc`, setting `g = tan(pi * fc / fs)` directly would make the diode filter sing flat by roughly a fifth. `FilterModels::CutoffToG` divides `tan(pi * fc / fs)` by the model's `kOscRatio[model]` (`1.0` for ladder and MS-20, `0.726483157` for diode), ensuring the cutoff knob always means "the pitch it sings at" across all three models.

Two further details keep the models musical under drive and model switching:

- **Stage headroom**: `kStageHeadroom` is set to `16.0` for `Ladder` and `Ms20` and `64.0` for `Diode`, well above the self-oscillation amplitude. A compressed stage integrates more slowly, which would pull the oscillation pitch flat as resonance increases.
- **Passband makeup and 2x oversampling**: The diode ladder's own DC gain drops as `1 / (1 + 22.105 * res)`, about `-27 dB` at full resonance. `FilterModels::MakeupGain` scales the diode output by `(1 + 22.1049383 * res) / (1 + 4 * res)` so switching between `ladder` and `diode` in **Audio Filter** maintains consistent loudness. In `AudioFilterKernel`, all three models run at `2x` oversampling through `MinPhaseOversampler` so `tanh` harmonics and high-cutoff self-oscillation stay clear of Nyquist. For more on how this oversampler avoids pre-ringing, see our post on [minimum-phase vs linear-phase oversampling](https://infinitedevices.org/blog/minimum-phase-vs-linear-phase-oversampling-dsp.html) and our overview of [aliasing-free virtual-analog DSP](https://infinitedevices.org/blog/aliasing-free-virtual-analog-dsp-blep-zdf-oversampling.html).

## Templating across scalar and 4-lane SIMD voices

Every struct in `FilterModels.h` is templated on the sample type `T`. **Audio Filter** instantiates `FilterModels::Bank<float>` per channel, while **Analog** instantiates `FilterModels::Bank<VoiceSimd::F4>` to process four polyphonic voices in parallel SIMD lanes. Helper overloads (`Lit`, `Slope`, `Tanh`, `Flush`, and `ZeroLane` for per-voice note-on resets) ensure the scalar and 4-lane SIMD paths execute the exact same sequence of operations.

## Try it in Infinite

Download [Infinite](https://infinitedevices.org/download.html) (free and open source for macOS, Windows, and Linux), drop an **Audio Filter** or **Analog** node onto the canvas, and switch the filter type between `ladder`, `ms-20`, and `diode` while sweeping resonance and drive. You can also explore ready-made synth and bass patches in the [Infinite Library](https://infinitedevices.org/library.html).
