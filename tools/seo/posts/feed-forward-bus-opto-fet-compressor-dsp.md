---
title: Feed-forward, bus, opto, and FET compressor topologies in C++
seo_title: Feed-Forward, Bus, Opto & FET Compressor DSP | Infinite
description: How Infinite's Dynamics node implements clean, VCA bus, opto, and feedback FET compressor topologies in C++ with quadratic soft-knee gain reduction.
date: 2026-12-10
category: product
tags: [audio dsp, compressor, dynamics, c++, mixing]
keywords: compressor topologies in c++, feed-forward vs feedback compressor, decoupled peak detector, opto compressor release, soft knee gain computer
image: assets/blog_feed-forward-bus-opto-fet-compressor-dsp.png
image_alt: Block diagram of Infinite's Dynamics compressor topologies: clean feed-forward, decoupled VCA bus, dual-stage opto memory, and feedback FET with 90 Hz sidechain high-pass
status: published
---

A digital compressor's character rarely comes from its static ratio alone. Two compressors set to the same `4:1` ratio, `10 ms` attack, and `100 ms` release will groove, pump, or grab transients in completely different ways depending on three architectural choices: where the detector taps the signal, how the attack and release smoothers are coupled, and how the knee transitions into gain reduction.

In [Infinite](https://infinitedevices.org/), the **Dynamics** audio effect node (`DynamicsKernel` in `src/audio/dsp/DynamicsKernel.h`) implements four distinct compressor topologies behind a unified control surface: `clean`, `bus`, `opto`, and `FET`. Every style shares the same six continuous controls (`threshold`, `ratio`, `attack`, `release`, `makeup`, and `mix`) plus switches for Peak vs `20 ms` RMS detection, external sidechain routing, a `90 Hz` detector high-pass filter, and an optional `analog` transformer-saturation stage.

![Block diagram of Infinite's Dynamics compressor topologies: clean feed-forward, decoupled VCA bus, dual-stage opto memory, and feedback FET with 90 Hz sidechain high-pass](https://infinitedevices.org/assets/blog_feed-forward-bus-opto-fet-compressor-dsp.png)

## Quadratic soft-knee gain computation

Rather than exposing a separate knee knob, each style in `DynamicsDsp` carries a fixed knee width tuned to its hardware counterpart: `6.0 dB` for `clean`, `10.0 dB` for `bus`, `18.0 dB` for `opto`, and `2.0 dB` for `FET`.

The static gain computer follows Giannoulis, Massberg, and Reiss (JAES 2012, equation 4), computing the effective overshoot `OverDb` through a quadratic spline across `[-W/2, +W/2]` around `thresholdDb`:

```cpp
inline float OverDb(float delta, float W)
{
   if (2.0f * delta < -W)
      return 0.0f;
   if (2.0f * delta > W)
      return delta;
   const float t = delta + W * 0.5f;
   return (t * t) / (2.0f * W);
}
```

Because `OverDb` is C1-continuous at both ends of the knee, the derivative of the gain curve never jumps as the input level crosses the threshold. That keeps harmonic distortion low even when modulating `threshold` or `ratio` at audio rate through Infinite's lock-free `ParamMailbox`.

## Clean and decoupled VCA bus smoothing

Both `clean` and `bus` are feed-forward topologies, but they smooth the target gain reduction differently:

| Style | Topology | Knee width | Detector smoothing | Release behaviour |
|---|---|---|---|---|
| `clean` | Feed-forward | `6.0 dB` | Branching first-order | Single exponential stage |
| `bus` | Feed-forward | `10.0 dB` | Smooth decoupled | Release hold feeds attack stage |
| `opto` | Feed-forward | `18.0 dB` | Level-weighted attack | Dual-stage (`40 ms` + `400-1500 ms`) |
| `FET` | Feedback | `2.0 dB` | Branching with loop floor | Scaled output slope `(R - 1)` |

In `clean` mode, `DynamicsKernel::ProcessBlock` uses a standard branching ballistics filter: if `targetReductionDb > mSmoothedReductionDb`, it tracks upward with `attackCoeff`; otherwise it relaxes with `releaseCoeff`.

In `bus` mode, the detector uses the **smooth decoupled** topology from Giannoulis, Massberg, and Reiss (§III). A release-only peak-hold envelope `mDecoupledDb` catches every peak above the current envelope and decays at `releaseCoeff`, while a second first-order filter smooths `mSmoothedReductionDb` toward `mDecoupledDb` at `attackCoeff`:

```cpp
mDecoupledDb = std::max(
   targetReductionDb,
   releaseCoeff * mDecoupledDb + (1.0f - releaseCoeff) * targetReductionDb);
mSmoothedReductionDb =
   mDecoupledDb + (mSmoothedReductionDb - mDecoupledDb) * attackCoeff;
```

Decoupling the two time constants prevents the attack and release stages from fighting each other on dense bus material. Even with a slow `30 ms` attack designed to let snare transients punch through, the release envelope begins recovering immediately after the peak passes, producing steady VCA bus glue without pumping.

## Dual-stage optical cell memory

Real electro-optical compressors rely on a light-emitting element driving a cadmium-sulphide photocell. When the cell has barely been illuminated, its resistance drops slowly; when it has been hit hard for several bars, charge carriers linger and the tail stretches out.

In `opto` mode, `DynamicsKernel` models both effects without expensive lookup tables:

1. **Program-dependent attack**: When `targetReductionDb > mSmoothedReductionDb`, the attack time is scaled by `1.0f + 1.5f * expf(-mSmoothedReductionDb / 6.0f)`. Light compression near the `18.0 dB` knee enters gently, while deeper peaks speed up toward the dialled attack time.
2. **Weighted dual-stage release**: An internal memory state `mOptoMemoryDb` integrates recent gain reduction slowly (`0.005f` during attack, `0.0002f` during release). On release, `DynamicsKernel` blends a fast `40 ms` transient recovery (`fastRelCoeff`) with a slow cell tail clamped between `400 ms` and `1500 ms` (`slowRelCoeff`), weighted by `clamp(mOptoMemoryDb / 12.0f, 0.2f, 0.85f)`.

Short vocal plosives recover quickly through the `40 ms` stage so the next syllable stays open, whereas sustained bass notes build `mOptoMemoryDb` and glide back smoothly.

## Feedback FET topology and loop stability

Classic FET compressors place the sidechain detector after the gain-reduction element rather than before it. In `FET` mode (when external sidechain is off), `DynamicsKernel` multiplies the linked peak level by the previous sample's linear gain `mLastGain` before converting to decibels.

Because the detector sees the already-compressed output `x_out = x_in * G`, achieving the same steady-state `R:1` transfer curve requires scaling the overshoot by `(ratio - 1.0f)` instead of `(1.0f - 1.0f / ratio)`:

```cpp
targetReductionDb = overDb * (ratio - 1.0f);
attackCoeff = std::max(attackCoeff, 1.0f - 1.0f / ratio);
```

That second line is critical for stability. With a one-sample feedback path around a high-ratio gain computer, letting `attackCoeff` drop toward zero causes the loop gain to exceed unity at Nyquist and ring on sharp transients. Clamping `attackCoeff >= 1.0f - 1.0f / ratio` bounds the closed-loop step response while preserving the fast, aggressive grab that makes FET compression work on drums and parallel buses.

## Sidechain high-pass and transformer warmth

Two optional stages wrap the core detector and audio path:

- **Detector-only 90 Hz high-pass (`scHpf`)**: A `12 dB/oct` trapezoidal state-variable filter (`DspMath::TptSvf`, Q `0.707`) filters the detector channels at `90 Hz` while leaving the audio path untouched. Kick-drum sub energy stops modulating the whole mix.
- **Analog transformer stage (`analog`)**: Enabling `analog` inserts asymmetric `tanh` saturation before (`0.08f`) and after (`0.05f`) the VCA gain stage, paired with a dynamic one-pole low-pass filter whose cutoff drops from `20 kHz` down to `8 kHz` (`800 Hz` per dB past `6 dB` of reduction).

Because `DynamicsKernel` runs with zero sample latency (`LatencySamples() == 0`), it drops cleanly into parallel drum chains alongside Infinite's [zero-overshoot true-peak limiter](https://infinitedevices.org/blog/zero-overshoot-true-peak-limiter-lookahead-dsp.html) or [ADAA multi-stage saturator](https://infinitedevices.org/blog/adaa-waveshaping-and-multi-stage-saturation-dsp.html) without extra delay compensation.

To hear all four topologies on your own stems or inspect the **Dynamics** node inside a live patch, [download Infinite](https://infinitedevices.org/download.html) for macOS, Windows, or Linux, or browse ready-to-run audio chains in the [patch library](https://infinitedevices.org/library.html).
