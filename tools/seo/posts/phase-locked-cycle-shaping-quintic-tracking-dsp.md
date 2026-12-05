---
title: Phase-locked cycle shaping with quintic tracking and mipmapped tables
seo_title: Phase-Locked Cycle Shaping DSP | Infinite
description: How Infinite's Cycle Shaper uses 6-point quintic tracking, phase-locked synthesis, and 10-mip band-limited tables for aliasing-free cycle shaping DSP.
date: 2026-12-06
category: product
tags: [audio dsp, waveshaping, anti-aliasing, phase locking, c++]
keywords: cycle shaping dsp, quintic zero crossing, phase-locked waveshaping, band-limited wavetable mipmaps, audio dsp c++
image: assets/blog_phase-locked-cycle-shaping-quintic-tracking-dsp.png
image_alt: Signal flow diagram of Cycle Shaper showing 6-sample quintic zero-crossing and crest tracking, phase-locked oscillator correction, and 10-mip band-limited table crossfading
status: published
---

Cycle-by-cycle waveshaping replaces every individual wavecycle of an incoming audio signal with an idealised geometric waveform (such as a sine, square, or triangle) that matches the original cycle's period and peak amplitude. Unlike static memoryless waveshapers that bend a waveform through a transfer curve, a cycle shaper rebuilds the timbre from scratch while preserving pitch, phrasing, and dynamic contour.

