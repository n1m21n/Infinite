---
title: Make a hard techno rumble kick in Infinite
seo_title: Hard Techno Rumble Kick Guide | Infinite
description: Download a free rumble patch and learn how to make a hard techno rumble kick in Infinite with pitch drop, drive and long decay, no code needed.
date: 2026-12-31
category: creative
tags: [hard-techno, techno, kick, sound-design, beginners]
keywords: hard techno rumble kick, hard techno kick, free rumble kick patch, hard techno tutorial, warehouse techno bass
image: assets/blog_make-a-hard-techno-rumble-kick-in-infinite.png
image_alt: Hard techno rumble kick thumbnail with a 16-step kick pattern and saturated rumble waveform in Infinite
status: published
---

Hard techno keeps getting harder to ignore. Splice reports that the share of genre searches for hard techno grew by 27 percent year on year through 2026, and it is increasingly searched alongside techno itself. The sound that carries most of those tracks is not a lead or a vocal. It is the rumble kick: a hard, distorted kick drum with a long, rolling low end that fills the space between every hit, so the whole track feels like one continuous machine.

You do not need a sample pack or any code to make a hard techno rumble kick in [Infinite](https://infinitedevices.org/). We have put together a free starter patch called **Industrial Techno Warehouse Rumble Synth** that plays a driving 16-step kick pattern the moment you press play, with the pitch drop, the saturation and the long decay already dialled in.

## 1. Download and open the free rumble patch

Download the free [Industrial Techno Warehouse Rumble Synth](https://infinitedevices.org/library/industrial-techno-warehouse-rumble-synth.html) patch from the [Infinite patch library](https://infinitedevices.org/library.html), or grab the [direct .inf file](https://infinitedevices.org/assets/templates/industrial-techno-warehouse-rumble-synth.inf).

Open Infinite and choose **File > Open** to load the `.inf` file. Press the spacebar to start playback. Right away you will hear a low, weighty kick pattern that stays on a deep root note, answers with higher hits, then climbs at the end of the bar before dropping back down. Set your project tempo somewhere around 140 to 150 BPM and the pattern lands in classic hard techno territory, fast enough to feel urgent while the rumble still has room to roll between hits.

## 2. How the patch is wired

The patch stays small and readable, so you can see exactly where the rumble comes from:

1. **Note Sequencer** steps through 16 notes at quarter-beat spacing, so every step is a sixteenth note and the full pattern runs over one bar. Most steps sit on a low root note, with a few higher answers and a short climb in the last four steps. That shape is what makes the loop drive forward instead of sitting flat.

2. **Field Synth** makes the raw tone. Each note starts with a quick pitch drop, the classic kick drum thump, then settles into a deep sine tone. A saw layer runs underneath at the same pitch and adds the gritty, rolling body. A resonant low-pass filter opens with each hit and closes as it decays, and a saturation stage pushes the whole thing into the distorted warehouse character.

3. **Audio Out** sends the finished sound to your headphones or speakers.

4. **Shape** and **Output** draw the on-screen shape, and it pulses with the audio, so the patch has a simple visual side as well as the sound.

You can see every other sound, effect and visual module available in the app on the [nodes reference page](https://infinitedevices.org/nodes/).

## 3. Shape the rumble with four simple knobs

Click **Field Synth** to see the controls that shape the character of the kick. Leave the pattern playing while you turn each one slowly:

- **decay** sets how long each hit rings before it fades. It starts at 0.42, long enough that the tail of one kick is still rolling when the next one lands. That overlap is the rumble. Shorten it towards 0.20 for a tighter, punchier kick with clear gaps, or lengthen it past 0.60 when you want the low end to feel like a continuous wall.

- **drive** pushes the sound into saturation. It starts at 1.8, already firm and gritty. Lift it towards 2.5 or 3.0 for a more distorted, industrial edge, or pull it back towards 1.0 for a rounder, cleaner warehouse kick. Watch your levels as you do, since the low end is already loud.

- **cutoff** sets how bright the filter gets when a hit lands. It starts at 1800. Lower it for a darker, deeper rumble that leaves room for hats and stabs on top, or raise it when the kick needs to cut through a busy mix and the click of each hit needs to speak.

- **modRatio** sets the pitch of the saw layer against the sine body. At the starting value of 1.0 the two sit together as one thick tone. Small moves away from 1.0 change the texture of the rumble, from smooth and subby to rough and metallic, without changing the notes you play.

For a classic hard techno feel, try a long **decay**, a firm **drive**, and a **cutoff** low enough that the rumble stays under everything else. The kick should feel like it is leaning on the track, not just marking time.

## 4. Write your own driving pattern

Click **Note Sequencer** when you want the kick to follow your own idea. Hard techno patterns are simple and repetitive, so small changes go a long way:

- Keep most steps on the root note. The weight comes from staying low and steady, and the higher answer notes only work because they are the exception.

- Keep the short climb at the end of the bar, like this patch does. Those last few rising notes are what pull the loop back into the first step instead of letting it sit still.

- Try switching a few steps off to leave gaps. A short silence before a big hit makes that hit land harder, and it is the easiest way to add tension before a drop or a new section.

- Move the whole pattern to match your chord root when the harmony changes. Many hard techno tracks sit on one or two notes for minutes, so one strong pattern can carry a whole section.

If you prefer playing by hand, replace **Note Sequencer** with a MIDI keyboard and tap the pattern in yourself. The rumble controls work exactly the same either way, and short, even notes will keep the driving feel.

## 5. Sit the kick under hats, stabs and atmosphere

Once the rumble feels right, two quick additions turn this starter into the backbone of a track.

First, pair it with fast hats and a simple stab or chord loop. Our guide on [making a French house pumping bassline](https://infinitedevices.org/blog/make-a-french-house-pumping-bassline-in-infinite.html) covers the pumping, sidechained feel that also works under hard techno chords, and the same groove ideas work faster under a rumble kick.

Second, if your kick and bass start to blur together, read our guide on [how to sidechain bass to a kick drum in Infinite](https://infinitedevices.org/blog/sidechain-bass-to-kick-drum-in-infinite.html). A gentle dip on each kick keeps the low end clear, which matters even more when the rumble tail is this long.

This patch runs entirely on Infinite's built-in desktop audio engine and saves as a small `.inf` text file across macOS, Windows and Linux, with no third-party plugins needed. Infinite is still a young, open-source project and does not currently offer an AAX plugin version, though you can load VST3 and AU plugins directly alongside it.

## Try the patch now

Download the free [Industrial Techno Warehouse Rumble Synth](https://infinitedevices.org/library/industrial-techno-warehouse-rumble-synth.html) patch, open it in Infinite, and spend two minutes slowly adjusting **decay**, **drive** and **cutoff** while the pattern drives. When you land on a rumble you like, change a few sequencer notes to fit your track, save a copy of the `.inf` file, or record a loop straight to audio.
