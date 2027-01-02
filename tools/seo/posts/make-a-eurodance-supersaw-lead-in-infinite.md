---
title: Make a eurodance supersaw lead in Infinite
seo_title: Eurodance Supersaw Lead Guide | Infinite
description: Download a free supersaw patch and learn how to make a eurodance supersaw lead in Infinite with detuned saws, a resonant filter and no code.
date: 2027-01-02
category: creative
tags: [eurodance, supersaw, lead, sound-design, beginners]
keywords: eurodance supersaw lead, supersaw lead tutorial, free supersaw patch, eurodance lead synth, detuned saw lead
image: assets/blog_make-a-eurodance-supersaw-lead-in-infinite.png
image_alt: Eurodance supersaw lead thumbnail with a 16-step octave lead pattern and detuned saw waveform in Infinite
status: published
---

Some sounds never really leave, they just wait for the next generation to find them. Splice reports that eurodance search share grew by more than 80 percent year on year through 2026, a real revival of the big, bright, hands-in-the-air sound of 90s European dance music. The centre of that sound is simple: a eurodance supersaw lead playing a short, catchy riff over a four-on-the-floor kick.

You do not need a sample pack or any code to make a eurodance supersaw lead in [Infinite](https://infinitedevices.org/). We have put together a free starter patch called **Classic Trance Supersaw Anthem Lead Synth** that plays a bouncing 16-step lead riff the moment you press play, with the detuned saws, the resonant filter and the short, punchy decay already dialled in. The same recipe powers eurodance, classic trance and a lot of modern pop hooks.

## 1. Download and open the free supersaw patch

Download the free [Classic Trance Supersaw Anthem Lead Synth](https://infinitedevices.org/library/classic-trance-supersaw-anthem-lead-synth.html) patch from the [Infinite patch library](https://infinitedevices.org/library.html), or grab the [direct .inf file](https://infinitedevices.org/assets/templates/classic-trance-supersaw-anthem-lead-synth.inf).

Open Infinite and choose **File > Open** to load the `.inf` file. Press the spacebar to start playback. Right away you will hear a bright, wide lead riff that jumps up an octave and back down again, the classic anthem shape. Set your project tempo somewhere around 132 to 140 BPM and the pattern sits in classic eurodance territory, fast enough to feel urgent while the riff stays easy to sing along to.

## 2. How the patch is wired

The patch stays small and readable, so you can see exactly where the width and the bounce come from:

1. **Note Sequencer** steps through 16 notes at quarter-beat spacing, so every step is a sixteenth note and the full pattern runs over one bar. The notes keep returning to a low home note, then leap up an octave and step back down. That octave jump is the oldest trick in eurodance, and it works because the ear hears the high notes as the hook and the low notes as the anchor.

2. **Field Synth** makes the tone. Three saw waves play the same note, one in the centre and one detuned slightly sharp and flat on either side. Stacking detuned saws like this is the supersaw recipe: no single wave is wide on its own, but together they chorus against each other and fill the whole stereo field. A resonant low-pass filter then shapes the brightness, opening a little further at the start of each note before settling back.

3. **Audio Out** sends the finished sound to your headphones or speakers.

4. **Shape** and **Output** draw the on-screen shape, and it pulses with the audio, so the patch has a simple visual side as well as the sound.

You can see every other sound, effect and visual module available in the app on the [nodes reference page](https://infinitedevices.org/nodes/).

## 3. Shape the lead with five simple knobs

Click **Field Synth** to see the controls that shape the character of the lead. Leave the pattern playing while you turn each one slowly:

- **detune** sets how far apart the three saw waves sit. It starts at 0.40, wide and shimmering without turning seasick. Lower it towards 0.15 for a tighter, more focused lead that sits neatly in a busy mix, or raise it towards 0.8 when you want the full festival wash where the note feels like a wall rather than a line.

- **cutoff** sets how bright the low-pass filter gets. It starts at 0.65, open and glossy. Lower it for a rounder, more retro lead that leaves room for vocals on top, or raise it when the riff needs to cut through a loud kick and bass. Small moves go a long way here, since the filter also opens with each note.

- **resonance** sets how much the filter emphasises the edge of the cutoff. It starts at 0.45, enough to give the lead a vocal, slightly nasal bite. Lower it for a smoother, softer pad-like lead, or raise it towards 0.8 for the squelchy, whistling edge you hear in a lot of 90s dance records. Watch your levels as you raise it, since the peak can jump out.

- **decayTime** sets how long each note rings before it fades. It starts at 0.38, short enough that the sixteenth notes stay separate and bouncy. Shorten it further for a tight, plucky riff with clear gaps, or lengthen it past 0.8 when you want the notes to melt together into a soaring, held anthem line.

- **drive** pushes the sound into gentle saturation. It starts at 0.35, warm but clean. Pull it back towards 0.1 for a glassy, polished lead, or lift it towards 0.7 for a grittier edge that helps the riff hold its own against distorted kicks.

For a classic eurodance feel, try a wide **detune**, a bright **cutoff**, and a **decayTime** short enough that you can hear every step of the riff. The lead should feel like it is grinning at you, not hiding behind the drums.

## 4. Write your own anthem riff

Click **Note Sequencer** when you want the riff to follow your own chords. Eurodance riffs are simple and repetitive, so small changes go a long way:

- Keep the octave jump. A low home note answered by the same note an octave up is the signature move, and it makes even a three-note idea sound like a hook.

- Stay inside one scale. This patch moves around a minor scale, which is why the high notes feel emotional rather than random. Pick four or five notes from your chord and reuse them in different orders instead of wandering.

- Repeat the first half, then change the ending. The pattern here plays its idea twice, and the second time the last few notes climb higher. That small lift at the end is what pulls the loop back into the first step.

- Try switching a few steps off to leave gaps. A short silence before the octave jump makes the jump land harder, and it is the easiest way to add tension before a drop or a chorus.

If you prefer playing by hand, replace **Note Sequencer** with a MIDI keyboard and play the riff yourself. The detune and filter controls work exactly the same either way, and short, even notes will keep the eurodance bounce.

## 5. Sit the lead over a pumping track

Once the riff feels right, two quick additions turn this starter into the top line of a track.

First, give it something to bounce against. Our guide on [making a French house pumping bassline](https://infinitedevices.org/blog/make-a-french-house-pumping-bassline-in-infinite.html) covers the offbeat bass movement that also drives eurodance, and the same pumping feel works at eurodance tempo under a supersaw lead.

Second, if you want the chords underneath to move as well, read our guide on [turning chords into an arpeggio](https://infinitedevices.org/blog/turn-chords-into-an-arpeggio-in-infinite.html). A gentle arpeggio under a wide lead is a classic pairing, as long as the arpeggio stays quieter than the hook.

This patch runs entirely on Infinite's built-in desktop audio engine and saves as a small `.inf` text file across macOS, Windows and Linux, with no third-party plugins needed. Infinite is still a young, open-source project and does not currently offer an AAX plugin version, though you can load VST3 and AU plugins directly alongside it.

## Try the patch now

Download the free [Classic Trance Supersaw Anthem Lead Synth](https://infinitedevices.org/library/classic-trance-supersaw-anthem-lead-synth.html) patch, open it in Infinite, and spend two minutes slowly adjusting **detune**, **cutoff** and **decayTime** while the riff bounces. When you land on a lead you like, change a few sequencer notes to fit your chords, save a copy of the `.inf` file, or record a loop straight to audio.
