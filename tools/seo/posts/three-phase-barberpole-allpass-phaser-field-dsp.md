---
title: Three-phase barberpole allpass phaser in Field DSP
seo_title: Barberpole Allpass Phaser DSP in Field
description: Build a continuous-sweep 6-stage allpass barberpole phaser in Infinite Field Effect with 120-degree modulation, multi-tap notches, and a free .inf patch.
date: 2026-12-22
category: product
tags: [dsp, phaser, field, audio-effects, synthesis]
image: assets/blog_three-phase-barberpole-allpass-phaser-field-dsp.png
image_alt: Diagram of a 6-stage cascaded allpass barberpole phaser driven by three 120-degree offset LFO phases in Infinite
keywords: barberpole phaser dsp, allpass phaser field language, continuous sweep phaser, infinite audio effects, modular phaser patch
status: published
---

A standard phaser sweeps its notches up and down with a single low-frequency oscillator, so you always hear the turnaround point at the top and bottom of the cycle. A barberpole phaser dsp approach breaks that symmetry by feeding parallel or staggered allpass stages from phase-offset modulators, creating the impression of continuous spectral motion rather than a simple pendulum.

This guide walks through the real Field Effect kernel inside Infinite's free [Endless Rising Swirl Phaser Effect](https://infinitedevices.org/library/barberpole-allpass-phaser-fx.html) patch. Every parameter, coefficient, and line of code below comes straight from the downloadable `.inf` file, so you can open it in Infinite, tweak the modulation law, and hear each stage immediately.

## Patch signal path

The template contains seven nodes wired in a straight audio chain alongside a minimal visual placeholder:

- **Note Sequencer** (`notes`): 16 enabled steps running at `rateBeats 0.5`, cycling through a C minor pattern (`48, 51, 55, 58, 60, 58, 55, 51, 48, 55, 58, 63, 58, 55, 51, 48`).
- **Analog** (`src`): the polyphonic subtractive source feeding the effect.
- **Field Effect** (`fx`): the 6-stage cascaded allpass barberpole phaser kernel.
- **Audio Out** (`speakers`): stereo output monitoring.
- **Shape** (`pic`) wired into **Output** (`out`): a quiet visual placeholder with a neutral fill colour (`0.24 0.30 0.36`, `size 0.24`), plus a **Comment** node documenting the patch.

If you want to drop the phaser onto drums, pads, or a hosted VST3 synth instead of the built-in **Analog** voice, delete the **Note Sequencer** and patch your own audio source into the **Field Effect** input pin.

## The Field Effect kernel

In Infinite's [Field language](https://infinitedevices.org/blog/field-language-write-what-a-node-does.html), a per-sample audio effect declares `param` controls (exposed automatically as knobs), `state` variables (persistent across samples), and reads `in`, `sr`, and writes `out`. Here is the exact kernel from `barberpole-allpass-phaser-fx.inf`:

```field
param float rateHz = 0.38 [0.05, 3.0];
param float depth = 0.74 [0.1, 0.95];
param float feedback = 0.46 [0.0, 0.82];
param float mix = 0.72 [0.0, 1.0];
state float lfo = 0; state float fb = 0;
state float a1 = 0; state float a2 = 0; state float a3 = 0;
state float a4 = 0; state float a5 = 0; state float a6 = 0;

lfo = (lfo + rateHz / sr) % 1.0;
ph = 6.2831853 * lfo;

# Three-phase (120-degree offset) allpass coefficients for continuous sweep
c1 = clamp(0.15 + 0.68 * depth * (0.5 + 0.5 * sin(ph)), -0.92, 0.92);
c2 = clamp(0.15 + 0.68 * depth * (0.5 + 0.5 * sin(ph + 2.094395)), -0.92, 0.92);
c3 = clamp(0.15 + 0.68 * depth * (0.5 + 0.5 * sin(ph + 4.188790)), -0.92, 0.92);

src = in + fb * feedback;
y1 = -c1 * src + a1; a1 = src + c1 * y1;
y2 = -c1 * y1 + a2; a2 = y1 + c1 * y2;
y3 = -c2 * y2 + a3; a3 = y2 + c2 * y3;
y4 = -c2 * y3 + a4; a4 = y3 + c2 * y4;
y5 = -c3 * y4 + a5; a5 = y4 + c3 * y5;
y6 = -c3 * y5 + a6; a6 = y5 + c3 * y6;

wet = (y6 + y4 * 0.45 + y2 * 0.25) * 0.65;
fb = wet / (1.0 + abs(wet * 0.8));

out = (in * (1.0 - mix) + fb * mix) * 0.58;
```

