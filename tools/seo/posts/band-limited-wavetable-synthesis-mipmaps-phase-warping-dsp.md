---
title: Band-limited wavetable synthesis: spectral mipmaps and phase warping
seo_title: Band-Limited Wavetable Synthesis DSP | Infinite
description: How Infinite's Wavetable node builds 10-mip spectral wavetables and tracks local phase-warp derivatives and BLEP breakpoints for aliasing-free synthesis.
date: 2026-12-07
category: product
tags: [audio dsp, wavetable synthesis, anti-aliasing, phase warping, c++]
keywords: wavetable synthesis dsp, band-limited wavetable mipmaps, phase warping anti-aliasing, audio dsp c++, blep blamp breakpoints
image: assets/blog_band-limited-wavetable-synthesis-mipmaps-phase-warping-dsp.png
image_alt: Signal flow diagram of Infinite's Wavetable engine showing the 10-level spectral mipmap pyramid, local read-speed derivative probing, and breakpoint BLEP correction
status: published
---

Wavetable synthesis looks simple on paper: store a single cycle of a waveform in an array, step a phase accumulator through it, and interpolate between samples. As soon as you play high notes or apply phase warping such as hard sync, bend, or formant scaling, that naive lookup folds harmonics above Nyquist back into the audible spectrum as harsh inharmonic aliasing.

