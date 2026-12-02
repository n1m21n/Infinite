---
title: Patch a lush synth pad with Analog and Reverb in Infinite
seo_title: Patch a Lush Synth Pad with Reverb | Infinite
description: Learn how to patch a warm, evolving synth pad in Infinite using Analog, Chorus, Delay, Reverb, and a slow LFO with zero code.
date: 2026-12-03
category: creative
tags: [beginners, synth pad, analog, reverb, sound design]
keywords: lush synth pad, patch a synth and reverb, analog pad tutorial, infinite reverb chorus, ambient synth patch
image: assets/blog_patch-a-lush-synth-pad-with-analog-and-reverb.png
image_alt: Node patch diagram showing MIDI Notes wired into Analog, Chorus, Delay, Reverb, and Audio Out with a slow LFO modulating the Analog filter cutoff
status: published
---

A lush synth pad fills the background of a track with sustained, breathing chords. Unlike a sharp lead or a punchy bassline, a pad sits softly behind drums and vocals, swelling in slowly and hanging in the air long after you lift your fingers from the keys. You do not need a wall of hardware or any coding skills to build one.

In [Infinite](https://infinitedevices.org/), you can patch a lush synth pad from scratch in a couple of minutes by wiring **Analog** through **Chorus**, **Delay**, and **Reverb**, then adding a slow **LFO** so the tone shifts gently over time.

![Node patch diagram showing MIDI Notes wired into Analog, Chorus, Delay, Reverb, and Audio Out with a slow LFO modulating the Analog filter cutoff](https://infinitedevices.org/assets/blog_patch-a-lush-synth-pad-with-analog-and-reverb.png)

## 1. Wire the core synth-to-reverb chain

Open a new canvas and drop five audio and note nodes from left to right: **MIDI Notes**, **Analog**, **Chorus**, **Reverb**, and **Audio Out**.

Connect them in a single chain:

1. Wire the note output of **MIDI Notes** into the **notes** input on **Analog**. If you do not have a hardware keyboard connected, drop **Chorder** or **Keyboard** instead so you can trigger full chords right away.
2. Wire the audio output of **Analog** into **Chorus**.
3. Wire **Chorus** into **Reverb**, then wire **Reverb** into **Audio Out**.

Play a slow minor or major seventh chord. Right now it will sound like a bright, raw synthesizer with a short reverb tail. The next steps turn that raw tone into a wide, floating pad.

## 2. Detune and soften Analog for a wide pad

Inside **Analog**, two simple changes transform a dry buzz into a warm bed of sound:

- **Stack and spread the oscillators.** Leave oscillator 1 on a sawtooth wave, set oscillator 2 to a sawtooth or triangle wave one octave up (or down for weight), and turn **voices** up to `4` or `6`. Raise **detune** slightly and bring up **spread** so the stacked voices fan out across the stereo field.
- **Tame the brightness with the filter.** Set the **filter** dropdown to a lowpass mode and sweep the **filter** cutoff knob down until the harsh top end disappears, around `900 Hz` to `1.8 kHz`. Keep **reso** low (`0.15` to `0.25`) for a smooth, open character, and nudge **drive** slightly if you want gentle warmth.
- **Shape a slow swell with the amp envelope.** Drag the **attack** handle on the **amp envelope** panel to the right so notes fade in smoothly instead of clicking on impact. Raise **sustain** near the top so chords hold steady while you press the keys, and pull **release** out to a second or two so notes overlap gracefully as you change chords.

## 3. Thicken and wash out the tone with Chorus, Delay, and Reverb

Pads come alive when their edges blur into space. Each effect in the chain adds a different layer of depth:

- **Chorus** adds shimmer and width. Enable **analog** for a softer vintage colour, keep **rate** slow so the pitch wobble stays subtle, and set **mix** around `0.35` to `0.45`.
- **Delay** (optional, placed between **Chorus** and **Reverb**) fills the quiet moments between chord changes. Turn on **sync**, pick `1/4` or dotted `1/8` from **rate**, turn on **bounce** for left-right echoes, and switch on **tape** with a touch of **wow** and **diffusion** so the repeats melt into the background. Keep **mix** modest around `0.20`.
- **Reverb** builds the room around your synth. Turn **size** up to `0.75` or higher, set **decay** between `3.0 s` and `6.0 s`, and raise **damping** to `0.55` so the high frequencies of the reverb tail roll off naturally like a real hall. Add `20 ms` to `40 ms` of **predelay** to keep your chord attacks clear, widen **width**, and set **mix** around `0.40` to `0.55`.

## 4. Keep the pad breathing with a slow LFO

Even with rich reverb, a static filter can feel flat after eight bars. Drop an **LFO** node above **Analog**, set its rate to a slow multi-bar cycle, and drag a cable from its output to the modulation dot next to the **filter** cutoff knob on **Analog**.

Keep the modulation depth small so the filter opens and closes like slow breathing rather than a rhythmic wobble. You can also patch a second cable from the same **LFO** (or a second slower one) to **spread** or **detune** on **Analog** for subtle movement across the stereo image.

## 5. Build on your pad

Once your pad is humming, you have a ready-made foundation for a full track or live set:

- Pair it with a pulsing pattern by following our guide to [turning chords into an arpeggio in Infinite](https://infinitedevices.org/blog/turn-chords-into-an-arpeggio-in-infinite.html).
- Layer it with an organic texture by reading how to [stretch a sample into an ambient pad](https://infinitedevices.org/blog/stretch-a-sample-into-an-ambient-pad.html).
- Explore more synthesis and effects workflows on the [musicians page](https://infinitedevices.org/musicians.html).

Ready to patch your own? [Download Infinite](https://infinitedevices.org/download.html) for macOS, Windows, or Linux, or open [Analog Supershape Pad](https://infinitedevices.org/library/analog-supershape-pad-synth.html) and [Ambient Piano Cloud Reverb](https://infinitedevices.org/library/ambient-piano-cloud-reverb-diffusion-fx.html) in the [preset library](https://infinitedevices.org/library.html) to hear finished pad and reverb chains right away.
