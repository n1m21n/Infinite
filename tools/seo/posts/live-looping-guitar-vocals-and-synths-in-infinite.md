---
title: Live looping guitar, vocals, and synths in Infinite
seo_title: Live Looping Guitar, Vocals, and Synths | Infinite
description: Learn how to set up tempo-synced live looping in Infinite using Audio In, Looper, Delay, Reverb, and foot-switch or pad triggers with zero code.
date: 2026-12-04
category: creative
tags: [beginners, live looping, looper, audio in, performance]
keywords: live looping in infinite, audio looper daw tutorial, live loop guitar and vocals, synced looper node, beginner live looping setup
image: assets/blog_live-looping-guitar-vocals-and-synths-in-infinite.png
image_alt: Node patch diagram showing Audio In wired into Looper, Delay, Reverb, and Audio Out, with Drum Sequencer feeding a Mixer for synced live looping
status: published
---

Live looping lets a solo player build a full arrangement from scratch in front of an audience or in a bedroom studio. You lay down a rhythmic chord progression, layer a vocal harmony or bassline on top, then solo over the groove while the loop keeps turning. You do not need a dedicated hardware pedalboard or any coding skills to build a tight, tempo-synced looping rig.

In [Infinite](https://infinitedevices.org/), you can wire a complete live looping setup in a minute using **Audio In**, **Looper**, **Mixer**, **Delay**, **Reverb**, and **Audio Out**. Because **Looper** locks to the project tempo, your overdubs stay aligned with drum machines and synths instead of drifting out of time after eight bars.

![Node patch diagram showing Audio In wired into Looper, Delay, Reverb, and Audio Out, with Drum Sequencer feeding a Mixer for synced live looping](https://infinitedevices.org/assets/blog_live-looping-guitar-vocals-and-synths-in-infinite.png)

## 1. Connect your microphone, guitar, or synth

Start with a blank canvas and drop four audio nodes from left to right: **Audio In**, **Looper**, **Reverb**, and **Audio Out**.

1. Click the input dropdown on **Audio In** and choose your audio interface channel, such as **Input 1 (Mono)** for a guitar or vocal microphone, or **Stereo (1+2)** for a hardware synth.
2. Adjust the input gain on **Audio In** (and your interface preamp) so your loudest playing sits comfortably below clipping.
3. Wire the audio output of **Audio In** into **Looper**.
4. Wire **Looper** into **Reverb** (or place **Delay** before **Reverb** for space), then wire the output into **Audio Out**.

If you want to hear your instrument immediately while setting levels, tick **thru** on **Looper**. That passes your live input straight through to **Audio Out** even before you record your first loop. (If you are already monitoring directly through your audio interface, leave **thru** unticked to avoid doubling the sound.)

## 2. Set Looper for tight, bar-synced takes

The secret to stress-free live looping is letting the software handle the exact start and stop points so you can focus on playing. Look at the bottom row of **Looper**:

- **Pick a take length.** Open the **take** dropdown and choose a musical length such as `2 bars` or `4 bars`. When a fixed length is selected, **Looper** records for that exact span and automatically switches straight into playback on the downbeat. Leave **take** on `free` if you want to end the loop manually by pressing **Play** or **Rec** again.
- **Turn on sync.** Tick **sync** so recording and playback wait for the next bar boundary before kicking in. You can press **Rec** a beat early, and **Looper** arms itself cleanly until beat one arrives.
- **Soften loop edges.** Set **fade in** and **fade out** to around `5 ms` to `15 ms`. A short crossfade prevents tiny clicks where the end of a sustained chord meets the start of the loop.

## 3. Record, overdub, and fix mistakes on the fly

Across the top of **Looper**, five buttons control your performance: **Rec**, **Play**, **Dub**, **Clear**, and **Undo**.

1. Press **Space** to start the transport, then click **Rec** just before the bar you want to start playing. When the bar lands, play your rhythm part.
2. Once the loop length finishes, **Looper** begins repeating your take cleanly and the **Play** button stays lit.
3. Click **Dub** to layer a second part over the top, such as a lead melody, percussion tap on an acoustic guitar body, or a vocal harmony. Click **Dub** again when you want to stop adding layers while the loop keeps playing.
4. If a layer misses the pocket, click **Undo** to remove the last overdub without stopping the music. Click **Clear** when you are ready to wipe the buffer and start a fresh section.

You can also play with the **speed**, **pitch**, and **finetune** sliders after recording. Dropping **speed** to `0.50x` turns a bright plucked guitar loop into a half-speed, octave-down texture underneath your live playing.

## 4. Add drums and hands-free triggers

Looping feels much steadier when you have a pulse behind you. Drop a **Drum Sequencer** and a **Mixer** onto the canvas, wire **Drum Sequencer** into channel 1 of **Mixer**, and wire your **Looper** chain into channel 2 of **Mixer** before **Audio Out**. With **sync** enabled on **Looper**, every recorded bar locks to the **Drum Sequencer** grid.

For hands-free control while holding a guitar or playing keys, connect a MIDI foot controller or pad controller:

- Drop **Macro Trigger** nodes (or map MIDI notes directly) and wire their outputs into the **Rec**, **Play**, **Dub**, or **Undo** gate pins along the top of **Looper**.
- Right-click any **Looper** button or slider to map a hardware pedal or knob, just as covered in our guide to [hardware MIDI and controller mapping in Infinite](https://infinitedevices.org/blog/hardware-midi-and-controller-mapping-in-infinite.html).

## 5. Build a full live set

Once your looping chain is working, you can expand it in any direction:

- Add a stereo echo before **Reverb** using **Delay**, or try the [Ambient Piano Tape Flutter Delay](https://infinitedevices.org/library/ambient-piano-tape-flutter-delay-fx.html) preset for warm repeats.
- Pair your live audio with reactive graphics by following our guide to [making your first audio-reactive visual](https://infinitedevices.org/blog/make-your-first-audio-reactive-visual.html).
- Explore more live performance and synthesis workflows on the [musicians page](https://infinitedevices.org/musicians.html).

Ready to build your own looping rig? [Download Infinite](https://infinitedevices.org/download.html) for macOS, Windows, or Linux, or browse ready-made effects chains like [Ambient Piano Cloud Reverb](https://infinitedevices.org/library/ambient-piano-cloud-reverb-diffusion-fx.html) in the [preset library](https://infinitedevices.org/library.html).
