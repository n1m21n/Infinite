---
title: Make a French house pumping bassline in Infinite
seo_title: French House Pumping Bassline Guide | Infinite
description: Download a free French house patch and learn how to make a pumping saw bassline in Infinite with filter, resonance and sub controls, no code needed.
date: 2026-12-28
category: creative
tags: [french-house, bass, sound-design, beginners, house]
keywords: french house pumping bassline, pumping bassline, free french house patch, filter house bass tutorial, beginner bass sound design
image: assets/blog_make-a-french-house-pumping-bassline-in-infinite.png
image_alt: French house bassline thumbnail with a 16-step pumping pattern and filtered saw waveform in Infinite
status: published
---

French house is having a proper revival. The filtered disco loops, pumping basslines and warm, dusty chords that defined the sound in the late nineties are back in DJ sets and pop production, and Splice reports French house searches and downloads climbing steadily through 2026. The good news is that the core of the sound is simple: a short, funky bassline, a resonant filter that opens and closes with each note, and plenty of bounce.

You do not need a sample pack or any code to make one in [Infinite](https://infinitedevices.org/). We have put together a free starter patch called **French Filter House Pumping Saw Bass Synth** that plays a rolling 16-step bassline the moment you press play, with the filter pump and low-end weight already dialled in.

## 1. Download and open the free French house patch

Download the free [French Filter House Pumping Saw Bass Synth](https://infinitedevices.org/library/french-filter-house-pumping-saw-bass-synth.html) patch from the [Infinite patch library](https://infinitedevices.org/library.html), or grab the [direct .inf file](https://infinitedevices.org/assets/templates/french-filter-house-pumping-saw-bass-synth.inf).

Open Infinite and choose **File > Open** to load the `.inf` file. Press the spacebar to start playback. Right away you will hear a bouncy low pattern that sits on a deep root note, jumps up an octave, then walks up through a few notes at the end of the bar, with a small shape on screen pulsing in time with each hit. Set your project tempo somewhere around 122 to 128 BPM and the pattern lands in classic French house territory.

## 2. How the patch is wired

The patch stays small and readable, so you can see exactly where the sound comes from:

1. **Note Sequencer** steps through 16 notes at quarter-beat spacing. Most steps sit low on the root, then the line jumps up an octave and walks upwards at the end of the bar. That low, low, jump, walk shape is what makes a French house bassline feel funky rather than flat.

2. **Field Synth** makes the raw tone. A saw wave gives the buzz and bite, a square sub one octave below adds the weight, and a two-pole resonant filter opens with each note and closes as it decays. That opening and closing is the pump you hear.

3. **Audio Out** sends the finished sound to your headphones or speakers.

4. **Audio Analyze**, **Shape** and **Output** draw the on-screen shape and make it swell with every bass hit, so the groove is visible as well as audible.

You can see every other sound, effect and visual module available in the app on the [nodes reference page](https://infinitedevices.org/nodes/).

## 3. Shape the pump with five simple knobs

Click **Field Synth** to see the five controls that shape the character of the bass. Leave the pattern playing while you turn each one slowly:

- **cutoff** sets how bright the filter gets when a note hits. It starts at 0.55. Lower it towards 0.35 for a muffled, underwater feel, or raise it when the bass needs to cut through busy chords.

- **resonance** adds the whistling edge at the top of the filter sweep. At the starting value of 0.45 the pump is clear but polite. Push it higher for the squelchy, vocal quality classic filter house is known for, and watch your levels as you do.

- **subGain** controls the square sub underneath the saw. At 0.40 the low end is solid without swamping the groove. Raise it for club weight, or pull it back when the bass is fighting your kick drum.

- **drive** pushes the sound into gentle saturation. Keep it near the starting value of 0.35 for warmth, or lift it when the bass needs to growl a little on small speakers.

- **decayTime** sets how long each note rings, starting at 0.30 seconds. Shorter values make the line tight and percussive, so the gaps between hits stay clean. Longer values let notes blur into each other for a smoother, rolling feel.

For a classic pumping feel, try lifting **resonance** a notch, keeping **cutoff** moderate, and shortening **decayTime** until each note bounces rather than drones.

## 4. Write your own funky pattern

Click **Note Sequencer** when you want the line to follow your own chords. A good French house pattern is simple and repetitive, so small changes go a long way:

- Keep most steps on the root note of your chord, then place an octave jump or two where the bar needs lift.

- End the bar with a short walk up or down, like the last four notes in this patch, to pull the ear back to the start of the loop.

- Switch a few steps off to leave breathing room. The gaps are where disco chords and hats shine, and the next bass hit lands harder.

- Move the whole pattern to match your chord root when the harmony changes. French house loops often sit on one chord for a long time, so one strong pattern can carry a whole section.

If you prefer playing by hand, replace **Note Sequencer** with a MIDI keyboard and tap the pattern in yourself. The filter controls work exactly the same either way.

## 5. Sit the bassline under disco chords

Once the bass feels right, two quick additions turn this starter into the backbone of a track.

First, add short, warm chord stabs on a separate path and keep them quiet and filtered. Our guide on [making warm Detroit chord stabs](https://infinitedevices.org/blog/make-warm-detroit-chord-stabs-in-infinite.html) is a good match, because short stabs leave room for the bassline to do the talking.

Second, if your kick and bass start to blur together, read our guide on [how to sidechain bass to a kick drum in Infinite](https://infinitedevices.org/blog/sidechain-bass-to-kick-drum-in-infinite.html). A gentle dip on each kick is a big part of the pumping feel, and it keeps both sounds clear without losing the bounce.

This patch runs entirely on Infinite's built-in desktop audio engine and saves as a small `.inf` text file across macOS, Windows and Linux, with no third-party plugins needed. Infinite is still a young, open-source project and does not currently offer an AAX plugin version, though you can load VST3 and AU plugins directly alongside it.

## Try the patch now

Download the free [French Filter House Pumping Saw Bass Synth](https://infinitedevices.org/library/french-filter-house-pumping-saw-bass-synth.html) patch, open it in Infinite, and spend two minutes slowly adjusting **cutoff**, **resonance** and **decayTime** while the pattern rolls. When you land on a pump you like, change a few sequencer notes to fit your chords, save a copy of the `.inf` file, or record a loop straight to audio.
