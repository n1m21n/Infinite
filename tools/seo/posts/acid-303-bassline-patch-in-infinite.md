---
title: Build a squelchy 303 acid bassline in Infinite
seo_title: 303 Acid Bassline Tutorial in Infinite | Infinite
description: Learn how to patch a classic 303-style acid bassline in Infinite using Note Sequencer, Analog with diode lp filter, Envelope, Saturator, and Delay.
date: 2026-12-10
category: creative
tags: [beginners, acid bass, 303, synth, sound design]
keywords: 303 acid bassline, acid house bass tutorial, infinite analog synth, diode filter squelch, beginner synth patch
image: assets/blog_acid-303-bassline-patch-in-infinite.png
image_alt: Node patch diagram showing Note Sequencer wired into Analog with diode lp filter, Saturator, Delay, and Audio Out, with an Envelope modulating the filter cutoff
status: published
---

Few synth sounds are as instantly recognisable as a classic 303 acid bassline. A single sawtooth or square wave glides between low notes, snaps open with a resonant filter squelch on accented hits, and drives a subtle overdrive so the midrange growls over a four-on-the-floor kick drum.

In [Infinite](https://infinitedevices.org/), you do not need vintage hardware or any coding skills to patch one. By wiring **Note Sequencer**, **Analog**, **Envelope**, **Saturator**, and **Delay** together on the canvas, you can dial in everything from hypnotic Chicago acid house to raw techno basslines in a few minutes.

![Node patch diagram showing Note Sequencer wired into Analog with diode lp filter, Saturator, Delay, and Audio Out, with an Envelope modulating the filter cutoff](https://infinitedevices.org/assets/blog_acid-303-bassline-patch-in-infinite.png)

## 1. Program a 16-step bass pattern in Note Sequencer

Acid basslines get half their character from the rhythm and octave jumps in the sequence before you even touch a filter knob.

Drop five nodes onto a blank canvas from left to right: **Note Sequencer**, **Analog**, **Saturator**, **Delay**, and **Audio Out**.

1. Wire the note output of **Note Sequencer** into the **notes** input on **Analog**.
2. Wire the audio output of **Analog** into **Saturator**, then into **Delay**, and finally into **Audio Out**.

Inside **Note Sequencer**, leave **steps** at `16` and set the step rate to `1/16` so each bar moves at classic sixteenth-note acid speed. Now shape a simple pattern in the grid:

- **Keep most notes in one low octave.** Drag steps across a single minor or pentatonic root (such as C2 or A1), then jump a few steps up by an octave (`+12 st`) to create tension.
- **Mute a few steps for breathing room.** Double-click or right-click three or four steps to mute them so the bassline has syncopated gaps rather than a non-stop wall of sixteenth notes.
- **Vary the velocity lane.** Drag the velocity bars at the bottom of **Note Sequencer** low (`40%` to `60%`) on ghost notes and push two or three key hits high (`90%` to `100%`) so the pattern grooves.
- **Trim gate for snappy notes.** Pull **gate** down around `45%` to `65%` so short notes stay tight and punchy, leaving space for longer overlapping slides later.

## 2. Dial in Analog for monophonic sawtooth and diode filter squelch

The heart of a 303 voice is a single bright oscillator running into a steep, resonant lowpass filter that never plays two notes at once.

Open **Analog** and set up the oscillator, filter, and monophonic behaviour:

- **Pick one oscillator.** In oscillator 1, choose `saw` for that sharp, harmonically rich acid bite (or `square` for a hollower, woody tone). Turn **vol 2** down to `0.00` so oscillator 2 stays silent, and keep **sub** and **noise** at zero.
- **Make it monophonic with glide.** Set **voices** to `1` so every new note cuts off or bends cleanly from the previous one. Turn **glide** up slightly to around `0.04 s` to `0.08 s`: whenever two notes overlap or connect smoothly, the pitch slides between them.
- **Select the diode lp filter.** In the **filter** section, open the filter type menu and choose `diode lp` (or try `ladder lp` or `ms-20 lp` for a different flavour).
- **Drop cutoff and crank resonance.** Pull the **filter** cutoff knob down low (`180 Hz` to `350 Hz`) so resting notes sound dark and subby. Then push **reso** up high (`0.65` to `0.85`) until the filter starts chirping around the cutoff frequency.
- **Add a touch of internal drive.** Raise **drive** to around `0.25` to `0.40` and set **key track** near `0.50` so higher octave notes stay bright without losing weight on the low root.
- **Shape a tight amp envelope.** On the **amp envelope**, set **attack** near zero, **decay** around `0.25 s`, **sustain** low (`0.15` to `0.30`), and **release** short (`0.04 s`) so notes snap cleanly without clicking.

## 3. Patch an Envelope node to sweep the filter on every note

On its own, a static low filter cutoff sounds muted. The signature acid squelch happens when a fast envelope opens the filter cutoff at the start of each note and snaps it shut again.

Drop an **Envelope** node above **Analog**:

1. Set the **output** dropdown at the bottom of **Envelope** to `ADSR`.
2. Tick **per voice** so each note from **Note Sequencer** triggers its own crisp filter sweep.
3. Drag a modulation cable from the **Envelope** output to the modulation dot on the **filter** cutoff knob in **Analog**, and set a positive modulation depth so the filter opens brightly on every hit.
4. Shape the **Envelope** handles: keep **attack** at `0 ms`, **sustain** at `0.00`, and **decay** between `120 ms` and `280 ms`. Pull **decay curve** positive so the sweep drops fast at first, giving you that rubbery, liquid whip at the start of each note.

Press play and slowly turn the **filter** cutoff and **reso** knobs on **Analog** while the loop runs. Even tiny movements transform the whole groove from a muted pulse into a screaming lead.

## 4. Warm up the midrange with Saturator and Delay

A clean resonant filter can sound slightly thin on its own. Passing it through **Saturator** thickens the low-mids and tames sharp resonant peaks before they hit your speakers.

- **Choose a stage model in Saturator.** Set **model1** to `diode` or `tube` and raise **amount1** to around `0.35` to `0.55`. If you want extra grit for industrial techno, switch on **model2** as `tape` with a gentle **amount2** (`0.20`) to round off the top end.
- **Keep Delay subtle.** On **Delay**, tick **sync**, pick a short `1/16` or dotted `1/8` **rate**, tick **bounce** for stereo movement, and keep **mix** low (`0.15` to `0.25`) with modest **feedback** (`25%`) so the bassline stays tight in the low end while adding a little stereo shimmer.

## 5. Automate the filter sweep and layer drums

Once your acid line is locked in, drop an **LFO** node above **Analog**, set it to a slow `4 bar` or `8 bar` rate, and patch it gently to the **filter** cutoff knob (or **reso**) so the squelch builds and recedes hands-free across a set. You can also drop a **Drums** or **Drum Sequencer** node alongside it with a punchy four-on-the-floor kick and open off-beat hi-hat.

To build out the rest of your track around this bassline:

- Pair it with a punchy beat using our guide to [making your first beat and synth bassline](https://infinitedevices.org/blog/make-your-first-beat-and-synth-bassline.html).
- Carve out space for your kick drum by reading how to [sidechain bass to a kick drum in Infinite](https://infinitedevices.org/blog/sidechain-bass-to-kick-drum-in-infinite.html).
- Explore more synth and effect workflows on the [musicians page](https://infinitedevices.org/musicians.html).

Ready to hear it in action? [Download Infinite](https://infinitedevices.org/download.html) for macOS, Windows, or Linux, or open [Acid House 303 Saw Squelch Synth](https://infinitedevices.org/library/acid-house-303-saw-squelch-synth.html) and [Acid House 303 Resonant Squelch FX](https://infinitedevices.org/library/acid-house-303-resonant-squelch-fx.html) in the [preset library](https://infinitedevices.org/library.html) to load ready-made 303 patches right away.
