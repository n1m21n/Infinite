---
title: Make dreamy vaporwave Rhodes pads in Infinite
seo_title: Dreamy Vaporwave Rhodes Pads Guide | Infinite
description: Download a free five-node electric piano pad patch and learn how to shape soft vaporwave Rhodes chords with warm tape wobble and zero code.
date: 2026-12-23
category: creative
tags: [vaporwave, pads, sound-design, beginners, ambient]
keywords: vaporwave rhodes pad, free electric piano patch, mallsoft synth tutorial, beginner modular pad sound, tape wobble keys
image: assets/blog_make-dreamy-vaporwave-rhodes-pads-in-infinite.png
image_alt: Soft layered electric piano waves drifting slowly through warm tape wobble in Infinite
status: published
---

Slow, hazy electric piano pads are the heart of vaporwave, mallsoft, and late-night ambient tracks. The sound feels familiar yet slightly far away, like hearing a warm cassette recording drift down an empty corridor after closing time.

You do not need expensive vintage hardware, giant sample libraries, or any code to build that feeling in [Infinite](https://infinitedevices.org/). We have put together a free five-node starter patch called **Vaporwave Mallsoft Rhodes Pad Synth** that starts playing soft, glowing keys the moment you press play.

![Soft layered electric piano waves drifting slowly through warm tape wobble in Infinite](https://infinitedevices.org/assets/blog_make-dreamy-vaporwave-rhodes-pads-in-infinite.png)

## 1. Download and open the free Rhodes pad patch

Download the free [Vaporwave Mallsoft Rhodes Pad Synth](https://infinitedevices.org/library/vaporwave-mallsoft-rhodes-pad-synth.html) patch from the [Infinite patch library](https://infinitedevices.org/library.html), or grab the [direct .inf file](https://infinitedevices.org/assets/templates/vaporwave-mallsoft-rhodes-pad-synth.inf).

Open Infinite and choose **File > Open** to load the `.inf` file. Press the spacebar to start playback. Right away you will hear a slow 16-step pattern of mellow electric piano notes drifting gently in and out of focus, paired with a calm plum visual on screen.

## 2. How the five-node patch is wired

This starter patch keeps everything clean and readable with just five working modules and a short note explaining the setup:

1. **Note Sequencer** steps through a relaxed 16-note melody at half-beat spacing so the pad plays continuously while you tweak it.
2. **Field Synth** creates the electric piano tone, softens its edges, and adds the slow drifting pitch movement of old tape.
3. **Audio Out** sends the finished sound to your headphones or speakers.
4. **Shape** draws a soft plum shape that sits quietly behind your sound.
5. **Output** displays the visual window.

You can see every other sound, effect, and visual module available in the app on the [nodes reference page](https://infinitedevices.org/nodes/).

## 3. Shape the mood with five simple knobs

Click **Field Synth** to see the five controls that shape the character of the pad. Leave the pattern playing while you turn each one slowly:

- **tine** controls the gentle glassy chime at the start of each note. Keep it low for a round, sleepy background bed, or lift it slightly when you want the unmistakable sparkle of an electric piano.
- **detune** nudges two copies of the note slightly apart. At zero the sound is crisp and centred; nudging it up gives you that wide, hazy chorus that fills a room without needing a separate effect.
- **warmth** rolls off the top end of the sound. Pull it down to tuck the pad behind drums or vocals, or open it up when the keys are carrying the whole track on their own.
- **wow** adds slow, uneven tape drift to the pitch. A subtle amount feels nostalgic and relaxed; turning it higher gives the notes a seasick, melted-cassette sway.
- **decay** sets how long each note lingers after it plays. Short settings give you soft plucked keys, while longer settings let the notes overlap into a continuous drifting cloud.

For a classic late-night mallsoft texture, try turning **warmth** down, nudging **wow** up a notch, and stretching **decay** until the notes blend smoothly into each other.

## 4. Slow the sequence and change the notes

Click **Note Sequencer** when you want to write your own progression. Because the pad rings out gently, you do not need many notes to fill a bar:

- Switch off half of the active steps to leave more breathing room between chords.
- Drag a few note numbers up or down by one or two steps to explore calmer, sadder, or brighter moods.
- Slow the step rate further if you want each note to hang in the air like an ambient drone.

You can also replace **Note Sequencer** with a MIDI keyboard or piano roll clip if you prefer playing chords by hand.

## 5. Add space and audio-reactive movement

Once the tone feels right, two quick additions turn this simple starter into a finished atmosphere.

First, drop a **Reverb** or **Delay** module between **Field Synth** and **Audio Out** to push the keys further back into the room. If you want to hear how dusty textures sit next to soft keys, read our guide on building a [lo-fi hip-hop beat and tape piano in Infinite](https://infinitedevices.org/blog/lofi-hip-hop-beat-and-tape-piano-in-infinite.html).

Second, add an **Audio Analyze** module, wire **Field Synth** into it, and connect its output to the size controls on **Shape**. Your calm plum shape will then swell and settle gently in time with every drifting note. For more ideas on tying sound to movement, see our beginner guide on [animating any knob with LFO, Random, and Pattern](https://infinitedevices.org/blog/animate-any-knob-with-lfo-random-and-pattern.html).

This patch runs entirely on Infinite's built-in desktop audio engine and saves as a small `.inf` text file across macOS, Windows, and Linux with no third-party plugins needed. Infinite is still a young, open-source project and does not currently offer an AAX plugin version, though you can load VST3 and AU plugins directly alongside it.

## Try the patch now

Download the free [Vaporwave Mallsoft Rhodes Pad Synth](https://infinitedevices.org/library/vaporwave-mallsoft-rhodes-pad-synth.html) patch, open it in Infinite, and spend two minutes slowly adjusting **tine**, **warmth**, and **wow**. When you land on a mood you want to keep, save a copy of the `.inf` file or record a loop straight to audio.
