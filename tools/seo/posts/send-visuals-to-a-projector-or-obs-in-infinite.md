---
title: Send visuals to a projector, OBS, or VJ app in Infinite
seo_title: Projector, Syphon, and NDI Output in Infinite | Infinite
description: Learn how to send live visuals from Infinite to a projector, second screen, OBS, or Resolume using Output, Projection, Syphon Out, and NDI Out.
date: 2026-12-09
category: creative
tags: [beginners, vj, projection mapping, syphon, ndi]
keywords: send visuals to a projector, syphon out infinite, ndi out vj, projection mapping corner pin, live visuals obs
image: assets/blog_send-visuals-to-a-projector-or-obs-in-infinite.png
image_alt: Node patch diagram showing Shape wired through Projection into Output for a fullscreen projector display, and split to Syphon Out and NDI Out for OBS or a VJ mixer
status: published
---

Building a reactive visual patch on your laptop screen is only half the fun. Sooner or later you want to send visuals to a projector on a club wall, route a clean feed into OBS for a livestream, or hand your visuals over to Resolume or MadMapper during a set.

In [Infinite](https://infinitedevices.org/), you do not need extra screen-capture hacks or complicated routing tools. You can open a dedicated fullscreen window directly from **Output**, warp your image onto a tilted wall with **Projection**, or share a live texture straight into another app using **Syphon Out** and **NDI Out**.

![Node patch diagram showing Shape wired through Projection into Output for a fullscreen projector display, and split to Syphon Out and NDI Out for OBS or a VJ mixer](https://infinitedevices.org/assets/blog_send-visuals-to-a-projector-or-obs-in-infinite.png)

## 1. Open a fullscreen projector window from Output

The fastest way to put your patch on a second monitor or projector is the **Output** node you already use at the end of your visual chain.

1. Connect your visual chain (for example **Shape**, **Feedback**, or **Blend**) into **Output**.
2. Right-click the **Output** node and choose **Open in new window**.
3. Right-click **Output** again, open the new window submenu, and pick your projector or external monitor under **Display**.
4. Choose **Fullscreen** in the same submenu so the feed fills the screen without title bars or menus.

Your main Infinite canvas stays on your laptop so you can keep tweaking knobs and wiring nodes while the audience only sees the clean visual feed. If you are building a multi-screen rig, you can even place more than one **Output** node in your patch and open one projector window per **Output**.

If you are using a transparent visual over a desktop or another window, the same submenu also offers **Transparent window** when not in fullscreen mode.

## 2. Fit visuals onto an angled wall with Projection

Projectors rarely sit squarely in front of a flat screen. When a projector is mounted off to the side or pointed up at a wall, your picture stretches into a trapezoid.

Drop a **Projection** node between your last visual effect and **Output** to line it up in seconds:

- **Pick a test pattern first.** Change **pattern** from `Off` to `Grid`, `Crosshairs`, `ColorBars`, or `Combined`. This overlays crisp alignment lines over your live output so you can see the edges of the wall clearly.
- **Drag the four corners.** Leave **mode** on `Corner Pin (Perspective)` and drag the corner handles directly in the **Projection** preview until the grid lines sit flush with your wall, screen, or stage prop.
- **Use Mesh Grid for curved surfaces.** Switch **mode** to `Mesh Grid` and raise **grid X** and **grid Y** if you are projecting onto a column, fabric backdrop, or uneven surface.
- **Match your projector resolution.** Keep **match input res** unticked and set **width** and **height** to match your projector (such as `1920` by `1080`), or tick **match input res** to follow your upstream nodes automatically.

When the corners line up, set **pattern** back to `Off` to reveal your live visuals. If you ever want to start over, click **Reset Corners** or **Reset All**, or use **Flip H** and **Flip V** when a projector is ceiling-mounted or shooting from behind a rear-projection screen.

## 3. Share visuals to OBS or Resolume with Syphon Out

If you want to layer Infinite visuals inside OBS, Resolume, TouchDesigner, or MadMapper on the same computer, **Syphon Out** sends frames directly between apps on your graphics card with virtually no delay.

1. Add a **Syphon Out** node next to your **Output** node.
2. Drag a second cable from your final visual node (or from **Projection**) into the `in` socket on **Syphon Out**.
3. Click the text field at the top of **Syphon Out** and give your feed a clear name, or leave the default `Infinite Output`.

Once connected, **Syphon Out** displays `Broadcasting` along with the current resolution. On macOS it publishes as a standard Syphon server, and on Windows the exact same **Syphon Out** node publishes as a Spout sender. Note that Syphon and Spout texture sharing is unavailable on Linux.

In OBS, add a Syphon Client (macOS) or Spout2 Capture (Windows) source and pick `Infinite Output` from the list.

## 4. Send visuals across a network with NDI Out

When your visuals run on one laptop and your streaming rig or lighting desk sits on another machine, **NDI Out** sends the feed over your local wired or wireless network.

1. Install the free NDI runtime from `ndi.video` if **NDI Out** tells you the runtime is not found.
2. Drop an **NDI Out** node into your patch and wire your visual chain into its `in` socket.
3. Name your stream in the text box (default `Infinite`).

**NDI Out** works on macOS, Windows, and Linux. Keep in mind that **NDI Out** sends video only, not audio, and a wired gigabit Ethernet connection gives much smoother frame rates than busy venue Wi-Fi.

## 5. Next steps for your live visual rig

Now that your visuals can leave the canvas cleanly, you can build a complete live show around them:

- Wire **Audio In** and **Analyze** into your patch by following our beginner guide to [make your first audio-reactive visual](https://infinitedevices.org/blog/make-your-first-audio-reactive-visual.html).
- Create glowing trails and mirror tunnels with our guide to a [video feedback kaleidoscope loop](https://infinitedevices.org/blog/video-feedback-kaleidoscope-loop-in-infinite.html).
- See more stage and performance workflows on the [VJs page](https://infinitedevices.org/vjs.html).

Ready to test it on a second screen? [Download Infinite](https://infinitedevices.org/download.html) for macOS, Windows, or Linux, or open [Cyber Tunnel](https://infinitedevices.org/library/cyber-tunnel.html) and [Hyperbolic Kaleidoscope](https://infinitedevices.org/library/hyperbolic-kaleidoscope.html) from the [preset library](https://infinitedevices.org/library.html) to try a live patch right away.
