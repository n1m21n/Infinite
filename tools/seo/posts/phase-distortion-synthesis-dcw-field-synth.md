---
title: Phase distortion synthesis and windowed resonance in Field Synth
seo_title: Phase Distortion Synthesis in Field Synth | Infinite
description: Build a Casio CZ-style dual-line phase distortion synth in Infinite using Field Synth, envelope-swept DCW warping, windowed resonance, and a free .inf patch.
date: 2026-12-20
category: product
tags: [synthesis, phase distortion, field language, sound design, dsp]
keywords: phase distortion synthesis, casio cz synth patch, dcw wave shaping, windowed resonance dsp, field synth infinite
image: assets/blog_phase-distortion-synthesis-dcw-field-synth.png
image_alt: Midnight-blue diagram showing a linear phase ramp warped by a DCW curve into a sharp cosine waveform alongside a windowed resonant pulse in Infinite.
status: published
---

Phase distortion synthesis was Casio's practical answer to FM synthesis in the mid-1980s. Instead of modulating one oscillator's frequency with another at audio rate, phase distortion takes a standard linear phase ramp and bends it nonlinearly before feeding it into a cosine lookup table. Because a single knob, traditionally called DCW (digitally controlled waveform), smoothly bends the phase from a straight line into a sharp kink, you get the bright harmonic sweep of a resonant low-pass filter without needing a separate filter block.

In this guide we break down how dual-line phase distortion and windowed resonance work sample by sample inside Infinite's `Field Synth` node, using the free [Casio CZ Phase Distortion Synth patch](https://infinitedevices.org/library/casio-cz-phase-distortion-synth.html) from the [Infinite Library](https://infinitedevices.org/library.html).

## Patch architecture

The patch fits in six nodes and runs natively in Infinite on macOS, Windows, and Linux:

- `Note Sequencer` (`notes`): 16-step sequence running at `rateBeats 0.5` across a C minor arpeggio (MIDI notes 48, 51, 55, 58, 60, and 63).
- `Field Synth` (`synth`): holds the entire dual-line phase distortion engine, envelope generator, windowed resonant oscillator, one-pole smoother, and soft saturator in 17 lines of Field code.
- `Audio Out` (`speakers`): sends the stereo output directly to your audio interface.
- `Shape` (`pic`) and `Output` (`out`): provide a minimal visual canvas output paired to the patch.

