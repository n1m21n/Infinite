---
title: Reaktor vs Infinite: sample-rate DSP and patch architecture
seo_title: Reaktor vs Infinite: Modular DSP Comparison
description: Compare Native Instruments Reaktor Core and Blocks with Infinite's Field Synth and unified audio-visual graph, with a free complex oscillator .inf patch.
date: 2026-12-24
category: product
tags: [reaktor, modular, dsp, field, comparison]
image: assets/blog_reaktor-vs-infinite-modular-dsp-migration.png
image_alt: Comparison diagram mapping Reaktor Core and Blocks workflows to Infinite's Field Synth node graph and audio-reactive visual output
keywords: reaktor vs infinite, reaktor alternative, modular dsp comparison, buchla complex oscillator, field synth
status: published
---

Native Instruments Reaktor has defined modular software DSP for decades. Its split between high-level ensembles, Blocks, and sample-accurate Core cells lets builders wire custom oscillators, filters, and physical models without leaving a visual canvas.

[Infinite](https://infinitedevices.org/) approaches the same problem from a different angle: instead of building every oscillator out of dozens of low-level math boxes, you wire high-level audio, note, modulator, and GPU visual nodes together, and drop straight into text-based [Field code](https://infinitedevices.org/blog/field-language-write-what-a-node-does.html) whenever you want per-sample control.

If you are evaluating a Reaktor alternative and want to know what maps cleanly, what works differently, and where Reaktor is still ahead, this guide lays out the trade-offs alongside a free downloadable patch: [Buchla Complex Oscillator Synth](https://infinitedevices.org/library/buchla-complex-oscillator-synth.html).

## Architecture comparison

| Area | Reaktor (Primary / Core / Blocks) | Infinite (Graph + Field) |
|---|---|---|
| Per-sample DSP authoring | Visual Core dataflow cells with OBC memory | Text kernels inside **Field Synth** and **Field Effect** |
| Control and audio signals | Separate event and audio wire rates | Sample-rate audio, note events, and lock-free modulator bindings |
| Visual and GPU output | Minimal UI meters and XY scopes inside panels | Native 2D/3D GPU shaders, **Shape**, **Render 3D**, and video output |
| Plugin format support | Runs as VST3/AU/AAX inside a DAW; does not host VST3 inside | Hosts VST3/AU plugins on the canvas; paid Infinite plugin for DAW use |
| Linux support | macOS and Windows only | macOS, Windows, and Linux |
| Preset ecosystem | Vast User Library built over 25 years | Growing library of 1,100+ free `.inf` patches |
| Licence | Paid commercial licence | Standalone app is free and open source; DAW plugin is paid |

## Where Reaktor stays ahead

Honest limits matter when choosing a DSP workbench. Reaktor still wins in three practical areas:

1. **Decades of finished instruments.** The Reaktor User Library contains thousands of battle-tested ensembles, granular machines, and commercial expansions that have no direct equivalent in a younger project like Infinite.
2. **AAX support.** If your studio runs strictly inside Pro Tools, Reaktor supports AAX. Infinite does not ship an AAX plugin.
3. **Visual dataflow debugging.** In Reaktor Core, you can watch wire values and structure routing inside nested macros without writing text. If you strongly prefer wiring adders and unit delays as boxes rather than typing code, Core feels more natural.

For a wider look at how Infinite compares with other modular and visual tools, see [Infinite vs TouchDesigner, Max/MSP, VCV Rack, and Resolume](https://infinitedevices.org/blog/infinite-vs-touchdesigner-max-msp-vcv-rack-resolume.html).

## Mapping core primitives to Field Synth

If you do enjoy writing sample-rate algorithms, migrating a Core macro into an Infinite **Field Synth** node tends to shrink a crowded graph into roughly twenty lines of readable expressions. Here is how the core primitives map:

| Reaktor Core concept | Infinite Field equivalent |
|---|---|
| Panel knob or control | `param float name = default [min, max]` |
| Read/write OBC memory cell (`z^-1`) | `state float name = 0` |
| Sample rate (`SR.R`) | `sr` |
| Gate and pitch inputs | `gate` and `freq` |
| Router / compare mux | `if(cond, a, b)` |
| Hard-bound safety clip | `clamp(x, lo, hi)` |

Unlike classic event-rate wiring in Reaktor Primary, a Field kernel executes its statements straight through on every sample, and every `param` declaration automatically appears as a modulatable knob on the node body.

## Inside the free patch: Buchla Complex Oscillator Synth

You can inspect this workflow directly by opening [Buchla Complex Oscillator Synth](https://infinitedevices.org/library/buchla-complex-oscillator-synth.html) (`buchla-complex-oscillator-synth.inf`). The patch connects seven nodes:

- **Random Note Generator** (`notes`): sends MIDI notes between 36 and 60 at `rateBeats 0.5`.
- **Field Synth** (`synth`): runs the dual-oscillator and wavefolder kernel below.
- **Audio Out** (`speakers`): stereo output monitoring.
- **Audio Analyze** (`ana`): reads the synth output and drives visual modulation.
- **Shape** (`pic`) into **Output** (`out`): a periwinkle square (`fillColor 0.655 0.694 1.0`, `size 0.25`) whose `sizeX` and `sizeY` are modulated by `ana` from `0.15` to `0.45`.
- **Comment**: short text note inside the canvas.

Here is the exact **Field Synth** kernel from `buchla-complex-oscillator-synth.inf`:

```field
param float fmRatio = 1.5 [0.25, 8.0]
param float fmIndex = 1.8 [0.0, 5.0]
param float timbre = 0.55 [0.0, 1.0]
param float symmetry = 0.5 [0.1, 0.9]
param float warmth = 0.7 [0.0, 1.0]
state float pCore = 0
state float pMod = 0
state float env = 0
state float lp = 0

target = if(gate > 0.5, 1.0, 0.0)
env = if(target > env, env + (target - env) * 0.03, env - env * 0.0004)

baseFreq = clamp(freq, 20.0, 4000.0) / sr
modFreq = baseFreq * fmRatio

pMod = (pMod + modFreq) % 1.0
modVal = sin(6.2831853 * pMod) * fmIndex

pCore = (pCore + baseFreq * (1.0 + modVal)) % 1.0

tri = if(pCore < symmetry, pCore / symmetry, (1.0 - pCore) / (1.0 - symmetry)) * 2.0 - 1.0

foldInput = tri * (1.0 + timbre * 3.5)
folded = sin(foldInput * 3.14159265)

u = folded * 1.6
sat = u / (1.0 + abs(u) * 0.32)

fCut = clamp(baseFreq * 8.0 * (1.0 + timbre), 0.01, 0.45)
lp = lp + fCut * (sat - lp)

out = lp * env * (0.35 + warmth * 0.25)
```

## Notes on the real DSP behaviour

Reading the actual patch code reveals a few useful details compared with the short library summary:

1. **Through-zero linear FM, not exponential FM.** The phase increment `baseFreq * (1.0 + modVal)` scales the carrier linearly by the modulator. Because `fmIndex` reaches `5.0`, `1.0 + modVal` swings negative during peaks, reversing the carrier phase increment rather than shifting pitch exponentially in octaves. That keeps pitch centred more tightly under heavy modulation than exponential FM.
2. **One-pole envelope smoothing.** Instead of a vactrol-modelled low-pass gate, `env` uses a simple asymmetric one-pole follower (`0.03` on attack, `0.0004` on release). At 48 kHz, a `0.0004` per-sample decay gives a long, soft tail with no hard click.
3. **Sinusoidal wavefolding.** Pushing `tri` through `sin(foldInput * 3.14159265)` smoothly folds peaks back whenever `foldInput` exceeds 0.5, producing west-coast harmonic sidebands. A soft algebraic saturator (`u / (1.0 + abs(u) * 0.32)`) and a tracking one-pole low-pass filter (`fCut = clamp(baseFreq * 8.0 * (1.0 + timbre), 0.01, 0.45)`) tame aliasing and upper harshness.
4. **Built-in audio-visual patching.** In Reaktor, animating a reactive visual stage usually means sending audio or OSC to a second app. Here, **Audio Analyze** sits directly beneath **Field Synth** and modulates **Shape** on the same canvas with two modulation cables.

## How to try the patch

1. [Download Infinite](https://infinitedevices.org/download.html) for macOS, Windows, or Linux. The standalone app is free and open source.
2. Grab the free `.inf` file from the [Buchla Complex Oscillator Synth library page](https://infinitedevices.org/library/buchla-complex-oscillator-synth.html).
3. Open it via **File > Open** in Infinite. Play with `fmRatio` (`1.5` defaults to a fifth above the fundamental) and sweep `timbre` from `0.0` to `1.0` to hear the wavefolder open up while watching the square pulse in the output view.
4. Swap **Random Note Generator** for a **Note Sequencer** or **Midi Notes** node if you want to play the voice from a keyboard or DAW track.

If you are experimenting with custom DSP on Linux, macOS, or Windows and want audio synthesis and GPU visuals in one patch file, this template is a compact starting point you can edit live in seconds.
