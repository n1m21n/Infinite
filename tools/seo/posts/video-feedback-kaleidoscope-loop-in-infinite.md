---
title: Make a glowing kaleidoscope feedback loop in Infinite
seo_title: Make a Kaleidoscope Feedback Loop | Infinite
description: Build a glowing, hypnotic video feedback loop in Infinite using Shape, Blend, Transform, Feedback, Kaleidoscope, and Bloom with zero code.
date: 2026-11-29
category: creative
tags: [beginners, visuals, vj, feedback]
keywords: video feedback loop, kaleidoscope visuals, glowing visual loop, Infinite VJ tutorial
image: assets/blog_video-feedback-kaleidoscope-loop-in-infinite.png
image_alt: Node patch diagram showing Shape into Blend, Transform, and Feedback in a loop, followed by Kaleidoscope, Bloom, and Output
status: published
---

A video feedback loop is one of the fastest ways to turn a simple shape into an endless, glowing tunnel of motion. If you have ever pointed a camera at its own monitor and seen a swirling echo of light, that is the exact effect.

In [Infinite](https://infinitedevices.org/), you can build a clean, controllable video feedback loop on the canvas without writing a single line of code. By pairing **Feedback** with **Blend**, **Transform**, **Kaleidoscope**, and **Bloom**, a single geometric shape turns into a shifting mandala that fades smoothly into trails.

![Node patch diagram showing Shape into Blend, Transform, and Feedback in a loop, followed by Kaleidoscope, Bloom, and Output](https://infinitedevices.org/assets/blog_video-feedback-kaleidoscope-loop-in-infinite.png)

## 1. Why Feedback needs a loop

If you drop a **Feedback** node into a straight line between two effects, nothing obvious happens. That catches many beginners out at first. **Feedback** is not an effect on its own: it is a one-frame delay that holds whatever picture came into it on the previous frame.

That single-frame memory is what lets you wire a circular loop on the canvas without the graph getting stuck. Each new frame takes the previous frame, nudges or shrinks it slightly, and layers a fresh copy of your source on top.

## 2. Wire the core feedback loop

Start with a small loop on the left side of your canvas before adding colour or symmetry:

1. Drop a **Shape** node, a **Blend** node, a **Transform** node, a **Feedback** node, and an **Output** node onto the canvas.
2. Connect **Shape** to input **A** on **Blend**.
3. Connect **Feedback** to input **B** on **Blend**.
4. Connect **Blend** to **Transform**.
5. Connect **Transform** back into the input of **Feedback** to close the loop.
6. Connect **Blend** (or **Transform**) to **Output** so you can watch the result live.

On **Shape**, pick something with crisp edges from the **shape** dropdown, such as a ring, star, or hexagon, and give it a bright **fill** or **stroke** colour against a dark background.

## 3. Tune Blend and Transform for smooth trails

Right now the loop may either vanish too quickly or pile up into a solid white block. Two quick adjustments give you clean, fading echoes:

- **Set the Blend mode and opacity.** On **Blend**, switch **mode** to **Screen** or **Lighten**. Lower **opacity** slightly below `1.0` (around `0.85` to `0.94`) so older frames fade away instead of building up forever.
- **Nudge the Transform.** On **Transform**, push **Scale** just past `1.00`, such as `1.02` or `1.04`, to create an outward tunnel zoom, or pull it down to `0.97` so echoes shrink inward. Add a tiny **Rotation** angle, around `1.5` to `4.0` degrees, so every echo twists as it travels.

Even small changes to **Translate X** or **Translate Y** on **Transform** will send the trail drifting off to one side like a comet tail.

## 4. Multiply the pattern with Kaleidoscope

Once the trail is moving smoothly, place a **Kaleidoscope** node between **Blend** and **Output** (outside the feedback loop, or right before **Output**):

1. Disconnect **Blend** from **Output**.
2. Connect **Blend** to **Kaleidoscope**, and **Kaleidoscope** to **Output**.
3. Adjust **Segments** between `6` and `12` to slice the swirling trail into mirrored wedges.
4. Slowly turn **Rotation** and **Zoom** until the centre locks into a crisp mandala.

Because the feedback loop keeps feeding new motion into **Kaleidoscope**, every twist of the source ripples symmetrically across all segments at once.

## 5. Add neon glow with Bloom and slow LFO motion

To give the edges a soft, luminous finish, drop a **Bloom** node right before **Output**:

- **Lower Threshold slightly.** Bringing **Threshold** down near `0.45` lets mid-bright trails catch the glow as well as the brightest core.
- **Raise Intensity and Radius.** Push **Intensity** up around `1.6` and **Radius** around `5.0 px` for a warm halo around every mirrored line.

To keep the loop evolving hands-free during a set, drop an **LFO** node above **Shape** or **Kaleidoscope** and drag a cable from its output onto the modulation dot next to **Rotation**. Set the **LFO** to a slow rate so the symmetry drifts gently on its own. You can also connect an **Audio Analyze** node if you want the glow or zoom to pulse with music, as shown in our guide to [making your first audio-reactive visual](https://infinitedevices.org/blog/make-your-first-audio-reactive-visual.html).

## 6. Shortcut: the Trails node

If you want quick feedback trails without wiring **Blend**, **Transform**, and **Feedback** by hand, Infinite also includes a **Trails** node. It wraps that same loop into one box with **decay**, **zoom**, **rotate**, **drift x**, **drift y**, and **hue shift** sliders, plus a **Clear** button to wipe the frame whenever you want a fresh start.

When you are ready to record your loop as a clip, our walkthrough on [exporting a music video in Infinite](https://infinitedevices.org/blog/export-a-music-video-in-infinite.html) shows how to capture directly from **Output**, and the [VJs guide](https://infinitedevices.org/vjs.html) covers live performance setups.

Ready to patch your own visual loop? [Download Infinite](https://infinitedevices.org/download.html) for macOS, Windows, or Linux, or open a starter visual from the [preset library](https://infinitedevices.org/library.html) to experiment right away.
