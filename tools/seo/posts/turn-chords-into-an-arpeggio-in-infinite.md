---
title: Turn chords into a moving arpeggio in Infinite
seo_title: Turn Chords into an Arpeggio | Infinite
description: Patch Chorder or MIDI Notes into Arpeggiator, Analog, Delay, and Reverb in Infinite to turn chords into an arpeggio with zero code.
date: 2026-12-02
category: creative
tags: [beginners, arpeggiator, chorder, synthesis, midi]
keywords: turn chords into an arpeggio, arpeggiator synth patch, Infinite arpeggiator tutorial, chorder node
image: assets/blog_turn-chords-into-an-arpeggio-in-infinite.png
image_alt: Node patch diagram showing Chorder and MIDI Notes wired into Arpeggiator, Analog, Delay, Reverb, and Audio Out with an LFO modulating filter cutoff
status: published
---

An arpeggio takes the notes of a chord and plays them one after another in a steady pattern. It is one of the fastest ways to turn a simple four-chord progression into a driving synth lead, a shimmering ambient bed, or a classic bassline. Instead of programming every sixteenth note by hand, you can feed any chord into an arpeggiator and let it do the rhythmic work while you focus on the harmony and sound.

In [Infinite](https://infinitedevices.org/), you can turn chords into an arpeggio in under a minute by wiring **Chorder** (or your own MIDI keyboard) into **Arpeggiator** and a synth like **Analog** or **Piano**.

![Node patch diagram showing Chorder and MIDI Notes wired into Arpeggiator, Analog, Delay, Reverb, and Audio Out with an LFO modulating filter cutoff](https://infinitedevices.org/assets/blog_turn-chords-into-an-arpeggio-in-infinite.png)

## 1. Set up the core audio path

Open a fresh canvas and drop three nodes from left to right: **Arpeggiator**, **Analog**, and **Audio Out**. Connect the note output pin of **Arpeggiator** to the **notes** input on **Analog**, then connect the audio output of **Analog** to **Audio Out**.

If you prefer a softer, acoustic texture over a classic synthesizer, swap **Analog** for **Piano** or **String**. You can change the sound source at any time without rewiring the note pattern upstream.

## 2. Feed chords into Arpeggiator

**Arpeggiator** needs held chords at its **notes** input before it can step through them. You have three simple ways to supply those chords:

- **Generate progressions automatically with Chorder.** Drop a **Chorder** node to the left of **Arpeggiator** and wire its output into **notes** on **Arpeggiator**. Pick a **scale** and **root** note at the top of **Chorder**, choose a progression from the **chords** dropdown (or leave it on `random` for ever-changing harmony), and set **rate** to `1 bar` or `1/2` so each chord rings out long enough for the arpeggio to cycle.
- **Play chords on a MIDI controller.** Drop a **MIDI Notes** node on the left and connect it to **Arpeggiator**. Hold down any three-note or four-note chord on your keyboard and **Arpeggiator** immediately breaks it into a rhythmic pattern.
- **Trigger chords from your laptop keys.** Drop a **Keyboard** node and wire it to **Arpeggiator** if you do not have a hardware controller plugged in.

If you are using **Chorder**, try turning **notes** up from `3` to `4` or `5`. Adding a seventh or ninth to each chord gives **Arpeggiator** extra upper tones to climb through, which makes the pattern sound wider and more melodic.

## 3. Shape the pattern and rhythm

Press play on the transport bar at the top of the window so the clock is running, then shape the pattern inside **Arpeggiator**:

1. **Pick a pattern direction with mode.** Start with `Up` or `Up/Down` for a classic rising-and-falling synth line. Switch to `Random` for generative sparkles, `Stairs Up` for stepped climbs, or `As Played` when you want the arpeggio to follow the exact order you pressed the keys.
2. **Expand the range with octaves.** Setting **octaves** to `2` or `3` repeats your chord notes across higher octaves before wrapping back down.
3. **Dial in the step speed and note length.** Use the rate control to lock the pattern to `1/8`, `1/16`, or dotted rhythms, then adjust **gate** to change the feel. Short **gate** values (`25%` to `40%`) give you tight, percussive plucks; longer values (`75%` to `95%`) blend notes smoothly into one another.
4. **Carve accents with the step grid.** Click steps in the grid at the top of **Arpeggiator** to mute or accent individual beats. Leaving a few rests inside an eight-step or sixteen-step loop creates syncopated grooves that feel far more human than an unbroken stream of notes.

## 4. Add motion and space with Delay, Reverb, and LFO

A dry arpeggio can feel mechanical on its own. Inserting a few effects between **Analog** and **Audio Out** turns a plain pattern into a finished studio part:

- **Chorus** thickens the synth tone. Keep **mix** around `0.25` for subtle stereo width.
- **Delay** fills the gaps between notes. Set it to a dotted-eighth or quarter-note division and turn on **bounce** so echoes alternate left and right.
- **Reverb** adds depth and tail. Raise **size** and **decay** when you want an ambient wash, or keep them short for a punchy lead.

To keep the timbre evolving over time, drop an **LFO** node above **Analog** and drag a cable from its output onto the modulation dot next to the filter cutoff knob. A slow sine wave opens and closes the brightness of the synth over several bars so the arpeggio never sounds static.

If you want to anchor your arpeggio with a rhythm section, read our guide to [making your first beat and synth bassline](https://infinitedevices.org/blog/make-your-first-beat-and-synth-bassline.html), or explore [generative melody and chords in Infinite](https://infinitedevices.org/blog/generative-melody-and-chords-in-infinite.html) for more ways to build harmonic patterns. You can also browse more audio workflows on the [musicians page](https://infinitedevices.org/musicians.html).

Ready to build your first arpeggiated patch? [Download Infinite](https://infinitedevices.org/download.html) for macOS, Windows, or Linux, or open a starter patch in the [preset library](https://infinitedevices.org/library.html) to hear **Chorder** and **Arpeggiator** in action.