To test the patch right away, download [casio-cz-phase-distortion-synth.inf](https://infinitedevices.org/assets/templates/casio-cz-phase-distortion-synth.inf) and open it via File, Open in Infinite. If you are new to the app, you can download the free standalone build from the [Infinite homepage](https://infinitedevices.org/).

## Inside the Field Synth kernel

`Field Synth` exposes four modulatable parameters with explicit bounds:

```text
param float dcw = 0.72 [0.05, 1.0];
param float resonance = 0.58 [0.0, 1.0];
param float detune = 0.28 [0.0, 1.0];
param float decay = 0.62 [0.1, 1.0];
```

Five `state` cells persist across samples: two phase accumulators (`p1` and `p2`), the envelope value (`env`), the previous gate state (`pg`), and a one-pole low-pass register (`lp`).

### Gate edge detection and exponential envelope

Rather than instantiating a separate ADSR node, the patch derives a single-sample trigger directly from the incoming `gate` signal:

```text
trig = (gate > 0.5) * (pg <= 0.5);
pg = gate;
env = (env + trig * (1.0 - env)) * (1.0 - (0.00012 + (1.0 - decay) * 0.00032) * (1.0 - 0.80 * gate));
```

On the rising edge of `gate`, `env` jumps to `1.0`. While `gate` stays high, the decay multiplier is scaled by `0.20` (`1.0 - 0.80 * gate`), giving a slow sustain droop. Once the gate drops, the full decay coefficient pulls `env` back toward zero at a rate controlled by `decay`.

### Dual-line phase accumulators and DCW warping

Two oscillators run in parallel, with the second line slightly detuned upward by up to 0.6 percent (`detune * 0.006`):

```text
p1 = (p1 + freq / sr) % 1.0;
p2 = (p2 + (freq * (1.0 + detune * 0.006)) / sr) % 1.0;

warp = dcw * env * 2.4;
s1 = cos(p1 * 6.2831853 + warp * sin(p1 * 6.2831853));
s2 = cos(p2 * 6.2831853 + warp * 0.8 * sin(p2 * 6.2831853));
```

Instead of a piecewise-linear knee (like the original CZ-101 ROM tables), this patch uses a smooth sinusoidal phase warp: adding `warp * sin(2 * pi * p)` to the linear phase ramp compresses one half of the cosine cycle and stretches the other. When `warp` is close to zero, the output is a pure cosine wave. As `dcw * env` rises toward `2.4`, the waveform leans forward into a bright, saw-like ramp with rich upper harmonics. Giving the detuned line `0.8` times the warp depth creates subtle harmonic beating as the note decays.

### Windowed resonant harmonic inflection

Classic CZ patches also emulate resonant filter sweeps without an actual filter by multiplying the phase of a secondary sine wave by a harmonic ratio and multiplying it by a falling window so it decays cleanly to zero at the end of each cycle (preventing a step discontinuity when the phase wraps):

```text
res1 = sin(p1 * 6.2831853 * (1.0 + resonance * 3.2 * env)) * (1.0 - p1);
```

Here the harmonic multiplier sweeps from `1.0` up to `4.2` times the fundamental as `env` rises and `resonance` approaches `1.0`. The `(1.0 - p1)` ramp window tapers the burst down to zero just before `p1` wraps from `1.0` back to `0.0`. Because this pulse is locked to `p1`'s phase, it stays pitched to the note and produces the nasal, brassy bite associated with 1980s digital synthesisers.

### Mixing, smoothing, and soft saturation

The final stage blends both phase-distorted lines with the windowed resonance, applies a gentle one-pole low-pass filter to tame extreme digital edges, and shapes peaks with an algebraic soft clipper:

```text
mixSig = (s1 * 0.56 + s2 * 0.46 + res1 * resonance * 0.34) * env * 0.65;
lp = lp + 0.52 * (mixSig - lp);
out = clamp(lp / (1.0 + abs(lp * 0.40)), -0.90, 0.90);
```

The `lp / (1.0 + abs(lp * 0.40))` curve gently compresses loud resonant peaks without hard digital clipping, and the final `clamp` guarantees the output stays within `[-0.90, 0.90]`.

## Honest limits and trade-offs

- **No anti-aliasing on high notes:** Smooth sinusoidal phase warping avoids the sharp corner discontinuities of piecewise-linear CZ tables, so aliasing is mild at low and mid frequencies. At high MIDI notes with `dcw` near `1.0` and high `resonance`, upper harmonics can still fold past Nyquist because this compact `Field Synth` patch does not use oversampling or PolyBLEP correction.
- **Simple smoothing filter:** The one-pole filter (`lp + 0.52 * (mixSig - lp)`) has a fixed coefficient rather than a sample-rate-independent cutoff frequency. For true analogue-style resonant filtering, pair the oscillator with Infinite's [zero-delay feedback filters](https://infinitedevices.org/blog/zero-delay-feedback-ladder-ms20-diode-filters-dsp.html).
- **Monophonic voice state:** This starter patch holds a single set of `state` variables. For polyphonic chords you can duplicate `Field Synth` or explore [per-sample DSP audio kernels in Field](https://infinitedevices.org/blog/per-sample-dsp-audio-kernels-in-field-language.html).
- **Platform notes:** Infinite is a young, actively developed project. The standalone app is free and open source on macOS, Windows, and Linux; there is no AAX plugin format for Pro Tools.

## Try the patch and tweak it

Download the free [Casio CZ Phase Distortion Synth patch](https://infinitedevices.org/library/casio-cz-phase-distortion-synth.html) and try these quick edits in Infinite:

1. Lower `dcw` to `0.25` and raise `decay` to `0.85` for a warm, glassy electric-piano pluck.
2. Patch an `LFO` or `Audio Analyze` modulator into `resonance` to animate the windowed harmonic sweep across the sequence.
3. Add a `Delay` or `Reverb` node between `synth` and `speakers` for a wide 1980s synthwave tail.
4. Wire the `synth` audio output into `Audio Analyze` to drive the `Shape` node's `size` parameter for a minimal audio-reactive visual.

If you prefer exploring other classic synthesis topologies, browse our guides on [phase-wrapped wavefolding and vactrol LPGs](https://infinitedevices.org/blog/phase-wrapped-wavefolding-and-vactrol-lpg-dsp.html) and [every synthesiser node in Infinite](https://infinitedevices.org/blog/every-synthesizer-node-in-infinite-sound-design-guide.html).
