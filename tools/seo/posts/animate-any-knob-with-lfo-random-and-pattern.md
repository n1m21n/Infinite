---
title: Animate any knob with LFO, Random, and Pattern in Infinite
seo_title: Animate Knobs with LFO & Modulators | Infinite
description: Learn how to automate synth filters, effects, and visuals in Infinite using LFO, Random, Pattern, and Smoothing nodes without writing any code.
date: 2026-12-16
category: creative
tags: [beginners, modulation, lfo, sound design, visuals]
keywords: lfo modulation, animate knobs infinite, how to use lfo synth, random modulator visuals, beginner modular modulation
image: assets/blog_animate-any-knob-with-lfo-random-and-pattern.png
image_alt: Node patch diagram showing LFO, Random, and Pattern modulators wired to Analog filter cutoff, Delay feedback, and Shape size with Smoothing in Infinite
status: published
---

Static sounds and still pictures get tiring quickly. When you play a synth chord or look at a glowing shape on screen, the life comes from movement: a filter opening slowly over four bars, a delay tail drifting out of focus, or a circle breathing in time with the beat. Instead of twisting knobs by hand, you can wire **LFO**, **Random**, **Pattern**, and **Smoothing** nodes to move any control automatically.

In [Infinite](https://infinitedevices.org/), **LFO modulation** works the same way for music and visuals. Every modulatable slider or knob has a small dot next to it. Dragging a cable from a modulator's output pin onto that dot creates a live connection, and the control immediately starts moving on its own.

![Node patch diagram showing LFO, Random, and Pattern modulators wired to Analog filter cutoff, Delay feedback, and Shape size with Smoothing in Infinite](https://infinitedevices.org/assets/blog_animate-any-knob-with-lfo-random-and-pattern.png)

## 1. Connect your first LFO to a synth filter

An **LFO** (low frequency oscillator) is a repeating wave that turns a knob up and down in a steady rhythm. It is the quickest way to turn a plain synth bass or pad into something expressive.

1. **Build a simple synth chain.** Add a **Piano Roll** or **Random Note Generator**, wire it into an **Analog** synth, and connect **Analog** to **Audio Out**.
2. **Drop an LFO onto the canvas.** Open the **Modulators** menu and add an **LFO** node next to **Analog**.
3. **Wire the LFO to the filter cutoff.** Drag a cable from the **LFO** output pin onto the small modulation dot beside the **cutoff** knob on **Analog**. The dot lights up orange to show it is being driven.
4. **Pick a shape and musical speed.** On the **LFO**, choose a smooth **shape** such as sine or triangle, set **rate in** to **synced**, and pick a **division** like **1 bar** or **2 bars** so the sweep stays locked to your project tempo.
5. **Set the sweep range.** Use the **low** and **high** sliders on the **LFO** to limit how far the filter opens and closes. Keeping **low** around 0.2 and **high** around 0.7 gives a warm, musical swell instead of an extreme jump.

If you are playing chords, try ticking **per voice** on the **LFO**. With **per voice** enabled, each new note starts its own independent sweep from the beginning instead of all notes moving together.

## 2. Add organic drift with Random and Smoothing

Repeating waves are great for steady grooves, but sometimes you want a sound or visual to wander unpredictably without sounding mechanical. That is where **Random** and **Smoothing** come in.

- **Use Random for evolving textures.** Add a **Random** node from **Modulators** and wire it to a subtle control such as **Delay** feedback, **Reverb** damping, or the **pan** knob on a **Mixer** channel.
- **Tame sudden jumps with smooth.** By default, a stepped random signal hops from one value to the next at every beat or division. Raise the **smooth** slider on **Random** to glide gently between values, or insert a **Smoothing** node on the cable for extra-slow, liquid motion.
- **Lock in a variation you like.** Every **Random** node has a **seed** slider. If you hear a movement pattern that feels right, leaving **seed** unchanged guarantees the same sequence plays back every time you open your patch.

This pairing works just as well for pictures. Wiring a smoothed **Random** node to the hue or position of a **Shape** or **Noise** source creates slow, ambient colour shifts that never repeat identically.

## 3. Build rhythmic steps with Pattern

When you want a rhythmically tight, repeatable sequence rather than a smooth wave, use **Pattern**. It gives you a row of bars you can draw with your mouse, much like a mini step sequencer for knobs.

1. **Add a Pattern node.** Place **Pattern** beside a **Drum Sequencer**, **Analog** synth, or visual effect like **Kaleidoscope** or **Bloom**.
2. **Draw your steps.** Click and drag across the step grid to set different heights for each step. Adjust **length** (for example, 8 or 16 steps) and **beats / step** to fit your groove.
3. **Wire it to a bold parameter.** Connect **Pattern** to **Analog** filter resonance, **Bloom** intensity, or **Tiles** count.
4. **Choose stepped or gliding motion.** Leave **glide between steps** turned off for crisp, rhythmic jumps on every beat, or turn it on to blend one step smoothly into the next.

## 4. Drive visuals and music from the same modulators

Because audio and video live on the same canvas in Infinite, a single modulator can animate both at once. Try wiring one **LFO** to your synth's **cutoff** and also dragging a second cable from that exact same **LFO** output pin to the **Size** or **Intensity** dot on a **Shape** or **Bloom** node. Every time the bass opens up, the visual brightens in lockstep.

You can also mix automatic modulation with live sound using **Audio Analyze**. If you want your visuals to bounce to a kick drum while drifting slowly on their own, use an **LFO** for colour rotation and **Audio Analyze** (`low` or `onset`) for size.

## 5. Fine-tune everything in the Modulation Matrix

Once you have three or four cables moving different knobs, press **Shift+M** to open the docked **Modulation Matrix**. Every active modulation cable appears as a clean row showing its source, destination, **depth** (how strongly it moves the knob), and curve. From here you can dial back a wild sweep, invert a movement by using a negative depth, or mute a connection without deleting the cable.

## Next steps for your patches

- Combine modulators with live sound in [make your first audio-reactive visual](https://infinitedevices.org/blog/make-your-first-audio-reactive-visual.html).
- Build a synth foundation to modulate in [patch a lush synth pad with Analog and Reverb](https://infinitedevices.org/blog/patch-a-lush-synth-pad-with-analog-and-reverb.html).
- Explore how modulation fits into a full mix in [mix your track with Mixer, EQ, and Dynamics](https://infinitedevices.org/blog/mix-your-track-with-mixer-eq-and-dynamics.html).

Ready to bring your synths and visuals to life? [Download Infinite](https://infinitedevices.org/download.html) for macOS, Windows, or Linux, or explore ready-made modulation patches in the [preset library](https://infinitedevices.org/library.html).
