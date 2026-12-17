---
title: Layer and blend videos, images, and text in Infinite
seo_title: Layer & Blend Videos, Images, and Text | Infinite
description: Learn how to layer videos, images, and text in Infinite using Blend, Layer Stack, Fit, Switcher, and Output nodes with no code required.
date: 2026-12-17
category: creative
tags: [vj, visuals, compositing, beginners, live]
keywords: layer and blend videos, blend modes live visuals, vj compositing nodes, layer stack text overlay, beginner vj tutorial
image: assets/blog_layer-and-blend-videos-images-and-text-in-infinite.png
image_alt: Node patch diagram showing Video, Image Source, and Text nodes layered through Fit, Blend, Layer Stack, and Switcher into Output in Infinite
status: published
---

Live visuals rarely come from a single video clip. Most VJ sets, lyric videos, and stream overlays are built from simple layers stacked together: a looping background texture, a piece of artwork or footage over the top, a bright title, and a clean way to switch between clips on the beat.

In [Infinite](https://infinitedevices.org/), you can **layer videos** and graphics on the same node canvas you use for sound, without writing any code or fighting a timeline. Each visual source plugs into a compositing node, and the combined picture flows straight to your preview window or projector.

![Node patch diagram showing Video, Image Source, and Text nodes layered through Fit, Blend, Layer Stack, and Switcher into Output in Infinite](https://infinitedevices.org/assets/blog_layer-and-blend-videos-images-and-text-in-infinite.png)

## 1. Load your visual layers with Video and Image Source

Start with two or three visual building blocks on the canvas:

1. **Add a background clip.** Open the **Source** menu and drop a **Video** node onto the canvas, then pick a looping clip from your drive. Keep **loop** ticked so the clip repeats seamlessly, and adjust **speed**, **start**, and **end** if you only want a short section. If the clip has a soundtrack you do not need, untick **audioEnabled**.
2. **Add a second graphic layer.** Drop an **Image Source** node beside it for a logo, illustration, or texture with a transparent background. You can also use a **Shape** or **Noise** node if you want built-in generative patterns.
3. **Preview the result.** Connect your layer to an **Output** node from the **Utility** menu so you can see every change live in the viewport.

## 2. Match different shapes and sizes with Fit

When you combine widescreen video, square album art, and vertical phone clips, their edges rarely line up on their own. Dropping a **Fit** node (from **Compositing**) between a source and your mixer solves this before you start blending.

Use the **mode** dropdown on **Fit** to choose whether the clip stretches, fits inside the frame with borders, or fills the frame and crops the excess. If you want to nudge a logo or portrait into a corner, use **offset X** and **offset Y**, or lower **bg opacity** so the empty space stays transparent rather than solid black.

## 3. Combine two layers with Blend

Once your two sources are ready, use a **Blend** node from the **Compositing** menu to mix them together:

- **Wire the background and foreground.** Connect your base **Video** to the first input of **Blend**, and your second **Video** or **Image Source** to the second input.
- **Pick a blend mode.** Click the **mode** dropdown on **Blend** to test how the two images interact. **Screen** and **Add** are great for glowing overlays because dark areas disappear and bright areas shine through. **Multiply** darkens the picture with the top layer's shadows, while **Overlay** boosts contrast and colour saturation.
- **Dial in the balance.** Drag **opacity** between 0 and 1 to fade the top layer in smoothly. Ticking **linear light** gives cleaner, more natural highlights when mixing bright colours.

## 4. Stack three or more layers cleanly with Layer Stack

Chaining five **Blend** nodes in a row can clutter your canvas. When you want to combine up to four layers at once, use **Layer Stack** instead.

Plug your base background into slot **A**, then add textures, artwork, and titles into **B**, **C**, and **D**. **Layer Stack** composites from the bottom up, so **A** sits at the back and **D** sits in front. Each slot has its own **mode** dropdown, **opacity** slider, and **linear light** toggle, plus a shared **fit** dropdown at the top for mismatched resolutions. If you change your mind about layer order, grab a layer's header strip and drag it up or down to swap its position without rewiring any cables.

## 5. Add crisp titles and overlays with Text

Whether you are displaying a track title, a venue name, or live lyrics, the **Text** node in **Source** gives you clean typography that composites straight over your video.

1. **Choose a font and size.** Pick a typeface from **font** and adjust **size**, **tracking**, and **line spacing** until it reads clearly from across the room.
2. **Position it on screen.** Use **pos x**, **pos y**, and **align** to place the text in the centre or lower third.
3. **Make it pop over busy footage.** Raise **outline** to add a crisp border around the letters, or tick **outline only** for hollow wireframe lettering.
4. **Composite it last.** Plug **Text** into the top slot of **Layer Stack** (or a final **Blend** node set to **Normal**) so your video effects sit underneath the words rather than blurring them.

## 6. Cut or crossfade between clips with Switcher

During a live set, you often want to alternate between several video loops without dragging cables around. The **Switcher** node in **Compositing** takes multiple visual inputs and cycles between them automatically or on command.

Plug two, three, or four **Video** or **Image Source** nodes into **Switcher**. Set **unit** to beats or bars, choose how often it changes with **every**, and raise **crossfade** slightly if you prefer smooth dissolves over hard cuts. If you want to trigger clips yourself, tick **manual** and use the **slot** slider (or map a MIDI controller to it) to jump straight to any clip.

## 7. Bring the composite to life with gentle motion

Once your layers are stacked, a tiny bit of movement makes the whole patch feel alive. Drop an **LFO** or **Audio Analyze** node from **Modulators** and drag a cable from its output pin onto the modulation dot beside **Blend** **opacity**, **Text** **size**, or **Fit** **offset X**.

When you are ready to show your work on a second monitor, stage screen, or stream, route the final **Output** to a **Projection**, **Syphon Out**, or **NDI Out** node.

## Next steps for your visuals

- Learn how to drive layer opacity and size from music in [make your first audio-reactive visual](https://infinitedevices.org/blog/make-your-first-audio-reactive-visual.html).
- Turn your composite into a looping mirror effect in [video feedback and kaleidoscope loops in Infinite](https://infinitedevices.org/blog/video-feedback-kaleidoscope-loop-in-infinite.html).
- Send your finished canvas to a live screen or OBS in [send visuals to a projector or OBS in Infinite](https://infinitedevices.org/blog/send-visuals-to-a-projector-or-obs-in-infinite.html).

Ready to build your first layered visual set? [Download Infinite](https://infinitedevices.org/download.html) for macOS, Windows, or Linux, or try a ready-made visual patch in the [preset library](https://infinitedevices.org/library.html).
