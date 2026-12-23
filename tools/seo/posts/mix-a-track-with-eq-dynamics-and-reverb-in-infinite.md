---
title: Mix a track with EQ, compression, and reverb in Infinite
seo_title: Mix a Track with EQ & Reverb | Infinite
description: Learn how to balance drums, bass, and synths in Infinite using Mixer, EQ, Dynamics, Reverb, and Limiter for a clear, punchy mix.
date: 2026-12-15
category: creative
tags: [beginners, mixing, eq, compression, reverb]
keywords: mix a track, mixing synths and drums, infinite mixer eq dynamics, modular audio mixing, beginners mixing guide
image: assets/blog_mix-a-track-with-eq-dynamics-and-reverb-in-infinite.png
image_alt: Node patch diagram showing Drum Sequencer, Analog bass, and Analog pad routed through EQ, Dynamics, Mixer, Reverb, Limiter, Audio Meter, and Audio Out
status: published
---

Getting a drum pattern, a bassline, and a synth pad playing together is exciting, until everything piles up in the middle and sounds muddy. Learning how to mix a track in [Infinite](https://infinitedevices.org/) does not require a studio console or years of ear training. Because every instrument and effect is a visible node on the canvas, you can build a clean, balanced mix step by step and see exactly where each sound goes.

In this guide, you will wire a simple three-part patch: drums, bass, and a synth pad. You will balance their levels and stereo width with **Mixer**, carve out mud with **EQ**, glue the groove together with **Dynamics**, add space with **Reverb**, and protect your speakers with **Limiter** and **Audio Meter**.

![Node patch diagram showing Drum Sequencer, Analog bass, and Analog pad routed through EQ, Dynamics, Mixer, Reverb, Limiter, Audio Meter, and Audio Out](https://infinitedevices.org/assets/blog_mix-a-track-with-eq-dynamics-and-reverb-in-infinite.png)

## 1. Set up your mixer and balance levels

Before reaching for any effects, give every sound its own fader. Drop a **Mixer** node onto the canvas and use the **channels** `-` and `+` buttons to set it to **3** inputs.

- **Wire your instruments into the mixer.** Connect your **Drum Sequencer** (or **Drums**) to channel **1**, your **Analog** bass to channel **2**, and your **Analog** pad or chords to channel **3**.
- **Balance the faders first.** Pull all three faders down, then bring the drums up until they sit comfortably around the middle of the strip meter. Raise the bass until it supports the kick without swallowing it, and tuck the pad in behind both.
- **Create width with pan.** Leave the drums and bass in the centre (`0.00`), and nudge the pad slightly left or right with **pan 3**, or widen it later with reverb. Use the **S** (solo) and **M** (mute) buttons on any channel to check two instruments against each other.

If you have not built a beat and bassline yet, follow our [first beat and synth bassline guide](https://infinitedevices.org/blog/make-your-first-beat-and-synth-bassline.html) first, then come back to this patch.

## 2. Clear space with EQ

Most beginner mixes sound boxy or crowded because bass notes and synth pads fight over the same low frequencies. An **EQ** node lets you trim away the frequencies an instrument does not need.

1. Place an **EQ** node between your **Analog** pad and channel **3** of the **Mixer**.
2. Select band **1** on the **EQ** node and switch its **type** dropdown to a high-pass filter.
3. Sweep **freq** up to around 150 Hz to 200 Hz while listening to the full mix. You will hear the low rumble disappear from the pad, leaving room for the kick drum and bassline to breathe.
4. Watch the live spectrum curve behind the **EQ** graph. If the pad still sounds harsh in the upper mids, select band **2**, set it to a peak filter, and pull **gain** down by 2 dB or 3 dB around the crowded area.

You can place a second **EQ** on your bass channel to tame any sub-rumble below 30 Hz or brighten its top edge slightly so it stays audible on small laptop speakers.

## 3. Glue the mix with Dynamics

Compression helps quiet details stay clear while keeping sudden drum hits from jumping out of the speakers. In Infinite, the **Dynamics** node handles both gentle track levelling and mix-bus glue.

- **Tame a jumpy instrument.** Place a **Dynamics** node after your drum or bass **EQ**. Lower **threshold** until the gain-reduction meter dips by 2 dB to 4 dB on the loudest hits, with **ratio** around `3.0:1` to `4.0:1`.
- **Keep the punch.** Set **attack** to 15 ms or 20 ms so the sharp click of a kick or snare passes through before the compressor clamps down, and set **release** around 80 ms to 120 ms so the level recovers before the next beat.
- **Glue the whole mix.** Place another **Dynamics** node right after the **Mixer** output. Switch **style** to **Bus**, use a gentle `2.0:1` **ratio**, and turn on **sc hpf** so the kick drum's sub-bass does not pump the whole track. Turn **warm** on if you want subtle saturation, and adjust **makeup** so the volume matches when you click **bypass**.

For a stronger rhythmic pumping effect between kick and bass, try our [sidechain bass to kick drum tutorial](https://infinitedevices.org/blog/sidechain-bass-to-kick-drum-in-infinite.html).

## 4. Add depth with Reverb

**Reverb** puts dry electronic sounds into a shared room, making them feel like one cohesive track rather than separate layers.

- **Keep reverb off the low end.** Adding reverb directly to a kick drum or sub-bass blurs the groove. Instead, place **Reverb** after your pad **EQ**, or wire a copy of your pad and snare into a dedicated **Reverb** node and route its output to channel **4** on the **Mixer**.
- **Dial in a clean space.** Start with **size** around `0.50`, **decay** around `1.50 s`, and **damping** around `0.40` so bright tails soften naturally instead of ringing.
- **Leave the front clear.** Raise **predelay** to 20 ms or 30 ms so the dry note speaks clearly before the reverb bloom arrives, and use **mix** to blend just enough space that you miss it when bypassed.

## 5. Protect the master with Limiter and Audio Meter

Before sending your mix to **Audio Out**, place a **Limiter** node followed by an **Audio Meter** node at the end of your chain.

- **Set a safe ceiling.** On **Limiter**, set **threshold** around `-1.0 dB` and **release** around `60 ms` to `100 ms`. Raise **in gain** gently only if your mix is too quiet, watching the gain-reduction meter so it only catches the tallest peaks rather than squashing the whole track.
- **Check your levels.** Watch **Audio Meter** during the loudest section of your track. If the bars stay healthy without pinning at the top, your mix is ready to record or export.

Ready to try this chain on your own music? [Download Infinite](https://infinitedevices.org/download.html) for macOS, Windows, or Linux, or open a starter patch from the [preset library](https://infinitedevices.org/library.html) and wire in your own **EQ**, **Dynamics**, and **Reverb**.