In [Infinite](https://infinitedevices.org/), the **Wavetable** and **Oscillator** nodes solve both problems in wavetable synthesis DSP through a single lock-free engine (`AudioWavetableNode` in `src/nodes/WavetableSynthCore.h`) backed by a precomputed spectral mipmap bank (`Wavetable` in `src/audio/Wavetable.h`). Instead of filtering sampled audio after the fact, every table is synthesised directly from harmonic series and paired with local phase-derivative tracking during playback.

![Signal flow diagram of Infinite's Wavetable engine showing the 10-level spectral mipmap pyramid, local read-speed derivative probing, and breakpoint BLEP correction](https://infinitedevices.org/assets/blog_band-limited-wavetable-synthesis-mipmaps-phase-warping-dsp.png)

## Why time-domain wavetable filtering smears edges

If a wavetable bank starts as time-domain audio samples, building lower-bandwidth mip levels requires low-pass filtering each frame. Even steep windowed-sinc or FFT brick-wall filters introduce passband ripple or pre-ringing around sharp transitions such as a sawtooth ramp or narrow pulse edge, changing the timbre before any note is played.

Infinite avoids time-domain filtering completely. Every one of the `64` factory tables across six categories (`Analog`, `Harmonic`, `Digital`, `Vocal`, `Acoustic`, and `Spectral`) is defined analytically as a harmonic amplitude and integer phase series per morph frame. Synthesising each mip level directly from harmonics `1` through `H` produces a waveform that is strictly band-limited to `H` harmonics with zero energy above its ceiling, while keeping the phase and shape of every retained partial intact.

## Building a 10-level spectral mipmap pyramid

Each table in `Wavetable` stores `kFrames = 8` morph positions, `kMipLevels = 10` mip levels, and `kFrameSize = 1024` floats per cycle. Choosing a power-of-two frame size means both phase wrapping and sine-table indexing (`sine[(h * i + ph) & (kFrameSize - 1)]`) reduce to bitmasks, with no `sinf()` calls inside the inner synthesis loop and no phase drift across `512` harmonics.

The ten mip levels step down by octaves from harmonic ceiling `512` at level `0` (`256`, `128`, `64`, `32`, `16`, `8`, `4`, `2`) down to just the fundamental at level `9`. During `BuildBank()`, the bank is constructed coarsest-first so each harmonic is evaluated only once across the entire pyramid:

```cpp
for (int L = kMipLevels - 1; L >= 0; L--)
{
   for (int h = nextHarmonic; h <= ceilings[L]; h++)
   {
      const float amp = HarmonicAmp(table, t, h);
      if (amp == 0.0f) continue;
      const int ph = HarmonicPhase(table, h);
      for (int i = 0; i < kFrameSize; i++)
         accum[i] += amp * sine[(h * i + ph) & (kFrameSize - 1)];
   }
   nextHarmonic = ceilings[L] + 1;
   std::copy(accum.begin(), accum.end(), bank.data.begin() + bank.Offset(table, frame, L));
}
```

That single-pass accumulation cuts the one-time main-thread build to roughly `150 ms` for all `64 * 8 * 10 * 1024` floats (about `6.9 MB`). Crucially, every mip level of a frame is normalised by the *full-bandwidth* peak (`0.98f / peak`) rather than its own peak, so sliding across a mip boundary during a pitch bend never causes a step in output level.

Once built by `EnsureBuilt()` on the main thread, the bank is immutable. On the audio thread, `Frame()` reads directly from the array with no locks or allocations, and `Sample()` performs two-dimensional linear interpolation across adjacent samples and adjacent morph frames at the *same* mip level so crossfading `position` never mixes two different bandwidths. In Infinite's `DSPTEST` suite (`src/app/selftest/DspFixtures1.cpp`), every table is verified by correlating mip level `4` (ceiling `32`) against harmonic `40` to confirm zero above-ceiling energy.

## Local read-speed tracking for phase warps

Pitch alone does not determine the highest harmonic a wavetable oscillator produces. When a phase-domain warp is active (`hard sync`, `formant`, `bend +`, `bend -`, `pinch`, `skew`, `mirror`, `quantize`, `fm (b)`, or `pd (b)`), the phase trajectory speeds up locally within each cycle. Hard sync can push the read speed up to `16x`, meaning a mip level chosen from the fundamental pitch would still alias heavily.

For any phase-domain warp, `WarpReadSpeed()` in `src/nodes/WavetableSynthCore.h` estimates the instantaneous read speed `|d(read)/dp| * inc` using a one-sided finite difference (`kDelta = 1.0e-4`):

- **Wrap-safe difference**: Phase differences are wrapped into `[-0.5, 0.5)` so a normal `1 -> 0` cycle wrap is not mistaken for infinite speed.
- **Jump detection**: If the step magnitude exceeds `0.25` cycles, a real warp discontinuity (such as a hard-sync reset or quantise step) fell inside the probe interval, so the probe flips to `p - kDelta` on the continuous side.

The resulting effective phase increment feeds `MipForPhaseInc()` (`0.5 / phaseInc`), keeping the local spectrum under Nyquist even as the warp stretches or compresses parts of the cycle. This follows the same anti-aliasing discipline used in Infinite's [virtual analog oscillators](https://infinitedevices.org/blog/aliasing-free-virtual-analog-dsp-blep-zdf-oversampling.html) and [phase-locked Cycle Shaper](https://infinitedevices.org/blog/phase-locked-cycle-shaping-quintic-tracking-dsp.html).

## Breakpoint BLEP correction and honest limits

Slowing down or selecting a coarser mip level handles smooth phase compression, but several warps create sharp corners or step jumps inside the cycle. `WarpBreakpoints()` enumerates the exact base phases in `(0, 1]` where a warp introduces a discontinuity:

- `mirror` places a slope reversal at `0.5`.
- `formant` reaches the end of the cycle at `1 / ratio` and holds, creating a corner.
- `skew` shifts the midpoint corner to `0.5 + 0.49 * amount`.
- `quantize` introduces step jumps at each `k / steps` boundary.
- Every other phase warp (except continuous `fm`) has a discontinuity at `1.0` where the warped cycle wraps.

Knowing those exact phases lets the engine band-limit discontinuities separately rather than treating jumps as local speed. As noted in `WavetableSynthCore.h`, there is one honest limit: the power-law skew `asym +` (`p^e` with `e < 1`) has an unbounded slope at the wrap (a cusp rather than a finite corner), so at extreme depths it relies on local read-speed mip selection alone without voice oversampling.

## Dual engines, TPT filters, and lock-free reads

`WavetableNode` pairs two independent `WavetableEngine` instances over a single `8`-voice polyphonic allocator (`kMaxVoices = 8`, up to `8` unison voices per engine), plus per-engine amplitude, pitch, and filter ADSR envelopes and cross-engine phase modulation or linear through-zero FM (`fmMode`). Each engine can also run a topology-preserving transform state-variable filter (`TptSvf`), where coefficients are computed once per engine per sample and shared across every stage of a cascade up to `36 dB/oct` in stereo.

To explore the 64 spectral tables and 18 warp modes in a live patch, [download Infinite](https://infinitedevices.org/download.html) or load a synth preset from the [preset library](https://infinitedevices.org/library.html).
