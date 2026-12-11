---
title: Single-sideband frequency shifting with IIR Hilbert networks in C++
seo_title: Single-Sideband Frequency Shifting in C++ | Infinite
description: How Infinite's Frequency Shifter node uses an 8th-order IIR allpass Hilbert transform pair, SSB modulation, and analog feedback saturation in C++.
date: 2026-12-11
category: product
tags: [audio dsp, frequency shifter, hilbert transform, c++, effects]
keywords: single-sideband frequency shifting, iir hilbert transform allpass, audio frequency shifter c++, bode frequency shifter dsp, barber pole feedback
image: assets/blog_single-sideband-frequency-shifting-hilbert-allpass-dsp.png
image_alt: Signal-flow diagram of Infinite's Frequency Shifter kernel showing feedback saturation, dual 4-stage 2nd-order allpass Hilbert paths, and single-sideband quadrature modulation
status: published
---

A pitch shifter multiplies every partial in a signal by a constant ratio: shifting a harmonic stack of `200 Hz`, `400 Hz`, and `600 Hz` up an octave yields `400 Hz`, `800 Hz`, and `1200 Hz`, preserving the integer ratios that our ears hear as pitch. A frequency shifter adds a constant offset in hertz instead. Shift that same stack by `+75 Hz` and the partials land at `275 Hz`, `475 Hz`, and `675 Hz`. The harmonic series breaks apart into bell-like, metallic, and clangorous spectra, while small offsets (`0.1 Hz` to `5 Hz`) produce continuous barber-pole phase motion.

