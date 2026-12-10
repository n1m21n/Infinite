---
title: Make a lo-fi hip-hop beat and dusty tape piano in Infinite
seo_title: Lo-Fi Beat & Tape Piano Tutorial | Infinite
description: Learn how to make a warm lo-fi hip-hop beat in Infinite using Drum Sequencer, Chorder, Piano, Bitcrush, Delay in tape mode, and Audio Filter.
date: 2026-12-11
category: creative
tags: [beginners, lo-fi, hip-hop, beats, sound design]
keywords: lo-fi hip-hop beat, lofi piano chords, infinite drum sequencer, tape wobble effect, beginner beat making
image: assets/blog_lofi-hip-hop-beat-and-tape-piano-in-infinite.png
image_alt: Node patch diagram showing Drum Sequencer and Chorder into Humanizer and Piano, routed through Bitcrush, Audio Filter, Delay in tape mode, and Mixer to Audio Out
status: published
---

Lo-fi hip-hop beats have a distinct, comforting character: swung drums that sit slightly behind the grid, warm electric piano chords with gentle pitch drift, and soft edges that feel like an old cassette tape. You do not need expensive vintage samplers or third-party plugins to get that texture.

In [Infinite](https://infinitedevices.org/), you can build a complete lo-fi beat and dusty tape piano from scratch in a single patch. By combining **Drum Sequencer**, **Chorder**, **Humanizer**, **Piano**, **Bitcrush**, **Audio Filter**, and **Delay**, you get full control over the swing, grit, and tape wobble in plain view on the canvas.

![Node patch diagram showing Drum Sequencer and Chorder into Humanizer and Piano, routed through Bitcrush, Audio Filter, Delay in tape mode, and Mixer to Audio Out](https://infinitedevices.org/assets/blog_lofi-hip-hop-beat-and-tape-piano-in-infinite.png)

## 1. Lay down a swung groove in Drum Sequencer

Start by setting your project tempo at the top of the window between `72 BPM` and `86 BPM`. Lo-fi beats work well at a relaxed, unhurried pace.

Drop three nodes onto a blank canvas: **Drum Sequencer**, **Mixer**, and **Audio Out**. Wire the audio output of **Drum Sequencer** into channel 1 of **Mixer**, and wire **Mixer** into **Audio Out**.

Inside **Drum Sequencer**, load kick, snare, and closed hi-hat samples into the first three lanes and shape a classic boom-bap pattern:

- **Place a laid-back kick and snare.** Put kicks on beats 1 and 3, add a quiet ghost kick just before beat 3, and place a soft, woody snare on beats 2 and 4.
- **Keep hi-hats simple.** Trigger closed hi-hats on every eighth note, then lower the velocity of every second hit so the hats sway instead of ticking like a metronome.
- **Dial in swing.** Turn up the **swing** knob on **Drum Sequencer** to around `0.20` to `0.35`. That nudges the off-beat hits slightly late, giving the whole groove an instant head-nod feel.
- **Soften the edges.** Pull the global **transient** knob slightly negative (`-0.15` to `-0.30`) and roll **decay** back a touch if the drums sound too sharp or modern.

## 2. Generate lush chords with Chorder and Humanizer

Lo-fi beats rely on extended jazz chords, such as minor sevenths and ninths, played with loose timing so they sound like real hands on keys.

Drop **Chorder**, **Humanizer**, and **Piano** onto the canvas above your drums.

1. Wire the note output of **Chorder** into **Humanizer**.
2. Wire **Humanizer** into the **notes** input of **Piano**.
3. Wire the audio output of **Piano** into channel 2 of **Mixer**.

Set **Chorder** to a minor or Dorian scale (for example, D minor or F minor) and pick a slow progression so each chord rings out for a full bar or two. Then open **Humanizer**:

- **Add micro-timing drift.** Turn **hu.time** up to `12 ms` to `22 ms`. Each note inside a chord now arrives at a slightly different instant, creating a natural strummed feel instead of a rigid block.
- **Vary note volume.** Set **hu.vel** around `15%` to `25%` so top notes and inner voices rise and fall gently on every bar.

## 3. Shape a warm electric keyboard in Piano

Open **Piano** and switch the **model** dropdown from `grand` to `rhodes` (or `wurlitzer` for a slightly barkier midrange). Switching to an electric model adapts the knobs to match classic tine and reed keyboards:

- **Soften the attack.** Pull **hardness** down around `0.25` to `0.40` so each chord blooms softly rather than biting.
- **Warm up the pickup.** Set **pickup** around `0.35` to `0.50` and **speaker** near `0.60` for a rounded, woody body.
- **Add gentle movement.** Turn **tremolo** up slightly (`0.15` to `0.25`) so the electric piano shimmers softly across the stereo field.
- **Let notes tail off smoothly.** Keep **decay** around `0.55` to `0.70` and **release** near `180 ms` to `300 ms` so chords overlap slightly as they change.

## 4. Add crunchy grit and roll off the highs

Digital synths and clean drum samples often sound too crisp for lo-fi. Two quick audio effects, **Bitcrush** and **Audio Filter**, take the sheen off without muddying the mix.

Place **Bitcrush** and **Audio Filter** between **Piano** and **Mixer** (or run your whole **Mixer** output through them if you want the drums and keys glued together in the same dusty texture):

- **Use Bitcrush sparingly.** Set **bits** to `12` or `10` (rather than extreme 4-bit distortion) and pull **downsample** down to `14000 Hz` or `18000 Hz`. Keep **mix** around `0.35` to `0.55` so you keep the warmth of the electric piano while adding a subtle nostalgic grain.
- **Tame the top end with Audio Filter.** Choose `lp 12` or `ladder` from the **type** dropdown, pull **freq** down to `2200 Hz` to `3800 Hz`, and keep **Q** low (`0.70` to `0.90`). Raising **drive** slightly (`0.15` to `0.25`) on `ladder` adds an extra layer of analogue warmth.

## 5. Create cassette wobble with Delay in tape mode

The signature lo-fi pitch drift does not require a dedicated vinyl plugin. The built-in **Delay** node includes a **tape** mode that emulates an ageing cassette deck.

Drop a **Delay** node after **Audio Filter** (on the **Piano** path, or on the main **Mixer** bus) and dial it in as a pitch-warble processor:

- **Short delay, full wet mix.** Untick **sync**, pull **time** all the way down to `1 ms` or `2 ms`, set **feedback** to `0%`, and turn **mix** to `1.00`. Because the delay is practically instant, you hear zero echo repeats, only the tape mechanism itself.
- **Switch on tape mode.** Tick **tape** in the bottom row to activate the tape controls.
- **Dial in wow and flutter.** Raise **wow** (`0.35` to `0.55`) for slow, sea-sick pitch bends, and add a touch of **flutter** (`0.15` to `0.30`) for faster cassette crinkle.
- **Add tape saturation.** Bring **saturation** up around `0.30` to `0.45` so loud chord peaks compress gently like hot magnetic tape.

If you want subtle room space behind the beat, drop a **Reverb** node on a second **Mixer** return or right before **Audio Out** with a short **decay** (`1.2 s` to `1.8 s`), high **damping** (`0.65`), and low **mix** (`0.18`).

## 6. Balance the mix and keep exploring

Use the faders on **Mixer** to tuck the dusty **Piano** chords slightly behind the kick and snare, then press record or tweak **Audio Filter** cutoff live as the beat loops.

Once you have a lo-fi groove running, you can expand it in a few directions:

- Build richer chord progressions by reading our guide to [generative melody and chords in Infinite](https://infinitedevices.org/blog/generative-melody-and-chords-in-infinite.html).
- Slice up dusty vinyl drum breaks using our walkthrough on how to [chop and remix a drum loop with Slicer](https://infinitedevices.org/blog/chop-and-remix-a-drum-loop-with-slicer.html).
- Explore more beat-making and sound-design workflows on the [musicians page](https://infinitedevices.org/musicians.html).

Ready to build your own lo-fi beat? [Download Infinite](https://infinitedevices.org/download.html) for macOS, Windows, or Linux, or try [Bitcrush Degrader](https://infinitedevices.org/library/bitcrush-degrader-fx.html) and [Analog Tape Warble](https://infinitedevices.org/library/analog-tape-warble-fx.html) in the [preset library](https://infinitedevices.org/library.html) right away.
