---
title: Phase-wrapped wavefolding and vactrol low-pass gates in DSP
seo_title: Phase-Wrapped Wavefolding & Vactrol LPG DSP | Infinite
description: How Infinite builds periodic phase-wrapped wavefolding with 8x oversampling and mip-level anti-aliasing in C++, paired with a free Buchla-style LPG patch.
date: 2026-12-19
category: product
tags: [audio dsp, wavefolding, west coast synthesis, oversampling, c++]
keywords: phase-wrapped wavefolding, wavefolding dsp c++, vactrol low pass gate, wavetable shaper oversampling, buchla easel field patch
image: assets/blog_phase-wrapped-wavefolding-and-vactrol-lpg-dsp.png
image_alt: Signal-flow diagram showing Infinite's Wavetable Shaper 8x oversampled phase-wrapped wavefolder and the coupled 2-pole vactrol low-pass gate in Field Synth
status: published
---

Most distortion plugins shape peaks by clamping them against a ceiling. West Coast synthesis takes the opposite route: when a signal exceeds a threshold, a wavefolder bends the peak back towards zero, creating dense, animated harmonic overtones even from a plain sine or triangle wave. In digital audio, however, folding creates harmonics that grow rapidly with both input amplitude and input frequency, which produces severe aliasing if left unchecked.

