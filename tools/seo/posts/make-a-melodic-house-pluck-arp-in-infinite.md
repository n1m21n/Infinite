---
title: Make a melodic house pluck arp in Infinite
seo_title: Melodic House Pluck Arp Guide | Infinite
description: Download a free pluck patch and learn how to make a melodic house pluck arp in Infinite with detune, filter and decay controls, no code needed.
date: 2026-12-29
category: creative
tags: [melodic-house, pluck, sound-design, beginners, house]
keywords: melodic house pluck arp, melodic house pluck, free pluck patch, progressive house pluck tutorial, beginner arp sound design
image: assets/blog_make-a-melodic-house-pluck-arp-in-infinite.png
image_alt: Melodic house pluck arp thumbnail with a 16-step rising note pattern and short pluck decay curve in Infinite
status: published
---

Melodic house is one of the clearest growth stories in dance music right now. Splice reports that the share of genre searches for melodic house rose 63 percent year on year through 2026, with downloads growing even faster, and plucks, pads, arps and leads together became the largest sound category producers searched for. If you want that sound in your own track, the pluck arp is the place to start: short, bright notes cycling through a chord, carrying the harmony and the groove at the same time.

You do not need a sample pack or any code to make one in [Infinite](https://infinitedevices.org/). We have put together a free starter patch called **Progressive House Euphoric Pluck Lead Synth** that plays a rolling 16-step pluck pattern the moment you press play, with the detune, filter bite and short decay already dialled in. Progressive and melodic house share this pluck language, so the same patch drops straight into either style.

## 1. Download and open the free pluck patch

Download the free [Progressive House Euphoric Pluck Lead Synth](https://infinitedevices.org/library/progressive-house-euphoric-pluck-lead-synth.html) patch from the [Infinite patch library](https://infinitedevices.org/library.html), or grab the [direct .inf file](https://infinitedevices.org/assets/templates/progressive-house-euphoric-pluck-lead-synth.inf).

Open Infinite and choose **File > Open** to load the `.inf` file. Press the spacebar to start playback. Right away you will hear a bright plucked pattern that starts low, leaps up through the chord, then answers with a lower figure in the second half of the bar, with a small shape on screen pulsing in time with each note. Set your project tempo somewhere around 120 to 124 BPM and the pattern sits in classic melodic house territory, slow enough to feel emotional and fast enough to keep a dancefloor moving.

## 2. How the patch is wired

The patch stays small and readable, so you can see exactly where the sound comes from:

1. **Note Sequencer** steps through 16 notes at quarter-beat spacing, so every step is a sixteenth note. The line starts on a low root, jumps up to the fifth and the octave, then walks through the middle notes of the chord. That rise and answer shape is what makes an arp feel like a melody rather than a loop of random notes.

2. **Field Synth** makes the raw tone. Three saw waves play together, with the outer two detuned slightly either side of the centre, which gives the pluck its wide, chorus-like shimmer. A resonant filter opens bright on each note and closes quickly as the note decays, so every hit has a soft snap at the front and a smooth tail.

3. **Audio Out** sends the finished sound to your headphones or speakers.

4. **Audio Analyze**, **Shape** and **Output** draw the on-screen shape and make it swell with every pluck, so the rhythm is visible as well as audible.

You can see every other sound, effect and visual module available in the app on the [nodes reference page](https://infinitedevices.org/nodes/).

## 3. Shape the pluck with five simple knobs

Click **Field Synth** to see the five controls that shape the character of the pluck. Leave the pattern playing while you turn each one slowly:

- **cutoff** sets how bright the filter gets when a note hits. It starts at 0.58. Lower it towards 0.40 for a softer, rounder pluck that sits behind a vocal, or raise it when the arp needs to sparkle over busy chords.

- **resonance** adds a focused edge at the top of the filter sweep. At the starting value of 0.42 the snap is clear but polite. Push it higher for a more vocal, whistling quality, and watch your levels as you do.

- **detuneSpread** controls how far the outer saw waves sit from the centre note. At 0.35 the sound is wide without turning chorus-like. Pull it back towards 0.15 for a tighter, more focused pluck, or lift it when the arp is the main event and needs to fill the stereo field.

- **pluckDecay** sets how long each note rings, starting at 0.22 seconds. Shorter values make the pattern tight and percussive, so the gaps between notes stay clean at faster tempos. Longer values let notes blur into each other for a smoother, more emotional wash.

- **drive** pushes the sound into gentle saturation. Keep it near the starting value of 0.28 for warmth, or lift it when the pluck needs to hold its own on small speakers.

For a classic melodic house feel, try a moderate **cutoff**, a slightly longer **pluckDecay**, and enough **detuneSpread** that the notes feel wide but still centred. Small moves matter more than big ones here, because the pattern repeats every bar.

## 4. Write your own chord pattern

Click **Note Sequencer** when you want the arp to follow your own chords. A good melodic house pattern is simple and repetitive, so small changes go a long way:

- Keep the first note on the root of your chord, then leap to the fifth or the octave. The jump is what gives the pattern its lift.

- Use the middle notes of the chord for the second half of the bar, like this patch does, so the line answers itself instead of only climbing.

- Switch a few steps off to leave breathing room. The gaps are where pads and vocals shine, and the next pluck lands harder.

- Move the whole pattern to match your chord root when the harmony changes. Melodic house often sits on one chord for several bars, so one strong pattern can carry a whole section, then shift up or down when the chords move.

If you prefer playing by hand, replace **Note Sequencer** with a MIDI keyboard and tap the pattern in yourself. The pluck controls work exactly the same either way, and short, even notes will keep the arp feeling.

## 5. Sit the arp over pads and bass

Once the pluck feels right, two quick additions turn this starter into the backbone of a track.

First, add a soft, sustained pad underneath and keep it quiet and filtered. Our guide on [making warm Detroit chord stabs](https://infinitedevices.org/blog/make-warm-detroit-chord-stabs-in-infinite.html) covers short chord shapes that leave room for the arp to do the talking, and the same voicing ideas work held out as a pad.

Second, if your kick and bass start to blur together under the arp, read our guide on [how to sidechain bass to a kick drum in Infinite](https://infinitedevices.org/blog/sidechain-bass-to-kick-drum-in-infinite.html). A gentle dip on each kick keeps the low end clear, which leaves the pluck free to carry the melody on top.

This patch runs entirely on Infinite's built-in desktop audio engine and saves as a small `.inf` text file across macOS, Windows and Linux, with no third-party plugins needed. Infinite is still a young, open-source project and does not currently offer an AAX plugin version, though you can load VST3 and AU plugins directly alongside it.

## Try the patch now

Download the free [Progressive House Euphoric Pluck Lead Synth](https://infinitedevices.org/library/progressive-house-euphoric-pluck-lead-synth.html) patch, open it in Infinite, and spend two minutes slowly adjusting **cutoff**, **detuneSpread** and **pluckDecay** while the pattern rolls. When you land on a pluck you like, change a few sequencer notes to fit your chords, save a copy of the `.inf` file, or record a loop straight to audio.
