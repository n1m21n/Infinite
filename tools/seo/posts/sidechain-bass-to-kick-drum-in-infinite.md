---
title: How to sidechain bass to a kick drum in Infinite
seo_title: Sidechain Bass to a Kick Drum | Infinite
description: Learn how to sidechain a synth bass or pad to your kick drum in Infinite using Drum Sequencer, Analog, Dynamics, and Mixer with zero code.
date: 2026-11-30
category: creative
tags: [beginners, sidechain, mixing, sound design, electronic music]
keywords: sidechain bass to kick drum, sidechain compression tutorial, ducking bass in modular synth, Infinite audio routing
image: assets/blog_sidechain-bass-to-kick-drum-in-infinite.png
image_alt: Node patch diagram showing Drum Sequencer and Analog wired into Dynamics sidechain compression and Mixer to Audio Out
status: published
---

When you layer a heavy kick drum with a sustained synth bass, both sounds fight for the same low-end space. Instead of hearing a punchy kick and a clear bassline, your mix turns muddy or clips the master output. Learning how to **sidechain bass to kick drum** is the classic fix: every time the kick hits, the bass briefly ducks out of the way and then swells right back up.

In [Infinite](https://infinitedevices.org/), you can patch a clean sidechain setup directly on the canvas in under two minutes with zero code. Using **Drum Sequencer**, **Analog**, **Dynamics**, and **Mixer**, you can see and hear the bass breathe around your kick in real time.

![Node patch diagram showing Drum Sequencer and Analog wired into Dynamics sidechain compression and Mixer to Audio Out](https://infinitedevices.org/assets/blog_sidechain-bass-to-kick-drum-in-infinite.png)

## 1. Why your kick and bass clash

Low-frequency notes carry a lot of energy and take up most of the headroom in a mix. When a sustained bass note plays at the exact same moment as a kick drum, their low waves stack together and mask the transient click of the kick.

Sidechain compression solves this automatically. Instead of lowering the bass volume for the whole track, a compressor listens to the kick drum on a separate input and turns the bass down only for the split second the kick is playing. As soon as the kick fades, the bass returns to full volume, creating that familiar rhythmic bounce heard in house, techno, and hip hop.

## 2. Build a simple kick and bass patch

Before wiring the sidechain, set up a basic rhythm and bassline on your canvas. If you are brand new to patching drums and synths, our beginner guide to [making your first beat and synth bassline](https://infinitedevices.org/blog/make-your-first-beat-and-synth-bassline.html) walks through the basics step by step.

1. Drop a **Drum Sequencer** node onto the canvas and program a steady four-on-the-floor kick pattern (steps 1, 5, 9, and 13).
2. Drop a **Note Sequencer**, an **Analog** synth, a **Dynamics** node, a **Mixer**, and an **Audio Out** node.
3. Connect **Note Sequencer** to **Analog** so your synth plays a sustained or rolling bassline.
4. On **Analog**, turn up **sub** and **vol 1**, then lower **freq** on the filter for a warm low-end tone.
5. Connect the audio output of **Drum Sequencer** to input 1 on **Mixer**.
6. Connect **Analog** to the first (main) audio input on **Dynamics**, and connect **Dynamics** to input 2 on **Mixer**.
7. Connect **Mixer** to **Audio Out**.

At this point you will hear both the kick and the bass playing together, with the bass sitting flat behind the kick.

## 3. Wire the sidechain into Dynamics

Now give **Dynamics** a copy of the kick signal so it knows when to duck the bass:

1. Drag a second cable from the audio output of **Drum Sequencer** to the second (sidechain) audio input pin on **Dynamics**.
2. On the **Dynamics** node body, tick the **sidechain** checkbox at the bottom row.

That single toggle switches the detector inside **Dynamics** from listening to the bass itself to listening to the kick drum arriving on its second input. Because **Drum Sequencer** is still wired straight into **Mixer**, you still hear the kick cleanly at full punch.

## 4. Dial in the pump with threshold, attack, and release

Look at the gain-reduction curve on **Dynamics** while your pattern plays. By default, **threshold** starts at `0.0 dB` so inserting the node does not change your volume unexpectedly. To make the ducking audible:

- **Pull threshold down.** Drag **threshold** down between `-24 dB` and `-32 dB` until you see the meter dip every time the kick lands.
- **Set ratio for depth.** A **ratio** around `4.0:1` gives a gentle, transparent pocket for the kick. Pushing it toward `8.0:1` or higher creates a dramatic pumping groove.
- **Keep attack fast.** Set **attack** to a low value (around `1 ms` to `5 ms`) so the bass ducks immediately when the kick starts.
- **Shape the groove with release.** Adjust **release** between `80 ms` and `180 ms` so the bass swells back up in time with your tempo. Shorter release feels tight and snappy; longer release creates a wider breathing wave.

You can also switch the **style** dropdown between **clean**, **bus**, **opto**, and **FET** to change the knee and character, or tick **warm** for subtle analog saturation on the bass. Leave **makeup** near `0.0 dB` when sidechaining so you do not boost the bass back up into the kick.

## 5. Beyond bass: pads, reverb tails, and live visuals

Once you know how **Dynamics** handles external sidechaining, you can use the exact same trick across your whole patch:

- **Duck lush synth pads.** Run an **Analog** or **Wavetable** pad through **Dynamics** triggered by your kick to keep chords wide without swallowing the drums.
- **Clean up long reverb tails.** Place **Dynamics** right after **Reverb** or **Convolution Reverb** and sidechain it to your snare or vocal so the space blooms in the gaps between hits.
- **Keep basslines tidy.** If you send a whole drum loop into the sidechain input instead of an isolated kick, tick **sc hpf** on **Dynamics** to focus the detector, or use a dedicated kick lane.

If you want to explore more routing ideas for live sets and studio tracks, visit the [musicians page](https://infinitedevices.org/musicians.html) or check our guide on [stretching a sample into an ambient pad](https://infinitedevices.org/blog/stretch-a-sample-into-an-ambient-pad.html).

Ready to hear your low end lock together? [Download Infinite](https://infinitedevices.org/download.html) for macOS, Windows, or Linux, or open a starter beat from the [preset library](https://infinitedevices.org/library.html) and wire **Dynamics** into your bassline.