In [Infinite](https://infinitedevices.org/), wavefolding appears in two distinct forms: the anti-aliased **Wavetable Shaper** audio effect (`src/audio/dsp/WavetableShaperKernel.h`), and the per-sample **Field Synth** scripting engine (`src/nodes/FieldSynthNode.cpp`), which powers the free [Buchla Easel LPG Synth patch](https://infinitedevices.org/library/buchla-easel-lpg-synth.html) from the library.

![Signal-flow diagram showing Infinite's Wavetable Shaper 8x oversampled phase-wrapped wavefolder and the coupled 2-pole vactrol low-pass gate in Field Synth](https://infinitedevices.org/assets/blog_phase-wrapped-wavefolding-and-vactrol-lpg-dsp.png)

## Periodic phase-wrapped wavefolding in C++

Rather than hard-coding a single polynomial or trigonometric folder, `WavetableShaperKernel` turns any wavetable frame into a periodic transfer curve. The input sample `x` (plus a `bias` offset) scales the read phase of the wavetable according to `driveDb`:

```cpp
inline double ReadPhase(float x, float driveDb, float bias)
{
   return 0.5 + 0.5 * (double)(x + bias) * (double)DspMath::DbToLinear(driveDb);
}
```

When `driveDb` pushes the phase outside `[0, 1]`, `Wavetable::Sample` wraps `phase01 -= floor(phase01)`. Because every bank table is synthesised from a finite harmonic series, the waveform is periodic and continuous end-to-end. Wrapping past the end of the table therefore folds the signal smoothly instead of clipping it.

The `position` control morphs across the table's 8 frames, and `stereo` offsets that position in opposite directions for left and right (`position - stereo * 0.5` and `position + stereo * 0.5`) so each channel is folded by a different curve while remaining bit-identical to mono when `stereo` is zero.

## Solving polarity cancellation and DC drift

Two subtle bugs appear quickly in table-based waveshapers when mixed in parallel with a dry signal:

1. **Polarity inversion at zero crossing.** With `x = 0`, `ReadPhase` lands at `0.5`. On a standard sine frame, the slope at phase `0.5` is falling, which turns the raw read into `-sin(pi * x)`. Under a linear dry/wet mix, that inverted wet signal cancelled the dry fundamental, producing a null near `mix = 0.24`. `RawShape` negates the table lookup so the default curve behaves like `+sin(pi * x)`, staying in phase with the input.
2. **DC offset under bias or asymmetric tables.** Adding `bias` or picking an asymmetric wavetable frame shifts the output at `x = 0`. `Shape` subtracts `RawShape(0.0f, ...)` so the zero point stays anchored while the curve symmetry warps, and a `DcBlocker` runs on every channel afterwards.

```cpp
inline float RawShape(float x, int table, float position, float driveDb, float bias, float smooth)
{
   return -ReadAtMip(ReadPhase(x, driveDb, bias), table, position, SmoothToMip(smooth));
}

inline float Shape(float x, int table, float position, float driveDb, float bias, float smooth)
{
   const float zeroRef = RawShape(0.0f, table, position, driveDb, bias, smooth);
   return RawShape(x, table, position, driveDb, bias, smooth) - zeroRef;
}
```

## Mip-level anti-aliasing and 8x oversampling

A table-based waveshaper is mathematically identical to a phase-modulated oscillator: harmonic `h` of the transfer table radiates at `h` times the instantaneous speed of the read phase. To keep those harmonics below Nyquist without paying the latency cost of a long FIR decimator, `WavetableShaperKernel` combines two mechanisms:

1. **8x minimum-phase oversampling.** Both the wet path and the dry half of the mix run through matching `MinPhaseOversampler` stages (`kOversample = 8`). As covered in our comparison of [minimum-phase vs linear-phase oversampling](https://infinitedevices.org/blog/minimum-phase-vs-linear-phase-oversampling-dsp.html), this cuts latency to 5 or 6 samples instead of the 73 samples required by the linear-phase alternative.
2. **Dynamic mip-level selection.** For each oversampled step, the kernel measures the phase increment `phaseInc` in cycles per sample and selects the coarsest mip level whose highest harmonic stays under Nyquist:

```cpp
inline float MipForPhaseSpeed(double phaseInc)
{
   if (phaseInc <= 1.0e-9)
      return 0.0f;
   return (float)std::log2(2.0 * Wavetable::kMaxHarmonic * phaseInc);
}
```

`ReadAtMip` crossfades continuously between adjacent mip levels (`mipLo` and `mipHi`) using two full frame-interpolated reads, keeping both frames at the same mip level to avoid zipper noise. The user's `smooth` control sets the floor of the mip index, so the shaper is never brighter than requested and only darkens further where folding would otherwise alias.

## West Coast folding and a coupled LPG in Field Synth

For complete instrument voices, Infinite also ships a `West Coast Wavefolder` preset inside `Field Synth` (`src/nodes/FieldSynthNode.cpp`) and the free **Buchla Easel LPG Synth** patch in the online library. The patch wires a **Note Sequencer** into **Field Synth** and out to **Audio Out**, combining a dual complex oscillator (carrier plus ratio-tuned FM modulator), a sinusoidal wavefolder modulated by a slow 0.28 Hz LFO, and a coupled 2-pole low-pass gate:

```text
# Vactrol-style fast attack, exponential tail
dec = clamp(0.9980 + 0.0016 * lpgDecay, 0.997, 0.9997);
env = if(gate > 0.5, env + (1.0 - env) * 0.012, env * dec);

# Complex FM + sinusoidal wavefolder
ph = 6.2831853 * pc + modSig * fmIndex * (0.4 + 0.6 * env);
core = sin(ph);
folded = sin(core * fold * lfoMod * (0.55 + 0.45 * env));
raw = (folded * 0.72 + core * 0.28) * warmth;

# Coupled 2-pole Low-Pass Gate (cutoff tracks vactrol envelope)
gCut = clamp(0.05 + 0.58 * env * env, 0.04, 0.72);
lp1 = lp1 + gCut * (raw - lp1);
lp2 = lp2 + gCut * (lp1 - lp2);
sat = lp2 / (1.0 + abs(lp2 * 0.75));
out = clamp(sat * env * 0.76, -0.92, 0.92);
```

Because `gCut` scales with `env * env`, each note opens both amplitude and brightness together during the attack and darkens into a warm, rounded tail as the envelope decays. For a deeper look at how Field compiles per-sample kernels into audio-thread code, see [per-sample DSP audio kernels in Field language](https://infinitedevices.org/blog/per-sample-dsp-audio-kernels-in-field-language.html).

## Honest limits

- `Wavetable Shaper` uses a discrete table dropdown rather than crossfading smoothly between different wavetables. Parameter smoothing rounds the table index after the mailbox read.
- `Field Synth` scripts execute at the base sample rate without automatic oversampling. Pushing `fold` or `fmIndex` hard on high notes in `buchla-easel-lpg-synth.inf` will introduce audible aliasing unless you raise the session sample rate or soften the modulation index.
- The vactrol in the library patch is a first-order exponential approximation. It does not model the dual-slope memory and light-history lag of a physical CdS photoresistor cell.
- Infinite is a young, MIT-licensed project. There is no AAX format (standalone is free on macOS, Windows, and Linux; VST3/AU plugins are built from the same engine).

## Download the free patch and try it

Download the [Buchla Easel LPG Synth `.inf` patch](https://infinitedevices.org/library/buchla-easel-lpg-synth.html) directly from the Infinite Library, or grab the raw file at [buchla-easel-lpg-synth.inf](https://infinitedevices.org/assets/templates/buchla-easel-lpg-synth.inf). Open it in Infinite via File, Open, press play on the **Note Sequencer**, and experiment with `fold`, `fmIndex`, and `lpgDecay`. For an even cleaner folded tone at extreme drive settings, insert a **Wavetable Shaper** node between **Field Synth** and **Audio Out**.
