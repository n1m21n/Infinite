---
title: Make a liquid drum and bass roller bassline in Infinite
seo_title: Liquid Drum and Bass Roller Bass Guide | Infinite
description: Download a free roller patch and learn how to make a liquid drum and bass roller bassline in Infinite with detuned saws, sub and glide, no code.
date: 2027-01-01
category: creative
tags: [liquid-drum-and-bass, drum-and-bass, bassline, sound-design, beginners]
keywords: liquid drum and bass roller bassline, liquid dnb bass, free roller bass patch, liquid drum and bass tutorial, reese bass glide
image: assets/blog_make-a-liquid-drum-and-bass-roller-bassline-in-infinite.png
image_alt: Liquid drum and bass roller bassline thumbnail with a 16-step bass pattern and smooth detuned waveform in Infinite
status: published
---

Drum and bass is splitting into named corners, and the smooth one is growing. Splice reports that the share of downloads tagged liquid drum and bass grew by more than 50 percent year on year through 2026, even as the broad drum and bass label lost ground. Liquid is the warm, musical side of the genre: Rhodes chords, soft pads, and underneath it all a roller bassline that keeps moving without ever shouting.

You do not need a sample pack or any code to make a liquid drum and bass roller bassline in [Infinite](https://infinitedevices.org/). We have put together a free starter patch called **Liquid DnB Roller Bass Synth** that plays a rolling 16-step bass pattern the moment you press play, with the detune, the sub weight and the smooth glide between notes already dialled in.

## 1. Download and open the free roller patch

Download the free [Liquid DnB Roller Bass Synth](https://infinitedevices.org/library/liquid-dnb-roller-bass-synth.html) patch from the [Infinite patch library](https://infinitedevices.org/library.html), or grab the [direct .inf file](https://infinitedevices.org/assets/templates/liquid-dnb-roller-bass-synth.inf).

Open Infinite and choose **File > Open** to load the `.inf` file. Press the spacebar to start playback. Right away you will hear a deep, rounded bassline that steps up and down in pairs of notes, more like a slow wave than a riff. Set your project tempo somewhere around 172 to 176 BPM and the pattern sits in classic liquid territory, fast drums on top with the bass rolling calmly underneath.

## 2. How the patch is wired

The patch stays small and readable, so you can see exactly where the roll comes from:

1. **Note Sequencer** steps through 16 notes at half-beat spacing, so every step is an eighth note and the full pattern runs over two bars. The notes move in pairs: two low, two a little higher, two higher still, then back down. That paired shape is what makes the line feel like it is rolling forward instead of jumping around.

2. **Field Synth** makes the tone. Two saw waves play the same note slightly detuned against each other, which is the classic Reese sound, and a sine sub one octave below adds the clean weight you feel more than hear. A gentle saturation stage and a low-pass filter keep the top soft, and the pitch glides smoothly from note to note instead of snapping, which is the liquid part.

3. **Audio Out** sends the finished sound to your headphones or speakers.

4. **Shape** and **Output** draw the on-screen shape, and it pulses with the audio, so the patch has a simple visual side as well as the sound.

You can see every other sound, effect and visual module available in the app on the [nodes reference page](https://infinitedevices.org/nodes/).

## 3. Shape the roll with five simple knobs

Click **Field Synth** to see the controls that shape the character of the bassline. Leave the pattern playing while you turn each one slowly:

- **detune** sets how far apart the two saw waves sit. It starts at 0.45, wide enough to feel alive and moving. Lower it towards 0.15 for a tighter, cleaner roller that sits politely under chords, or raise it towards 0.9 when you want the bass to growl and wobble more like a jump-up line.

- **cutoff** sets how bright the low-pass filter gets. It starts at 950, warm and rounded. Lower it for a deeper, dubbier roll that leaves all the top end to your drums and pads, or raise it when the bass needs to cut through a busy mix and the detune movement needs to speak.

- **drive** pushes the sound into saturation. It starts at 1.6, firm but smooth. Pull it back towards 1.0 for a cleaner, rounder liquid feel, or lift it towards 2.5 for a grittier edge. Watch your levels as you do, since the sub is already carrying a lot of weight.

- **subLevel** sets how much clean sine sub sits under the saws. It starts at 0.65. Raise it when the track needs more low-end pressure on a big system, or lower it if your kick and bass start to blur together on small speakers.

- **decay** sets how long each note rings before it fades. It starts at 0.55, long enough that one note is still rolling when the next lands. Shorten it for a tighter, bouncier pattern with clear gaps, or lengthen it past 1.0 when you want the line to feel like one continuous wave.

For a classic liquid feel, try a moderate **detune**, a warm **cutoff**, and a **decay** long enough that the notes melt into each other. The bassline should feel like it is carrying the track, not competing with it.

## 4. Write your own rolling pattern

Click **Note Sequencer** when you want the bassline to follow your own chords. Liquid patterns are simple and repetitive, so small changes go a long way:

- Keep the paired shape. Two steps per note gives the glide time to travel and keeps the roll smooth. Single short notes will make the same sound feel nervous instead of liquid.

- Follow your chord roots. Move the whole pattern so the low pair sits on the root of each chord, and let the higher pairs answer it. Many liquid tracks sit on two chords for minutes, so one good pattern can carry a whole section.

- Try switching a few steps off to leave gaps. A short silence before the pattern climbs makes the climb land harder, and it is the easiest way to add tension before a drop or a new section.

- End the two bars a step higher than you started, like this patch does near the end. That small lift is what pulls the loop back into the first step instead of letting it sit still.

If you prefer playing by hand, replace **Note Sequencer** with a MIDI keyboard and hold long notes yourself. The glide and detune controls work exactly the same either way, and slow, even notes will keep the liquid feel.

## 5. Sit the roller under chords and drums

Once the bassline feels right, two quick additions turn this starter into the backbone of a track.

First, pair it with warm chords on top. Our guide on [making dreamy vaporwave Rhodes pads](https://infinitedevices.org/blog/make-dreamy-vaporwave-rhodes-pads-in-infinite.html) covers the soft electric piano sound that also sits naturally over a liquid roller, and the same chord ideas work at drum and bass tempo.

Second, if your kick and bass start to blur together, read our guide on [how to sidechain bass to a kick drum in Infinite](https://infinitedevices.org/blog/sidechain-bass-to-kick-drum-in-infinite.html). A gentle dip on each kick keeps the low end clear, which matters even more when the bass notes are this long.

This patch runs entirely on Infinite's built-in desktop audio engine and saves as a small `.inf` text file across macOS, Windows and Linux, with no third-party plugins needed. Infinite is still a young, open-source project and does not currently offer an AAX plugin version, though you can load VST3 and AU plugins directly alongside it.

## Try the patch now

Download the free [Liquid DnB Roller Bass Synth](https://infinitedevices.org/library/liquid-dnb-roller-bass-synth.html) patch, open it in Infinite, and spend two minutes slowly adjusting **detune**, **cutoff** and **decay** while the pattern rolls. When you land on a bassline you like, change a few sequencer notes to fit your chords, save a copy of the `.inf` file, or record a loop straight to audio.
