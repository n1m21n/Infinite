---
title: Make an audio-reactive CRT synth visual in Infinite
seo_title: Audio-Reactive CRT Synth Visual Guide | Infinite
description: Download a free retro CRT synth patch and build glowing green audio-reactive visuals that pulse with every note in Infinite. No coding or shaders required.
date: 2026-12-26
category: creative
tags: [audio-reactive, visuals, retro, beginners, synth]
keywords: audio-reactive visuals, retro crt synth, free vj patch, beginner visual synth, phosphor glow visual
image: assets/blog_make-audio-reactive-crt-synth-visual-in-infinite.png
image_alt: Glowing retro CRT phosphor beam shape pulsing in time with synth notes inside Infinite
status: published
---

There is something timeless about the soft green glow of an old oscilloscope or cathode ray monitor breathing in time with a warm synth line. It feels alive immediately, and it gives live sets, music clips, and studio loops an instant visual focus without heavy 3D scenes or busy overlays.

You do not need shader code, video editing keyframes, or pricey visual plugins to make that look in [Infinite](https://infinitedevices.org/). We have put together a free seven-node starter patch called **Analog CRT Glow Beam Synth** that pairs a warm retro synth voice with a glowing phosphor-green shape that swells on every note the moment you press play.

![Glowing retro CRT phosphor beam shape pulsing in time with synth notes inside Infinite](https://infinitedevices.org/assets/blog_make-audio-reactive-crt-synth-visual-in-infinite.png)

## 1. Download and open the free CRT synth patch

Download the free [Analog CRT Glow Beam Synth](https://infinitedevices.org/library/analog-crt-phosphor-beam-synth.html) patch from the [Infinite patch library](https://infinitedevices.org/library.html), or grab the [direct .inf file](https://infinitedevices.org/assets/templates/analog-crt-phosphor-beam-synth.inf).

Open Infinite and choose **File > Open** to load the `.inf` file, then press the spacebar to start playback. You will immediately hear a wandering sequence of warm, rounded retro synth notes while a bright phosphor-green shape expands and contracts in the preview window with every hit.

## 2. How the sound drives the picture

This starter patch keeps the whole signal path uncluttered, using six working modules plus a short note explaining the setup:

1. **Random Note Generator** picks new notes automatically on a steady quarter-beat pulse, staying within a comfortable low-to-mid bass and lead range.
2. **Field Synth** plays those notes with a warm analog-style tone, combining a rich bright body with a low sub-octave weight underneath.
3. **Audio Out** sends the finished synth sound straight to your headphones or speakers.
4. **Audio Analyze** listens to a copy of the synth sound and turns its loudness into a live control signal.
5. **Shape** draws a glowing phosphor-green form whose horizontal and vertical size both grow and shrink as **Audio Analyze** moves.
6. **Output** displays the live visual window ready for a second monitor, projector, or screen recording.

If you want to explore the rest of the built-in instruments, effects, and visual modules, browse the full list on the [nodes reference page](https://infinitedevices.org/nodes/).

## 3. Shape the retro sound with five controls

Click **Field Synth** to open the five controls that sculpt both the tone and how strongly the visual breathes. Leave the patch running while you turn one control at a time:

- **cutoff** sets the brightness of the sound. Lower values keep the tone dark and mellow for ambient backgrounds, while higher values open up a crisp retro edge that snaps forward on each note.
- **resonance** sharpens the focus around the brightness point. Raising it gives the synth a classic whistling glow that feels like tightening the beam on an old screen.
- **subLevel** mixes in a deep undertone one octave below the main note. Turn it up for extra warmth on studio monitors or club systems, or dial it back when listening on small laptop speakers.
- **beamWarmth** thickens and softens the character of the tone. Gentle settings sound clean and hollow, while higher settings add a cosy analog haze.
- **decay** controls how long each note rings out after it hits. Short decay makes the green shape snap sharply like a drum pulse, while longer decay turns the movement into a slow, liquid breath.

Because **Audio Analyze** reads the live volume right after **Field Synth**, every change you make to **decay** or **cutoff** changes the visual motion automatically too.

## 4. Turn the wandering melody into your own motif

**Random Note Generator** is a great way to sketch without staring at a blank piano roll. By default it moves quickly every quarter beat between MIDI notes 36 and 64. To steer the mood:

- Slow down **rateBeats** for calm, floating phosphor pulses that sit behind ambient tracks or spoken word.
- Narrow the gap between **rangeLow** and **rangeHigh** when you want a tight hypnotic bass pulse instead of wide melodic leaps.
- Swap **Random Note Generator** for a **Note Sequencer** whenever you want a repeating four-bar hook for a live set or song intro.

You can also connect a MIDI keyboard so every key you press lights up the screen in real time.

## 5. Dress up the CRT glow for a live set

Once the movement feels right, a few simple visual tweaks turn the starter shape into a full stage look:

- Click **Shape** to change **fillColor** from classic oscilloscope green to warm amber, cool cyan, or soft magenta.
- Drop a **Blur** or **Glow** effect between **Shape** and **Output** to give the edges that soft glass-screen halo.
- Add subtle **Feedback** or **Trails** if you want fading phosphor afterimages behind every quick jump in size.
- Use **Output** to open a clean window for OBS or a projector. Our guide on [sending visuals to a projector or OBS in Infinite](https://infinitedevices.org/blog/send-visuals-to-a-projector-or-obs-in-infinite.html) walks through the exact steps, and our [first audio-reactive visual tutorial](https://infinitedevices.org/blog/make-your-first-audio-reactive-visual.html) covers more ways to link sound and picture.

This patch runs entirely on Infinite's built-in engine and saves as a tiny `.inf` text file on macOS, Windows, and Linux with no third-party plugins needed. Infinite is still a young open-source project and does not currently offer an AAX plugin version, though you can host VST3 plugins on all three platforms and Audio Units on macOS alongside your built-in modules.

## Try the patch now

Download the free [Analog CRT Glow Beam Synth](https://infinitedevices.org/library/analog-crt-phosphor-beam-synth.html) patch, open it in Infinite, and spend two minutes balancing **resonance**, **beamWarmth**, and **decay** while watching the phosphor shape respond. When you land on a look and tone you love, save a copy of the `.inf` file and drop it straight into your next jam or live visual rig.