## How the three-phase modulation works

The phase accumulator `lfo` wraps in `[0, 1)` at `rateHz / sr` per sample and scales to radians (`ph = 6.2831853 * lfo`). Rather than sweeping all six allpass stages with the same coefficient, the kernel computes three unipolar sine modulators separated by `2.094395` radians (`2 * pi / 3`, or 120 degrees) and `4.188790` radians (`4 * pi / 3`, or 240 degrees).

Each coefficient is mapped into `[0.15, 0.15 + 0.68 * depth]` and hard-clamped to `[-0.92, 0.92]` so the pole never reaches the unit circle and cannot explode into silence or NaN at extreme `depth` settings.

Pairs of stages share each coefficient:

1. Stages 1 and 2 (`a1`, `a2`) share `c1`.
2. Stages 3 and 4 (`a3`, `a4`) share `c2`.
3. Stages 5 and 6 (`a5`, `a6`) share `c3`.

Because one pair is always rising while another falls and the third crosses mid-band, the combined phase response never pauses at a single global turnaround frequency. (Note that the library card summary calls this quadrature phase modulation; strictly speaking, `2 * pi / 3` offsets form a three-phase triad rather than 90-degree quadrature.)

## First-order allpass topology and multi-tap blend

Each stage implements a direct-form transposed first-order allpass filter using one state register:

```field
y = -c * x + a;
a = x + c * y;
```

With unit magnitude across the spectrum and a phase shift that moves from 0 to pi radians as frequency crosses the corner determined by `c`, a cascade of six stages builds three phase-inversion regions. Instead of taking only the final stage `y6`, the kernel taps after each pair:

- `y6` at weight `1.0` (6 stages of phase shift)
- `y4` at weight `0.45` (4 stages of phase shift)
- `y2` at weight `0.25` (2 stages of phase shift)

Summing those three taps creates asymmetric spectral notches with varied depth and spacing. The combined signal scales by `0.65`, then passes through a cheap algebraic soft clipper: `wet / (1.0 + abs(wet * 0.8))`. That saturator keeps high `feedback` settings (up to `0.82`) musical and bounded without needing `tanh`, which matches the real-time constraints we use across our [Field DSP audio kernels](https://infinitedevices.org/blog/per-sample-dsp-audio-kernels-in-field-language.html).

Finally, the output blends the dry input and the soft-clipped wet feedback signal (`in * (1.0 - mix) + fb * mix`), scaled by `0.58` for comfortable headroom on the **Analog** synth.

## Honest limits of this patch

Keeping the entire effect in 28 lines of Field code makes it easy to inspect and modify, with clear trade-offs compared to Infinite's built-in **Phaser** node or a dedicated [delay-free allpass phaser](https://infinitedevices.org/blog/delay-free-allpass-phasers-bbd-chorus-flanger-dsp.html):

- **One-sample feedback delay**: `fb` is updated at the end of the block and read at the start of the next sample. That introduces a one-sample delay inside the global feedback loop, which slightly shifts the upper resonance peaks compared to a zero-delay feedback (ZDF) solver.
- **Mono processing**: the kernel runs on a single scalar signal (`in` and `out`), so it does not offset left and right modulation phases for stereo width. Duplicating the allpass cascade with a phase offset between channels is a straightforward next step.
- **No oversampling**: the algebraic soft clipper `wet / (1.0 + abs(wet * 0.8))` can produce mild aliasing harmonics at very high `feedback` and bright input signals.
- **Not a true Shepard-Risset barberpole**: because the three sine modulators still move smoothly up and down inside `[0.15, 0.83]`, careful listening still hears cyclic ebb and flow rather than an infinite unidirectional glide built from windowed ramp oscillators and crossfades.

## Download and open the patch

Download the free [Endless Rising Swirl Phaser Effect (.inf)](https://infinitedevices.org/library/barberpole-allpass-phaser-fx.html) from the Infinite library, open it via **File > Open** in Infinite (macOS, Windows, or Linux), and press play. Start by pushing `feedback` toward `0.72` and sweeping `rateHz` between `0.15` and `1.4` Hz, then try replacing the `sin(ph + ...)` offsets with sawtooth ramps inside a custom Field kernel to hear how the illusion shifts from cyclical swirl to directional rise.

To explore more free synthesis and effect templates, browse the [Infinite Library](https://infinitedevices.org/library.html) or grab the latest desktop release from the [Infinite homepage](https://infinitedevices.org/).
