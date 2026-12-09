---
title: Free Audio-Reactive Visuals Templates (Download Pack)
seo_title: Free Audio-Reactive Visuals Templates (Starter Pack)
description: Download free audio-reactive visuals templates (.field shader pack) for Infinite. Includes CRT, kaleido, dither, and fluid visuals ready for 8-band FFT input.
date: 2026-12-09
category: creative
tags: [templates, audio reactive, shaders, vj]
image: assets/blog_audio-reactive-glsl-shaders.png
image_alt: Free audio-reactive GLSL shader templates running in Infinite
keywords: free audio-reactive visuals templates, audio reactive shader pack, infinite templates, free vj templates
status: published
---

Starting an audio-reactive visual from a blank canvas takes time. If you want working shaders you can drop straight onto a music track, live DJ set, or synth patch, you can download our starter pack below or browse individual patches in the [Infinite Library](https://infinitedevices.org/library.html).

Every template in this pack runs natively in [Infinite](https://infinitedevices.org/download.html) (free, open source on Windows, macOS, and Linux) using the **Field Pixel** GPU node and **Audio Analyze** FFT modulation.

## Download the free starter pack

- **[Download Infinite Audio-Reactive Starter Pack (.zip)](https://infinitedevices.org/assets/templates/infinite-audio-reactive-starter-pack.zip)**: 9 curated `.field` shader templates plus setup instructions.

## What is inside the template pack

| Template | Visual style | Best audio source to wire |
|---|---|---|
| `accretion-disk.field` | Gravitational orbital ring & plasma glow | Sub bass + kick onset |
| `acid-graphics-iridescent-liquid-twirl.field` | Iridescent fluid warp & chroma shear | Midrange synth / 303 resonance |
| `acid-graphics-kaleido-chroma-warp.field` | Symmetric kaleidoscope & RGB split | Drum bus + high-hat transients |
| `analog-crt-phosphor-bloom.field` | CRT scanlines & phosphor bloom | Pads, ambient, lo-fi |
| `analog-crt-vhs-glitch.field` | Tape tracking jitter & sync tears | Snare / glitch percussion |
| `aurora-borealis.field` | Layered atmospheric curtains | Slow harmonic swells / LFOs |
| `bayer-ditherpunk-wave.field` | Ordered Bayer dithering wavefield | Chiptune, techno, pulse bass |
| `bessel-drumhead-interference.field` | Standing-wave Chladni / drumhead modes | Acoustic drums / physical modelling |
| `cholesteric-liquid-crystal.field` | Chiral lamellar bands & birefringence | Granular textures & drones |

## How to wire a template to your music in 60 seconds

1. [Download and open Infinite](https://infinitedevices.org/download.html) for Windows, macOS, or Linux.
2. Add an **Audio Input** (mic/interface), **Audio File**, or an internal synth/VST3 node.
3. Connect its audio output to **Audio Analyze** (gives 8-band FFT + onset detection).
4. Add a **Field Pixel** node, load any `.field` file from the `.zip` pack, and patch the low/mid/high or onset outputs into the shader parameters.
5. Connect the visual output to **Monitor**, export a video via our [music video export guide](https://infinitedevices.org/blog/export-a-music-video-in-infinite.html), or send live frames to [OBS or a projector via Syphon, Spout, or NDI](https://infinitedevices.org/blog/send-visuals-to-a-projector-or-obs-in-infinite.html).

## Want more templates

- Browse all [1,100+ free patches and shaders](https://infinitedevices.org/library.html) with live browser previews.
- Learn how to write or modify your own shaders in the [audio-reactive GLSL shaders guide](https://infinitedevices.org/blog/audio-reactive-glsl-shaders.html).
- Generate custom `.field` shaders from natural language with [Field Coder and MCP](https://infinitedevices.org/chat.html).
