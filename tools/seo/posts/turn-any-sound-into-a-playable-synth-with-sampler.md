---
title: Turn any sound into a playable synth in Infinite
seo_title: Turn Any Sound into a Synth | Infinite
description: Load or record any everyday sound into Sampler, trim the start and end handles, enable loop, and play melodies with MIDI Notes or Note Sequencer.
date: 2026-12-01
category: creative
tags: [beginners, sampler, sound design, synthesis, midi]
keywords: turn any sound into a synth, playable sampler instrument, Infinite sampler tutorial, sample pitch shifting
image: assets/blog_turn-any-sound-into-a-playable-synth-with-sampler.png
image_alt: Node patch diagram showing MIDI Notes and Note Sequencer wired into Sampler, through Chorus and Reverb to Audio Out
status: published
---

Some of the most memorable instruments in electronic music did not start in a synthesizer: they started as a tapped wine glass, a squeaky door hinge, a hummed vocal note, or a single plucked guitar string. When you turn any sound into a synth, you get a custom instrument with character that no factory preset can match.

In [Infinite](https://infinitedevices.org/), the **Sampler** node lets you drop in an audio file or record live from your microphone, trim down to the cleanest moment of the sound, and play it across a full keyboard in seconds with zero code.

![Node patch diagram showing MIDI Notes and Note Sequencer wired into Sampler, through Chorus and Reverb to Audio Out](https://infinitedevices.org/assets/blog_turn-any-sound-into-a-playable-synth-with-sampler.png)

## 1. Load or record your sound

Start with a blank canvas and drop two nodes: **Sampler** and **Audio Out**. Connect the audio output pin of **Sampler** to the audio input pin of **Audio Out** so you can hear what you are shaping right away.

There are two easy ways to get a sound into **Sampler**:

- **Load an audio file.** Click **Load...** at the top left of **Sampler** and pick any WAV, MP3, or AIFF file from your computer, or drag a clip straight from the Samples panel onto the node body.
- **Record straight into the node.** Drop an **Audio In** node to the left of **Sampler**, connect it to the **record in** pin on **Sampler**, and click **Record**. Tap a glass, hum a note, or pluck a string, then click **Stop** when you have a clean take.

Click **Audition** at the top of **Sampler** (or click directly on the waveform) to preview the sound on its own without needing a sequence running.

## 2. Trim the waveform and loop the sustain

Raw recordings usually have a bit of silence at the front or an uneven tail at the end. Look at the waveform inside **Sampler** and drag the two vertical edge handles to frame the cleanest slice of the audio:

1. Drag the **start** handle right up to the moment the sound begins so there is no sluggish delay when you press a key.
2. Drag the **end** handle inward to cut off background room noise or trailing clicks.
3. Click the **loop** button at the top right of **Sampler** if you want held notes to sustain instead of stopping when the waveform reaches the end.
4. Raise **fade in** and **fade out** slightly (around `10 ms` to `40 ms`) so every pass through the loop blends smoothly without a click at the seam.

If you want an eerie, swelling texture, toggle **rev** to play the slice backwards, or turn on **p-p** (ping-pong) so the playhead glides forward and back across the waveform. Adjusting **decay** shapes how long the note fades out after you release a key.

## 3. Play chords and melodies across the keyboard

Once your slice sounds clean, wire up a note source to the **notes** input pin on **Sampler**:

- **Use a MIDI keyboard.** Drop a **MIDI Notes** node on the left and connect its note output to **notes** on **Sampler**.
- **Use your computer keyboard.** Drop a **Keyboard** node and wire it into **Sampler** so you can play notes right from your laptop keys.
- **Let a pattern play for you.** Drop a **Note Sequencer** node and connect it to **Sampler** to audition melodies hands-free while you tweak knobs.

By default, middle C (C4) plays your sample at its original speed and pitch. Playing higher keys speeds the sample up for brighter tones, while lower keys slow it down into deep bass and warm, woody textures. If your original sound was recorded in a different key, use **pitch** (in semitones) and **finetune** (in cents) on **Sampler** to bring it in tune with the rest of your track.

## 4. Add Chorus, Delay, and Reverb for width

A raw single-mic recording can sound narrow on its own. Inserting one or two effects between **Sampler** and **Audio Out** turns a tiny household sound into a wide studio instrument:

- **Chorus** adds gentle stereo shimmer and makes mono recordings feel double-tracked. Keep **mix** around `0.25` to `0.40` for a subtle sheen.
- **Delay** creates rhythmic echoes that stay locked to your project tempo. Try a dotted-eighth repeat with **bounce** turned on so echoes pan left and right.
- **Reverb** places the instrument in a lush acoustic space. Raise **size** and **decay** for ambient pads, or keep them short for a snappy pluck.

For extra movement, drop an **LFO** node above **Sampler** and drag a cable from its output onto the modulation dot next to **start** or **finetune**. A slow wave keeps long held notes shifting gently so no two chords sound identical.

If you want to build a full rhythm section under your new instrument, our guide to [making your first beat and synth bassline](https://infinitedevices.org/blog/make-your-first-beat-and-synth-bassline.html) shows how to pair a drum groove with a bassline, and [stretching a sample into an ambient pad](https://infinitedevices.org/blog/stretch-a-sample-into-an-ambient-pad.html) explores extreme long-form textures with **PaulStretch**. You can also browse more audio workflows on the [musicians page](https://infinitedevices.org/musicians.html).

Ready to turn your favourite recordings into playable instruments? [Download Infinite](https://infinitedevices.org/download.html) for macOS, Windows, or Linux, or open a starter patch in the [preset library](https://infinitedevices.org/library.html) to try **Sampler** right away.
