---
title: Max/MSP vs Infinite: patching, Gen~ DSP, and visual routing
seo_title: Max/MSP vs Infinite: Patching and Gen~ Comparison
description: Compare Cycling '74 Max/MSP, Gen~, and Jitter with Infinite's unified audio-visual graph and Field DSP kernels, with a free harp synth .inf patch.
date: 2026-12-25
category: product
tags: [max-msp, gen, modular, dsp, comparison]
image: assets/blog_max-msp-vs-infinite-audio-visual-patching-migration.png
image_alt: Comparison diagram mapping Max/MSP, Gen~, and Jitter workflows to Infinite's unified node graph and Field Synth DSP kernel
keywords: max/msp vs infinite, max msp alternative, gen~ vs field dsp, jitter alternative, modular audio visual patching
status: published
---

Cycling '74 Max/MSP has been a standard sandbox for interactive sound, MIDI logic, and live visuals for over thirty years. Its split between message boxes (`Max`), audio-rate objects (`MSP`), sample-accurate DSP (`gen~`), and GPU/matrix rendering (`Jitter`) lets composers build almost anything from first principles.

[Infinite](https://infinitedevices.org/) solves a narrower part of that same space: one unified graph for audio, MIDI, modulators, 2D compositing, and 3D shaders, paired with a text-based [Field language](https://infinitedevices.org/blog/field-language-write-what-a-node-does.html) whenever you want to write per-sample DSP or GPU code directly.

If you already know Max/MSP and are wondering what translates cleanly, what stays different, and where Max is still the better tool, this guide maps the two architectures side by side with a free downloadable patch: [Karplus Sympathetic Waveguide Harp Synth](https://infinitedevices.org/library/karplus-sympathetic-waveguide-harp-synth.html).

## Architecture comparison

| Area | Max/MSP / Gen~ / Jitter | Infinite (Graph + Field) |
|---|---|---|
| Message and control flow | Visual message boxes, hot/cold inlets, `trigger` ordering | Typed audio, note, video, and lock-free modulator cables |
| Per-sample DSP | `gen~` patcher or `GenExpr` codebox | Text kernels inside **Field Synth** and **Field Effect** |
| Visual and 3D rendering | `Jitter` matrices and `jit.gl.*` objects | Built-in **Shape**, **Render 3D**, **Field Pixel**, and 2D/3D Views |
| Plugin hosting | Hosts VST/AU via `vst~` and `mc.vst~` | Hosts VST3/AU nodes on the canvas; paid Infinite plugin for DAW use |
| Linux support | macOS and Windows only | macOS, Windows, and Linux |
| C++ / hardware export | RNBO exports C++, VST3, WebAudio, and Raspberry Pi targets | Headless `.inf` CLI rendering; no RNBO-style C++ or hardware export |
| Licence | Paid subscription or perpetual licence (RNBO sold separately) | Standalone app is free and open source; DAW plugin is paid |

## Where Max/MSP stays ahead

A fair comparison has to name where the older tool wins. Max/MSP remains the stronger choice in three practical cases:

1. **Ecosystem and teaching archive.** Three decades of Max objects, third-party packages, academic patches, and Max for Live devices inside Ableton Live cannot be matched by a younger project like Infinite.
2. **RNBO and embedded targets.** If you need to export a patch to a standalone C++ source bundle, a browser WebAudio worklet, or a Raspberry Pi box, Max with RNBO has a mature export pipeline. Infinite does not ship an embedded C++ export path.
3. **Arbitrary control-rate programming.** Max treats messages, lists, dictionaries, and state machines as first-class patchable citizens. If your piece is mostly algorithmic text, serial hardware protocols, or complex UI logic, Max feels more open-ended.

For a broader overview across other modular and visual platforms, read [Infinite vs TouchDesigner, Max/MSP, VCV Rack, and Resolume](https://infinitedevices.org/blog/infinite-vs-touchdesigner-max-msp-vcv-rack-resolume.html).

## Mapping GenExpr concepts to Field Synth

In Max, most DSP builders eventually drop a `codebox` into `gen~` so they can read state equations top to bottom instead of untangling dozens of `+~`, `*~`, and `history` boxes. Infinite's **Field Synth** takes that same model and exposes every declared `param` as a live, modulatable knob on the node body.

| `gen~` / GenExpr concept | Infinite Field equivalent |
|---|---|
| `Param name(default, min=a, max=b)` | `param float name = default [a, b]` |
| `History name(0)` | `state float name = 0` |
| `samplerate` | `sr` |
| Pitch / gate inputs (`in1`, `in2`) | `freq` and `gate` |
| Conditional mux (`cond ? a : b`) | `if(cond, a, b)` |
| Safety range clamp | `clamp(x, lo, hi)` |

Because a Field kernel executes every statement straight through on each audio sample, there is no right-to-left message ordering or hot/cold inlet debugging to manage. Modulation from an **LFO**, **Audio Analyze**, or MIDI CC feeds straight into the parameter mailbox.

## Inside the free harp synth patch

You can inspect this workflow directly by downloading [Karplus Sympathetic Waveguide Harp Synth](https://infinitedevices.org/library/karplus-sympathetic-waveguide-harp-synth.html) (`karplus-sympathetic-waveguide-harp-synth.inf`). The patch uses six nodes:

- **Note Sequencer** (`notes`): a 16-step sequence running at `rateBeats 0.5` through MIDI notes `50, 57, 54, 62, 50, 55, 59, 57, 50, 52, 54, 57, 50, 62, 59, 54` (a D major / Dorian harp figure).
- **Field Synth** (`synth`): generates the plucked voice from the kernel below.
- **Audio Out** (`speakers`): stereo output monitoring.
- **Shape** (`pic`) wired into **Output** (`out`): a minimal blue-slate shape (`fillColor 0.16 0.24 0.34`, `size 0.24`).
- **Comment**: short patch note inside the canvas.

Here is the exact **Field Synth** kernel from `karplus-sympathetic-waveguide-harp-synth.inf`:

```field
param float damping = 0.42 [0.1, 0.9]
param float pluckBright = 0.68 [0.15, 1.0]
param float sympathy = 0.35 [0.0, 0.8]
param float warmth = 1.35 [0.8, 2.5]
state float p1 = 0
state float p2 = 0
state float pSymp = 0
state float env = 0
state float lp1 = 0

target = if(gate > 0.5, 1.0, 0.0)
decayRate = clamp(1.0 / (sr * (0.25 + damping * 1.4)), 0.0001, 0.03)
env = if(target > env, env + (target - env) * 0.16, env - env * decayRate)

f0 = clamp(freq, 45.0, 2200.0)
p1 = (p1 + f0 / sr) % 1.0
p2 = (p2 + (f0 * 2.002) / sr) % 1.0
pSymp = (pSymp + (f0 * 1.498) / sr) % 1.0

sig = sin(6.2831853 * p1) * 0.55 + sin(6.2831853 * p2) * (0.32 * pluckBright) + sin(6.2831853 * pSymp) * (sympathy * 0.35)
fCut = clamp(0.03 + env * 0.36 * pluckBright, 0.02, 0.42)
lp1 = lp1 + fCut * (sig - lp1)

sat = (lp1 * warmth) / (1.0 + abs(lp1 * warmth) * 0.42)
out = sat * env * 0.54
```

## Reading what the kernel actually does

Inspecting the code shows an important detail that the patch title and library comment gloss over:

1. **Additive detuned sines, not a delay-line waveguide.** Although the patch is named after Karplus-Strong synthesis, there is no delay buffer or comb feedback loop here. Instead, it sums three phase-accumulated sine oscillators: the fundamental (`f0`), a slightly sharp second harmonic (`f0 * 2.002`), and a slightly flat fifth (`f0 * 1.498`) representing sympathetic resonance.
2. **Envelope-tracked brightness.** The decay rate depends on `sr` and `damping`, while `env` opens a one-pole low-pass filter (`fCut = clamp(0.03 + env * 0.36 * pluckBright, 0.02, 0.42)`) on every pluck attack and darkens the note as it rings out.
3. **Soft algebraic saturation.** Scaling the filtered sum by `warmth` and dividing by `1.0 + abs(lp1 * warmth) * 0.42` adds gentle odd-harmonic rounding without hard clipping.
4. **No built-in visual modulation cable yet.** In this starter file, **Shape** and **Output** sit ready at the top of the graph without an **Audio Analyze** node wired between **Field Synth** and **Shape**. Adding one takes two cables if you want the visual square to pulse with the harp plucks.

For another side-by-side look at sample-rate modular DSP in Infinite, see [Reaktor vs Infinite: sample-rate DSP and patch architecture](https://infinitedevices.org/blog/reaktor-vs-infinite-modular-dsp-migration.html).

## How to try the patch

1. [Download Infinite](https://infinitedevices.org/download.html) for macOS, Windows, or Linux. The standalone app is free and open source.
2. Grab the free `.inf` file from the [Karplus Sympathetic Waveguide Harp Synth library page](https://infinitedevices.org/library/karplus-sympathetic-waveguide-harp-synth.html).
3. Open it via **File > Open** in Infinite. Turn `sympathy` down to `0.0` to isolate the detuned two-partial pluck, then raise it past `0.5` to bring in the ringing fifth.
4. To connect it to the visual stage, drop an **Audio Analyze** node next to **Field Synth**, feed it from `synth`, and drag a modulation cable from its level output onto the **Shape** node's `size` knob.
