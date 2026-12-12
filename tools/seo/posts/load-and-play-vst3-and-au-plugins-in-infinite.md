---
title: Load and play VST3 and AU plugins in Infinite
seo_title: Load VST3 & AU Plugins Tutorial | Infinite
description: Learn how to scan, load, play, and automate third-party VST3 and Audio Unit instruments and effects in Infinite using the Plugins panel and Plugin node.
date: 2026-12-13
category: creative
tags: [beginners, vst3, au, plugins, music production]
keywords: load vst3 plugin, vst3 and au plugins, infinite plugin node, play vst instrument, free vst3 host
image: assets/blog_load-and-play-vst3-and-au-plugins-in-infinite.png
image_alt: Node patch diagram showing MIDI In and Step Sequencer into a VST3 instrument Plugin node, routed through an effect Plugin node and Reverb into Audio Out
status: published
---

If you already own favourite third-party synthesisers, samplers, or effect plugins, you do not have to leave them behind when you open a modular canvas. You can load VST3 plugins on macOS, Windows, and Linux, as well as Audio Unit (AU) plugins on macOS, directly alongside built-in instruments, drum sequencers, and visual generators.

In [Infinite](https://infinitedevices.org/), every hosted instrument or effect sits on the canvas as a **Plugin** node. That means you can wire a **MIDI In** keyboard or **Step Sequencer** into a VST3 synth, pass its sound through an AU reverb or delay, and even wiggle plugin knobs automatically with an **LFO**, all in one clear patch. (Note that Infinite hosts VST3 and AU plugins; AAX is not supported.)

![Node patch diagram showing MIDI In and Step Sequencer into a VST3 instrument Plugin node, routed through an effect Plugin node and Reverb into Audio Out](https://infinitedevices.org/assets/blog_load-and-play-vst3-and-au-plugins-in-infinite.png)

## 1. Find your plugins in the browser

Start by opening the **Plugins** panel in the browser on the left side of the window. Infinite scans your system plugin folders automatically, and you can refresh the list any time with **Rescan plugins** if you have just installed something new.

- **Search by name or maker.** Type part of a plugin name or manufacturer into the **search plugins...** box to narrow down a large collection in seconds.
- **Filter by format or type.** Use the filter strip to show only VST3 or AU entries, or sort by name and favourites.
- **Star your go-to tools.** Right-click any plugin row and choose **Add to favourites** so your daily instruments and effects stay easy to reach.

## 2. Drag a plugin onto the canvas

There are two quick ways to load a plugin into your patch:

1. **Drag and drop from the Plugins panel.** Grab any entry from the **Plugins** list and drop it onto an empty spot on the canvas. Infinite creates a **Plugin** node with that instrument or effect already loaded.
2. **Start from an empty Plugin node.** Add a **Plugin** node from the **Audio Effects** menu, then drag a plugin from the **Plugins** panel directly onto the node body. You can also right-click a row in the **Plugins** panel and click **Add**.

Once loaded, the status line at the top of the **Plugin** node shows the plugin's name, whether it is an **instrument** or an **effect**, and how many parameters you have mapped to the canvas.

## 3. Play a VST3 or AU instrument

If you loaded a synthesiser, piano, or drum plugin, you need two cables to hear it: notes going in and audio coming out.

- **Send notes into the plugin.** Add a **MIDI In** node (for a hardware keyboard) or a **Step Sequencer** or **Chorder** node (for pattern playback). Wire its note output pin into the **notes** input pin on your **Plugin** node.
- **Send audio to your speakers.** Wire the audio output pin of the **Plugin** node into **Audio Out**, or into a **Mixer** channel if you are layering multiple instruments.
- **Open the plugin's own window.** Click the **open** button on the **Plugin** node to bring up the plugin's native interface. Pick a preset, tweak its oscillators or filter, and click **close** when you want a tidy canvas again.

If you hear nothing when you press a key, check that **MIDI In** has your controller selected and that **bypass** is switched off on the **Plugin** node.

## 4. Process audio through effect plugins

Loading an effect plugin such as a compressor, tape saturator, or algorithmic reverb works the same way, except you patch audio into the audio input pin instead of notes.

- **Insert an effect in a chain.** Wire the audio output of an **Analog** synth, **Sampler**, or instrument **Plugin** node into the audio input pin of your effect **Plugin** node, then wire the effect's output to **Mixer** or **Audio Out**.
- **Compare dry and wet.** Click **bypass** on the **Plugin** node header to hear your sound with and without the effect at any time.
- **Combine with built-in nodes.** Because every plugin is just another node on the canvas, you can place a built-in **Audio Filter**, **Bitcrush**, or **Reverb** before or after a third-party VST3 without setting up extra buses.

## 5. Map plugin knobs and automate them

One of the biggest perks of hosting plugins on a modular canvas is that any control inside a VST3 or AU window can be modulated by other nodes.

1. Click **open** on the **Plugin** node so you can see the plugin's own knobs.
2. Turn on **configure** on the **Plugin** node header.
3. Touch or drag any dial or slider inside the plugin window. That parameter immediately appears as a slider on the **Plugin** node body, complete with its own modulation pin.
4. Turn off **configure** when you have mapped the knobs you want.

If a particular plugin control does not respond when you touch it, use the **map a parameter** dropdown right below the header, pick the parameter name from the list, and click **map**.

Now drop an **LFO** or **Envelope Follower** node onto the canvas and drag a modulation cable into your newly mapped parameter pin. You can make a VST3 filter sweep in time with your tempo, duck an AU reverb whenever your kick drum hits, or drive a synth parameter from live audio.

## 6. Save, swap, and keep exploring

When you save your patch, Infinite stores both your cable routing and the internal state of every loaded VST3 and AU plugin inside the project file. If you want to try a different effect in the same spot later, click **unload** on the **Plugin** node and drop a replacement onto it without rewiring the rest of your patch.

Once your first plugin chain is running, you can take it further with a few related guides:

- Connect a keyboard or pad controller cleanly using our [hardware MIDI and controller mapping guide](https://infinitedevices.org/blog/hardware-midi-and-controller-mapping-in-infinite.html).
- Drive third-party synth knobs from cameras, audio envelopes, and custom curves in [modulate any VST3 or AU plugin with LFOs, audio and visuals](https://infinitedevices.org/blog/modulate-vst3-plugins-with-visuals-and-lfos.html).
- Discover more instrument and mixing workflows on the [musicians page](https://infinitedevices.org/musicians.html).

Ready to patch your own plugins? [Download Infinite](https://infinitedevices.org/download.html) for macOS, Windows, or Linux, or explore ready-made synth and effect patches in the [preset library](https://infinitedevices.org/library.html).
