---
title: Animate 3D shapes to music in Infinite
seo_title: Animate 3D Shapes to Music in Infinite | Infinite
description: Learn how to animate 3D shapes to live music in Infinite using Geometry, Audio Displacement, Light, Render 3D, and Bloom with zero coding.
date: 2026-12-08
category: creative
tags: [beginners, 3d visuals, audio reactive, vj, visualiser]
keywords: animate 3d shapes to music, audio reactive 3d visuals, music visualiser 3d, audio displacement node, beginner vj tutorial
image: assets/blog_animate-3d-shapes-to-music-in-infinite.png
image_alt: Node patch diagram showing Geometry and Analog wired into Audio Displacement, Light, Render 3D, Bloom, and Output for music-reactive 3D visuals
status: published
---

Making a flat 2D shape bounce to a kick drum is a great starting point, yet 3D geometry brings an extra sense of depth, light, and physical weight to a music visualiser or live VJ set. When ripples travel across a sphere or standing waves sculpt a metallic plane in real time, the picture feels like a physical instrument responding to the room.

In [Infinite](https://infinitedevices.org/), you do not need to write shaders or learn a 3D modelling suite to build music-reactive 3D visuals. Because sound and 3D graphics live on the same canvas, you can wire any synth, drum machine, song file, or microphone straight into the **Audio Displacement** node and watch a 3D shape move in real time.

![Node patch diagram showing Geometry and Analog wired into Audio Displacement, Light, Render 3D, Bloom, and Output for music-reactive 3D visuals](https://infinitedevices.org/assets/blog_animate-3d-shapes-to-music-in-infinite.png)

## 1. Build a simple 3D scene

Start with a blank canvas and drop four 3D nodes from left to right: **Geometry**, **Audio Displacement**, **Render 3D**, and **Output**. Add one **Light** node just below **Audio Displacement** so your shape has clear highlights and shadows.

1. Wire **Geometry** into the **geo** input of **Audio Displacement**.
2. Wire **Audio Displacement** into the **geo** input of **Render 3D**.
3. Wire **Light** into the **light** input of **Render 3D**.
4. Wire **Render 3D** into **Output**.

Inside **Geometry**, open the shape dropdown and choose **Sphere**, **Torus**, or **Plane**. Turn the **detail** slider up to around 48 or 64 so the surface has plenty of points to bend smoothly. Without enough surface detail, a shape only shifts at its corners rather than forming fluid waves.

## 2. Wire your music into Audio Displacement

Now bring in a sound source. You can use anything that makes audio in Infinite:

- Drop an **Audio File** node if you want to react to a finished track or stem.
- Drop an **Analog** synth or **Sampler** if you are building a beat and bassline inside the same patch.
- Drop an **Audio In** node if you want to react to a DJ mixer, guitar, or room microphone.

Wire your sound source into **Audio Out** so you can hear it, then drag a second cable from the same audio output into the **audio** input on **Audio Displacement**. As soon as you press play, the 3D mesh starts moving with the sound.

## 3. Pick a movement style

**Audio Displacement** has five built-in modes in its **mode** dropdown, and each one gives a distinct visual feel without touching a single line of code:

- **Normal Waveform** pushes the surface outward and inward along its shape, following the live audio wave like a speaker cone. It works well on **Sphere**, **Torus**, and **Torus Knot**.
- **Spectral FFT Bands** spreads low, mid, and high frequencies across the shape, turning a **Plane** or **Torus** into a 3D frequency landscape.
- **Acoustic Ripples** sends concentric rings outward from the centre whenever a drum hit or synth stab lands.
- **Cymatics (Chladni)** forms symmetrical standing-wave patterns across the surface, similar to salt grains vibrating on a metal plate. Adjust **mode m** and **mode n** to switch between geometric star and flower patterns.
- **Directional Axis** pushes vertices along one chosen direction (X, Y, or Z), which is handy for pulsing floor grids or vertical columns.

## 4. Tune the feel with strength, attack, and decay

Default settings are a good starting point, yet matching the movement to your music's tempo makes the biggest difference:

1. **Strength** controls how far the surface moves. Keep it subtle (around 0.3 to 0.6) for clean pulses, or push it higher for dramatic spikes.
2. **Frequency** and **speed** set how tight the waves are and how fast ripples travel across the shape.
3. **Attack** and **decay** shape how quickly the geometry snaps to a transient and how smoothly it settles back down. A short attack (5 to 15 ms) and medium decay (120 to 250 ms) keep kick drums punchy without looking jittery.
4. Raise **subdivide** by 1 or 2 if you want extra smoothness on curves, keeping an eye on frame rate if your laptop GPU is busy.

## 5. Style the surface and add glow

You do not even need a separate **Material** node to style your reactive shape. Untick **inherit material** inside **Audio Displacement** to reveal its built-in surface controls. Pick a **colour**, raise **metallic** and lower **roughness** for a liquid chrome look, or add a touch of **emission** so the ridges glow on their own.

For an extra layer of polish, insert a **Bloom** node between **Render 3D** and **Output**. Raise **intensity** slightly so bright specular highlights and emissive ridges bloom softly against the dark background. You can also drop an **LFO** or **Audio Analyze** node on the canvas and modulate the **Light** position or **Audio Displacement** **colour** so the scene evolves slowly across a whole song.

## 6. Save, perform, or export a video

Once your patch looks right, save it as a `.inf` file so you can reopen it for future sets, or switch to fullscreen on a projector or second monitor for a live show. Note that Infinite is still a young project, and if you render a patch in headless mode from the command line, live hardware **Audio In** devices are refused, so use an **Audio File** or internal synth when exporting offline.

When you are ready to share your visualiser online, follow our guide to [exporting a music video in Infinite](https://infinitedevices.org/blog/export-a-music-video-in-infinite.html) to capture both sound and picture in one pass.

## Where to go next

- [Download Infinite](https://infinitedevices.org/download.html) for macOS, Windows, or Linux to try this patch yourself.
- Explore ready-made 3D and audio-reactive patches in the [Infinite Library](https://infinitedevices.org/library.html).
- Start from 2D shapes first with [Make your first audio-reactive visual in Infinite](https://infinitedevices.org/blog/make-your-first-audio-reactive-visual.html).
