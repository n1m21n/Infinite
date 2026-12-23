---
title: Build an ambient granular cloud patch in Infinite
description: Turn simple notes into a drifting ambient texture and pulsing visual using Random Note Generator, Field Synth, and a free ready-made patch.
date: 2026-12-20
category: creative
tags: [ambient, granular, sound design, beginner]
keywords: granular cloud synth, ambient texture tutorial, beginner modular patch, free granular patch
image: assets/blog_build-an-ambient-granular-cloud-in-infinite.png
image_alt: Midnight-blue diagram showing Random Note Generator feeding a granular Field Synth, Audio Analyze, and a pulsing visual shape in Infinite.
status: published
---

If you want a calm, shifting texture behind chords, vocals, or live visuals, granular synthesis is one of the quickest ways to get there. Instead of playing one long held tone, it scatters lots of tiny overlapping slices of sound (often called grains) so the result feels dusty, airy, and alive rather than static.

In this guide you will build and shape a simple ambient cloud using the free [Granular Cloud Synth patch](https://infinitedevices.org/library/granular-cloud-synth.html) from the [Infinite Library](https://infinitedevices.org/library.html). You do not need to write a single line of code, and the whole patch fits in six nodes.

## What is inside the free patch

Open the file in Infinite via File, Open, and you will see two neat rows on the canvas: a small sound chain on the bottom and a pulsing visual chain on top.

- **Random Note Generator** picks new notes between MIDI note 48 and 72 so the texture slowly drifts across two octaves without you holding down keys.
- **Field Synth** turns each note into two overlapping streams of tiny sound slices. Its ready-made panel gives you five everyday knobs: `density`, `grainSize`, `scatter`, `cutoff`, and `res`.
- **Audio Out** sends the finished sound to your headphones or speakers.
- **Audio Analyze** listens to the brightness and loudness of the cloud and turns that motion into a live control signal.
- **Shape** draws a soft periwinkle form that stretches horizontally and vertically as the cloud swells.
- **Output** opens the final picture so you can watch it react, send it to a projector, or record it.

Because the visual reads straight from the sound, every tweak you make to the tone changes the movement on screen at the same time.

## Five knobs to shape the mood

Once the patch is open, press play and turn one knob at a time on **Field Synth**. Listen for how the cloud changes character rather than aiming for a single right setting.

1. **Density (4 to 60):** Low settings space the grains out so you hear individual soft pulses, closer to a gentle arpeggio or rain on glass. Pushing `density` up blends those pulses into a continuous bed.
2. **Scatter (0 to 1):** At zero, both grain streams stay tightly in tune with the note from **Random Note Generator**. Raising `scatter` nudges each new slice slightly up or down in pitch, giving you that classic shimmering chorus feel.
3. **Grain size (0.02 to 0.25):** Shorter values feel crisp and rhythmic. Larger values blur the edges together into a smooth pad. Note that in this particular starter patch, `grainSize` is exposed as a knob you can explore, while the overall cloud timing is driven primarily by `density`.
4. **Cutoff (200 to 12000):** Pull `cutoff` down when you want a dark, muffled backdrop that leaves space for a piano, voice, or kick drum. Open it up when the cloud should sit in the foreground.
5. **Resonance (`res`, 0 to 0.92):** A gentle lift adds a hollow, whistling focus around the cutoff frequency. Keep it moderate for warm pads, or push it higher for glassy, metallic textures.

## Make it drift slower or hold a single chord

By default, **Random Note Generator** runs at `rateBeats 0.25`, which moves quickly and creates an active, bubbling texture. For slow ambient music, try raising `rateBeats` to 2 or 4 so each note lingers long enough for the grains to settle. You can also narrow `rangeLow` and `rangeHigh` to keep the cloud anchored around a single octave.

If you want the texture to melt into an even longer space, add a **Reverb** node between **Field Synth** and **Audio Out**, or try the companion [Granular Freeze Reverb FX patch](https://infinitedevices.org/library/granular-freeze-reverb-fx.html). It pairs a **Wavetable** synth with a **Field Effect** node whose `freeze` knob holds the current sound in an endless, softly diffused tail while you keep playing underneath.

## Watch the visual react to the sound

Because **Audio Analyze** drives both the horizontal and vertical size of **Shape**, dense bright clouds push the form outward while muted, sparse textures let it breathe back inward. Try changing the colour on **Shape** or routing its output into another compositing or camera node if you are building visuals for a live set.

For a deeper look at how grain clouds behave across different styles, you can also explore our earlier guide on [stretching a sample into an ambient pad](https://infinitedevices.org/blog/stretch-a-sample-into-an-ambient-pad.html).

## Try the free patch

Infinite is free, open source, and runs on macOS, Windows, and Linux. It is still a young project with rough edges, and hardware inputs are skipped when running headless renders, though live patching works directly on your desktop.

Download the [Granular Cloud Synth `.inf` patch](https://infinitedevices.org/library/granular-cloud-synth.html) or grab the direct file [granular-cloud-synth.inf](https://infinitedevices.org/assets/templates/granular-cloud-synth.inf), open it in Infinite, press play, and slowly sweep `scatter` and `cutoff`. If you do not have Infinite installed yet, [download Infinite](https://infinitedevices.org/download.html) to get started in a minute.