In [Infinite](https://infinitedevices.org/), the **Frequency Shifter** node (`FrequencyShifterKernel`) implements true single-sideband (SSB) frequency shifting in real time using an 8th-order IIR allpass Hilbert transform pair, a quadrature carrier oscillator, stereo channel offset, and an optional analog feedback path.

![Signal-flow diagram of Infinite's Frequency Shifter kernel showing feedback saturation, dual 4-stage 2nd-order allpass Hilbert paths, and single-sideband quadrature modulation](https://infinitedevices.org/assets/blog_single-sideband-frequency-shifting-hilbert-allpass-dsp.png)

## Why ring modulation is not enough

Multiplying an input signal $x(t)$ by a real cosine carrier $\cos(\omega_s t)$ produces **Ring Mod** behaviour: two sidebands appear at $f \pm f_s$. For a `1000 Hz` sine wave shifted by `100 Hz`, ring modulation outputs both `1100 Hz` (upper sideband) and `900 Hz` (lower sideband).

To isolate only one sideband without using an FFT overlap-add frame, we construct the analytic signal $\tilde{x}(t) = x_B(t) + j x_A(t)$, where $x_A(t)$ and $x_B(t)$ share the same magnitude response across the audio band while maintaining a $90^\circ$ phase difference:

$$y(t) = x_B(t)\cos(\omega_s t) - x_A(t)\sin(\omega_s t)$$

By Euler's identity, the negative-frequency mirror cancels out. A `+100 Hz` shift on a `1000 Hz` sine produces `1100 Hz` only, with the `900 Hz` image suppressed. Setting `shift` to `-100 Hz` flips the sign of $\sin(\omega_s t)$ and selects the lower `900 Hz` sideband instead.

## The 8th-order IIR allpass Hilbert network

Infinite uses Olli Niemitalo's classic 8th-order IIR allpass Hilbert transformer pair. Instead of computing a direct $90^\circ$ phase shift relative to the raw input (which is non-causal), the network splits the signal into two parallel allpass branches whose phase *difference* stays close to $90^\circ$ across the audible spectrum.

Each branch cascades four 2nd-order allpass sections whose transfer functions contain only even powers of $z^{-1}$:

$$H_k(z) = \frac{a_k^2 + z^{-2}}{1 + a_k^2 z^{-2}}$$

Because the odd $z^{-1}$ terms are absent, each stage needs only two input delays and two output delays, and runs in two multiplications per sample:

```cpp
struct Allpass2ndOrder
{
   float x1 = 0.0f, x2 = 0.0f;
   float y1 = 0.0f, y2 = 0.0f;

   inline float Process(float x, float aSq)
   {
      const float y = aSq * (x + y2) - x2;
      x2 = x1;
      x1 = x;
      y2 = y1;
      y1 = y;
      return y;
   }
};
```

Path A passes through four sections with squared pole radii `kCoeffsASq = { 0.47940083f, 0.87621849f, 0.97659759f, 0.99749926f }`. Path B passes through a 1-sample delay `mDelayB[ch]` first, followed by four sections with `kCoeffsBSq = { 0.16175850f, 0.73302893f, 0.94534970f, 0.99059916f }`.

That 1-sample pre-delay on Path B aligns the two branches' phase slopes across the midband and explains why `FrequencyShifterKernel::LatencySamples()` reports `1` sample to Infinite's [plugin delay compensation](https://infinitedevices.org/blog/lock-free-audio-graph-pdc-and-parameter-mailboxes.html) graph. Near DC (below roughly `20 Hz`) and right at Nyquist, the finite-order IIR phase error widens, which is an inherent trade-off of zero-FFT, 1-sample-latency allpass networks.

## Quadrature modulation and stereo spread

Once `xA` and `xB` are ready, the kernel modulates them against a per-channel phase accumulator `mPhase[ch]` driven by `shift` (`-10000 Hz` to `+10000 Hz`, with a `range` UI toggle between fine and wide sweeps). On the right channel (`ch == 1`), `spread` (`0` to `100 Hz`) offsets the carrier frequency:

```cpp
const float freqHz = (ch == 1) ? (baseShiftHz + spreadHz) : baseShiftHz;

const float phaseCycles = (float)(mPhase[ch] * (1.0 / (2.0 * M_PI)));
const float carrierCos = DspMath::FastSinCycles(phaseCycles + 0.25f);
const float carrierSin = DspMath::FastSinCycles(phaseCycles);
float shifted = xB * carrierCos - xA * carrierSin;
```

All three continuous parameters (`shift`, `feedback`, and `spread`) arrive on the audio thread through a lock-free `ParamMailbox`, so modulating `shift` from an LFO or envelope follower sweeps smoothly per sample without allocations or mutexes. Setting `spread` to a few hertz creates stereo binaural beating and wide rotary motion across headphones or studio monitors.

## Feedback spirals and analog mode

Feeding the shifted output back into the input turns each pass through the loop into another `+shift` Hz step. With `feedback` clamped to `[0.0, 0.95]` and soft-clipped through `DspMath::FastTanh(fb)`, a single transient climbs or descends indefinitely like a Shepard tone.

Enabling the `analog` toggle models the quirks of vintage hardware Bode shifters in three places:

1. **Feedback damping and crossover**: Inside the loop, `mFbLp[ch]` applies a `6000 Hz` one-pole low-pass (`mFbLp[ch].SetCutoff(6000.0f, sampleRate)`) so repeated shifts darken naturally, followed by `AnalogDsp::DiodeDeadZone(fb, 0.08f)` for subtle zero-crossing nonlinearity.
2. **Envelope-tracked carrier bleed**: A fast envelope follower (`0.005f` coefficient on peak input magnitude) leaks a tiny `0.008f` fraction of `carrierCos` into the output only when audio is present, avoiding idle carrier hum during silence.
3. **Asymmetric output saturation**: The final sample passes through `AnalogDsp::AsymTanh(shifted + carrierBleed, 0.06f)` before writing `out.channels[ch][i]`, adding even-harmonic warmth similar to our [ADAA waveshaping stages](https://infinitedevices.org/blog/adaa-waveshaping-and-multi-stage-saturation-dsp.html).

## Honest limits and next steps

Infinite is a young project (desktop macOS, Windows, and Linux; no AAX plugin format), and **Frequency Shifter**'s IIR Hilbert network trades sub-`20 Hz` sideband rejection for `1`-sample latency and low CPU cost across up to `8` channels.

To hear it in action, [download Infinite](https://infinitedevices.org/download.html) or browse the [patch library](https://infinitedevices.org/library.html), drop **Analog** into **Frequency Shifter**, switch `range` to fine, and set `shift` to `2 Hz` with `feedback` around `0.65` and `analog` enabled.
