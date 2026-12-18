---
title: Build a live performance page and trigger scenes in Infinite
seo_title: Live Performance Page & Session Scenes | Infinite
description: Learn how to build a custom Performance page with knobs, faders, and XY pads and trigger live scenes in Session view with no code required.
date: 2026-12-18
category: creative
tags: [live, performance, session, beginners, midi]
keywords: live performance page, session view clip launcher, midi learn knobs xy pad, trigger scenes live set, beginner live performance daw
image: assets/blog_build-a-live-performance-page-and-trigger-scenes-in-infinite.png
image_alt: Diagram showing Session scenes triggering audio and visual nodes alongside a custom Performance page with knobs, faders, and an XY pad in Infinite
status: published
---

Once you have built a patch you love, playing it live is a very different experience from editing it at your desk. Searching across a busy node canvas for one filter cutoff knob or clicking individual clips while a crowd is watching slows everything down.

In [Infinite](https://infinitedevices.org/), you can keep your node graph tidy in the background and build a clean control surface on top of it. By combining **Session** (`Shift + S`) for launching scenes and **Performance** (`Shift + P`) for hands-on controls, you get a stage-ready layout for both sound and visuals without writing a line of code.

![Diagram showing Session scenes triggering audio and visual nodes alongside a custom Performance page with knobs, faders, and an XY pad in Infinite](https://infinitedevices.org/assets/blog_build-a-live-performance-page-and-trigger-scenes-in-infinite.png)

## 1. Start with a patch and a free starter preset

You only need a simple synth and visual chain to try this workflow. If you want a ready-made sound to test right away, download the free [Deep House Rhodes Electric Synth](https://infinitedevices.org/library/deep-house-rhodes-electric-synth.html) patch from the [Infinite patch library](https://infinitedevices.org/library.html), or wire an **Analog** synth through a **Filter** and **Reverb** into **Audio Out**.

For visuals, connect a **Shape** or **Shader** node into a **Switcher** and then into **Output**. Keeping both audio and visuals inside one patch means a single scene change or slider move can shift your music and your screen together.

## 2. Organise song sections in Session view

Press `Shift + S` to open **Session**. Think of Session as a grid of musical and visual moments arranged into rows called scenes:

1. **Build your rows.** Put your intro chords and subtle background visual in Scene 1, your main groove in Scene 2, and a stripped-back breakdown in Scene 3.
2. **Choose a launch mode.** Set each clip's launch behaviour to **Trigger** when you want one tap to start a loop and keep it running, or **Gate** when you want a clip or visual hit to play only while you hold the pad down.
3. **Automate transitions with follow actions.** If you want hands-free progression between sections, enable **Then Play Next Scene** so Infinite moves smoothly from one row to the next on the beat.

## 3. Lay out a custom Performance page

Press `Shift + P` to open **Performance**. Switch into **Edit** mode so you can design a control panel tailored to your set:

- **Add knobs and faders** for parameters you reach for constantly, such as filter cutoff, reverb mix, delay feedback, or visual opacity.
- **Drop an XY pad** to sweep two parameters at once with one finger or mouse drag, such as pairing filter resonance on the vertical axis with brightness or distortion on the horizontal axis.
- **Place step gates** for quick rhythmic mutes, snare fills, or strobe-style visual flashes.

Every control on the canvas with a parameter dot beside it can be mapped here, including synth knobs, shader controls, and hosted VST3 or AU plugin parameters. You can browse all available modules on the [nodes reference page](https://infinitedevices.org/nodes/).

## 4. Connect hardware with MIDI learn and response curves

If you have a MIDI controller, right-click any knob, fader, or pad in **Performance** Edit mode and choose **MIDI learn**, then twist a dial or press a pad on your hardware.

You can also adjust the **response curve** on each control so a small turn gives you fine control around your favourite sweet spot instead of jumping too fast. Once your layout feels natural, switch from **Edit** mode to **Perform** mode so you cannot accidentally drag or delete a control mid-set.

## 5. Record your live set straight to the Timeline

When you are ready to capture a take, hit record and play through your Session scenes and Performance controls. Infinite records your live clip launches and knob movements directly into the **Timeline** (`Shift + T`), where you can tighten any transitions or export a finished audio or video file later.

## Next step

Download the free [Deep House Rhodes Electric Synth](https://infinitedevices.org/library/deep-house-rhodes-electric-synth.html) patch or open the **Showcase** template in Infinite, press `Shift + P` to inspect how its Performance page is wired, and build a four-control stage layout for your next set.