In practice, naive cycle shapers fail on two fronts: integer-sample boundary jitter and un-band-limited edges. In [Infinite](https://infinitedevices.org/), the **Cycle Shaper** node (`CycleShaperKernel` in `src/audio/dsp/CycleShaperKernel.h`) solves both problems by pairing a 6-point Lagrange quintic tracker with a phase-locked oscillator reading from 10-level band-limited mipmap tables.

![Signal flow diagram of Cycle Shaper showing 6-sample quintic zero-crossing and crest tracking, phase-locked oscillator correction, and 10-mip band-limited table crossfading](https://infinitedevices.org/assets/blog_phase-locked-cycle-shaping-quintic-tracking-dsp.png)

## Why whole-sample cycle buffers alias and glitch

Infinite's previous Cycle Shaper implementation buffered each incoming cycle between whole-sample upward zero crossings and replayed a naive geometric buffer of the previous cycle's length, restarting at every crossing. That architecture introduced three measurable defects:

1. **Period-length alternation**: When an input frequency does not divide the sample rate evenly, the integer sample count alternates between two adjacent lengths (for example, `239` and `240` samples). Replaying the previous integer buffer caused playback to truncate or run out one sample early, creating a discontinuity on every cycle.
2. **Naive edge aliasing**: Writing raw mathematical square and triangle transitions directly at the base sample rate folds harmonics above Nyquist back into the audible spectrum.
3. **Unreported latency**: Buffering a full cycle before replaying it meant the output played one cycle late while reporting zero latency to the graph.

In Infinite's `ALIASTEST` suite (`src/app/selftest/AliasTests.cpp`), that earlier design measured `-10 dB` of non-harmonic spurious energy on a plain `5 kHz` sine wave.

## Sub-sample tracking with a 6-point Lagrange quintic

`CycleShaperKernel` eliminates integer-boundary jitter by locating both upward zero crossings and cycle crests to a fraction of a sample using a 6-sample history ring (`hist[0..5]`), where `hist[3]` is the sample currently being output and `hist[4..5]` provide `kLookAhead = 2` samples of look-ahead.

Through those six samples centred on the event (`t = -2..3`), `Interp6()` evaluates a 6-point Lagrange quintic polynomial:

- **Zero-crossing root finding**: When `h[2] <= 0.0f` and `h[3] > 0.0f`, `CrossingFraction()` seeds a bisection-safeguarded Newton-Raphson solver from the straight-line crossing estimate and converges to within `1e-9` samples in at most 8 iterations.
- **Crest-peak estimation**: Whenever `|h[2]|` is a local maximum against `|h[1]|` and `|h[3]|`, `CrestHeight()` runs a 24-iteration golden-section search over `[-0.5, 0.5]` samples around `h[2]` to recover the true inter-sample peak.

At `5 kHz` (`48 kHz` sample rate), a full cycle spans fewer than 10 samples, so nearest-sample peak picking wanders by several percent from cycle to cycle. Even a 3-sample quadratic interpolant left roughly `-50 dB` of jitter sidebands in `ALIASTEST`. Moving to the 6-point quintic pushes the measured noise floor down to `-75 dB` at `5 kHz` (`-105 dB` at `500 Hz`), matching the aliasing discipline used across Infinite's [virtual analog oscillators](https://infinitedevices.org/blog/aliasing-free-virtual-analog-dsp-blep-zdf-oversampling.html).

## Phase-locked oscillator and amplitude ramping

Rather than resetting a buffer on every crossing, `CycleShaperKernel` drives a phase-continuous oscillator (`phase` in `[0, 1)`, phase increment `inc` in cycles per sample). When a valid cycle (`4.0 <= period <= 2048` samples, roughly `23 Hz` to `12 kHz` at `48 kHz`) exceeds `threshold`:

- **Period smoothing**: If the newly measured period sits within `10%` of the running period, it is averaged (`0.5 * (s.period + measured)`) so steady pitches remain rock-solid while real pitch bends settle within a couple of cycles.
- **Half-error phase lock**: The target phase at the current sample is `target = after / period`, where `after = 1.0 - frac`. The wrapped phase error `err = target - s.phase` in `[-0.5, 0.5)` steers the next cycle's increment via `s.inc = (1.0 + 0.5 * err) / period`. Correcting half the phase error per cycle keeps the synthesised wave locked to the input without hard resets or clicks.
- **Per-cycle amplitude ramp**: Instead of stepping `amp` abruptly at the crossing, `ampStep` ramps linearly from the previous peak to the new `cyclePeak` across `max(1, (int)period)` samples.

## 10-level mipmapped tables and edge smoothing

For Sine (`waveform = 0`), the kernel evaluates `std::sin(2 * pi * phase)` directly. For Square (`waveform = 1`) and Triangle (`waveform = 2`), `ShapeTables::Build()` precomputes `kMips = 10` fundamental-normalised tables (`kTableSize = 1024` plus one guard sample) on the main thread when the kernel is constructed, with odd-harmonic ceilings stepping down by octaves (`512, 256, ..., 1`).

During `ProcessBlock()`, the kernel selects the continuous mip level:

```cpp
const float mipPos = std::clamp(
   1.0f + (float)std::log2(std::max(1.0e-9, (double)kTableSize * edgeSamples * s.inc)),
   0.0f, (float)(kMips - 1));
```

Adding `1.0f` guarantees that both crossfaded levels (`lo` and `hi`) remain strictly below Nyquist, because the oscillator runs at the base sample rate without a post-decimation filter. The `smooth` parameter (`0..32` samples) sets `edgeSamples = max(1, smoothSamples)`: since a band-limited square with `H` harmonics rises in roughly `period / (2 * H)` samples, increasing `smooth` caps the harmonic ceiling to produce a controlled `N`-sample transition edge.

## Threshold gating, analog saturation, and PDC

Inputs quieter than `threshold` (`-60` to `0 dB`, default `-36 dB`), as well as DC or sub-audio signals that go more than `2048` samples without an upward crossing, trigger a `5 ms` exponential fade (`mGateCoeff = exp(-1 / (0.005 * sampleRate))`) back to the look-ahead-delayed dry input `x = hist[3]`. An optional `analog` toggle routes the shaped output through `AnalogDsp::AsymTanh(y)` before the linear `mix` blend.

Because `LatencySamples()` returns `kLookAhead` (`2` samples), Infinite's [lock-free PDC engine](https://infinitedevices.org/blog/lock-free-audio-graph-pdc-and-parameter-mailboxes.html) automatically aligns any parallel branches with zero manual delay compensation.

To hear Cycle Shaper on live synths, basses, or drum busses, [download Infinite](https://infinitedevices.org/download.html) or browse patches in the [preset library](https://infinitedevices.org/library.html).
