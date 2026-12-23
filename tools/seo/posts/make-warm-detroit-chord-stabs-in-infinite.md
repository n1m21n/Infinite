---
title: Make warm Detroit chord stabs in Infinite
seo_title: Detroit Chord Stabs Synth Guide | Infinite
description: Download a free six-node chord synth patch and learn how to shape warm Detroit techno chord stabs and audio-reactive visuals with zero code.
date: 2026-12-22
category: creative
tags: [chords, techno, sound-design, beginners, visuals]
keywords: detroit techno chord stabs, free chord synth patch, beginner modular synth chords, warm analog chord stab tutorial, audio reactive chord visuals
image: assets/blog_make-warm-detroit-chord-stabs-in-infinite.png
image_alt: Diagram showing three stacked triad chord voices pulsing through a warm low-pass filter in Infinite
status: published
---

One of the quickest ways to make an electronic track feel deep and soulful is a warm minor chord stab. You hear it all over classic Detroit techno, deep house, and dub records: a single button press triggers a whole chord that opens brightly for a split second, then fades softly into a warm glow.

You do not need to know music theory or write any code to make that sound in [Infinite](https://infinitedevices.org/). We have packaged a free six-node starter patch called **Detroit Techno Soul Chord Synth** that plays a ready-made minor chord progression and drives a pulsing visual straight out of the box.

![Diagram showing three stacked triad chord voices pulsing through a warm low-pass filter in Infinite](https://infinitedevices.org/assets/blog_make-warm-detroit-chord-stabs-in-infinite.png)

## 1. Download and open the free chord synth patch

Download the free [Detroit Techno Soul Chord Synth](https://infinitedevices.org/library/detroit-techno-soul-chord-synth.html) patch from the [Infinite patch library](https://infinitedevices.org/library.html), or grab the [direct .inf file](https://infinitedevices.org/assets/templates/detroit-techno-soul-chord-synth.inf).

Open Infinite and choose **File > Open** to load the `.inf` file. Press the spacebar to start playback. You will hear a steady 16-step chord riff right away, and you will see a purple geometric shape pulsing in time with every hit.

## 2. How the six-node patch fits together

Instead of a huge wall of cables, this patch keeps the audio and visual chains side by side in just six working modules:

1. **Note Sequencer** sends a repeating 16-step rhythm of low and high notes so the synth plays automatically.
2. **Field Synth** turns each single note from the sequencer into a three-note minor chord, shapes the brightness, and adds gentle warmth.
3. **Audio Out** sends the finished sound straight to your headphones or speakers.
4. **Audio Analyze** listens to the loudness of each chord stab and turns it into a smooth moving signal.
5. **Shape** draws a soft purple shape on screen, with its width and height tied directly to the output of **Audio Analyze**.
6. **Output** displays the pulsing visual so you can watch it breathe with your chords.

Because each note triggers a full three-note chord inside **Field Synth**, you can play rich progressions by clicking a single row of notes in **Note Sequencer**. You can browse the other sound and visual modules on the [nodes reference page](https://infinitedevices.org/nodes/).

## 3. Shape the chord with five simple knobs

Select **Field Synth** and look at the five controls along its body. Every change updates the sound in real time while the loop plays:

- **Cutoff** controls how bright or dark the chord sounds. Pull it down for a muffled, underwater house mood, or open it up for crisp, late-night energy.
- **Resonance** emphasises the edge right around the cutoff point. A little adds a woody warmth; more gives the stab a sharper, singing ring.
- **Spread** gently nudges the three notes of the chord slightly apart from each other. Low settings sound tight and focused, while higher settings create a wider, slightly drifting chorus feel.
- **Decay** sets how long each chord lingers after it hits. Keep it short for punchy, rhythmic stabs, or lengthen it until the chords blend together into a smooth pad.
- **Drive** adds gentle analogue-style saturation. Pushing it up thickens the low-mid body and helps the chords stand out in a busy mix.

Try lowering **Cutoff** and lengthening **Decay** together if you want a calmer ambient progression, or keep **Decay** tight and nudge **Drive** up for classic warehouse stabs.

## 4. Make the rhythm your own

Once you have a tone you like, click **Note Sequencer** to reshape the groove. Every step can be switched on or off individually:

- Mute half the steps to turn the constant riff into a sparse, hypnotic off-beat bounce.
- Change the step rate if you want slower, half-time chords that sit behind a drum loop.
- Drag a few active notes up or down by one or two steps to hear how the minor chord shifts across the scale.

If you want extra space around your chords, drop a **Reverb** or **Delay** module between **Field Synth** and **Audio Out**. Keeping the audio analysis wire after your delay lets the visual shape echo along with the repeats as well.

## 5. Pair the chords with a kick drum and visuals

Because Infinite runs sound and visuals on the same canvas, turning this starter patch into a fuller sketch only takes a couple of extra wires. You can follow our guide on [layering and blending videos, images, and text](https://infinitedevices.org/blog/layer-and-blend-videos-images-and-text-in-infinite.html) to place the pulsing **Shape** over a background clip, or pair the chord riff with a gentle tape texture using our [lo-fi hip-hop beat and dusty tape piano guide](https://infinitedevices.org/blog/lofi-hip-hop-beat-and-tape-piano-in-infinite.html).

Note that this patch uses Infinite's built-in desktop audio engine and saves as a lightweight `.inf` text file, so it runs on macOS, Windows, and Linux with no third-party plugins required. Infinite is still a young, open-source project and does not currently offer an AAX plugin version, though you can freely patch any VST3 or AU plugin into your chain alongside it.

## Try the patch now

Download the free [Detroit Techno Soul Chord Synth](https://infinitedevices.org/library/detroit-techno-soul-chord-synth.html) patch, open it in Infinite, and spend two minutes slowly sweeping **Cutoff**, **Spread**, and **Decay**. When you find a groove you want to keep, save a copy of your `.inf` file or export a clip straight from the timeline.
