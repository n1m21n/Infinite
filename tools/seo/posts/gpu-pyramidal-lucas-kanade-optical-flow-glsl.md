---
title: GPU pyramidal Lucas-Kanade optical flow in GLSL 150
seo_title: GPU Pyramidal Lucas-Kanade Optical Flow | Infinite
description: How Infinite's Optical Flow node computes dense 16-bit motion vectors on the GPU with pyramidal Lucas-Kanade, separable box filters, and regularised 2x2 solves.
date: 2026-12-15
category: product
tags: [optical flow, glsl, computer vision, compositing, gpu]
keywords: pyramidal lucas-kanade, gpu optical flow glsl, real time motion vectors, optical flow fluid simulation, opengl optical flow
image: assets/blog_gpu-pyramidal-lucas-kanade-optical-flow-glsl.png
image_alt: Pipeline diagram of Infinite's Optical Flow node showing luma pyramid downsampling, separable box-filtered structure tensor, iterative residual warp, and GL_RGBA16F vector output
status: published
---

Real-time video effects often need to know not just what colour a pixel is, but where it is moving. Without dense motion vectors, a fluid simulation cannot follow a dancer across a camera feed, a feedback loop cannot advect ink along a drummer's hands, and a displacement map has to fall back on static noise. Recent open-source engine discussions on GitHub around soundtrack analysis channels, signal-graph node meters, and offscreen GPU present modes highlight the same constraint: analysis passes must run inside a tight per-frame budget without stalling the render loop or allocating textures on every tick.

In [Infinite](https://infinitedevices.org/), the **Optical Flow** node (`OpticalFlowNode` in the Compositing palette) solves this directly on the GPU using Bouguet's pyramidal Lucas-Kanade algorithm in OpenGL GLSL 150. It outputs dense 16-bit floating-point motion vectors (`GL_RGBA16F`) ready to drive **Fluid**, **Displace**, or custom shaders in [Field](https://infinitedevices.org/blog/field-language-write-what-a-node-does.html), with quarter-resolution 1080p execution budgeted under `2 ms` per cook.

![Pipeline diagram of Infinite's Optical Flow node showing luma pyramid downsampling, separable box-filtered structure tensor, iterative residual warp, and GL_RGBA16F vector output](https://infinitedevices.org/assets/blog_gpu-pyramidal-lucas-kanade-optical-flow-glsl.png)

## Luma pyramids and half-float dynamic range

`OpticalFlowNode` divides the input dimensions by `1` (`full`), `2` (`half`), or `4` (`quarter`, the default), clamping the working size to at least `16 x 16`. Before building the pyramid, `kLumaFrag` converts the incoming RGB texture to scalar luma and scales it by `16.0`:

```glsl
vec4 c = texture(uSrc, vUv);
float l = dot(c.rgb, vec3(0.299, 0.587, 0.114));
fragColor = vec4(l * 16.0, 0.0, 0.0, 1.0);
```

That `16.0` multiplier is a deliberate half-float safeguard. Spatial gradients on smooth video are often small (`0.01` or less in `[0, 1]` luma), and squaring them for the structure tensor would push `Ix * Ix` toward `1e-4`, where 16-bit half-float (`GL_RGBA16F`) precision begins to quantise. Scaling luma by `16.0` lifts squared gradients by `256x`, keeping the tensor comfortably inside half-float mantissa range without overflowing.

From level `0`, `kDownFrag` builds up to `kMaxLevels = 6` mip levels (`levels` parameter from `1` to `6`) using bilinear sampling at each `2 x 2` block centre. Pyramid construction stops early if `min(width, height)` drops below `32` pixels, ensuring the coarsest level retains enough spatial support for a stable gradient window.

## Separable structure tensors in O(R)

Lucas-Kanade assumes brightness constancy over a local `(2R + 1) x (2R + 1)` neighbourhood of radius `R` (`window` from `1` to `6`). At each pyramid level, `kGradFrag` computes central-difference spatial gradients `Ix` and `Iy` on the previous frame's luma texture and stores the outer-product terms `(Ix * Ix, Ix * Iy, Iy * Iy)`.

Because the previous frame's spatial gradients do not depend on the current flow estimate, `OpticalFlowNode` computes and sums the structure tensor only once per level, outside the iteration loop. Instead of sampling `(2R + 1)^2` texels in a single 2D shader, `kBoxFrag` runs two separable 1D passes (`uStep = (1, 0)` into `mWorkY[l]`, then `uStep = (0, 1)` into `mTensor[l]`):

```glsl
for (int i = -uR; i <= uR; i++)
   s += texelFetch(uSrc, clamp(p + uStep * i, ivec2(0), sz - 1), 0);
```

Separating the box filter drops texture fetches per pixel from `169` to `26` at `window = 6`, keeping cost linear in `R`.

## Coarse-to-fine residual warping and regularisation

Processing proceeds from the coarsest level `used - 1` down to `0`. On the first iteration of a level below the top, `kResidFrag` samples the coarser level's flow field and scales it by `lw[l] / lw[l + 1]` (roughly `2.0`) to form an initial guess `g`. On subsequent iterations (`iterations` from `1` to `6`, default `2`), it samples this level's own ping-ponged flow buffer `mFlow[l][cur]`.

`kResidFrag` warps the current frame's luma by `g * uTexel`, takes the temporal residual `it = texture(uCur, vUv + g * uTexel).r - i0`, and outputs `(Ix * it, Iy * it)`. That vector passes through the same separable `kBoxFrag` sum before `kSolveFrag` solves the `2 x 2` normal equations:

```glsl
float a = t.x + uEps, c = t.z + uEps, m = t.y;
float det = a * c - m * m;
vec2 d = vec2(0.0);
if (det > 1e-12)
   d = -vec2(c * b.x - m * b.y, a * b.y - m * b.x) / det;
float len = length(d);
if (len > 1.5) d *= 1.5 / len;
fragColor = vec4(g + d, 0.0, 1.0);
```

Two details prevent blow-ups on real footage:

1. **Tikhonov regularisation (`uEps`)**: Adding `epsPerTap * (2R + 1)^2` with `epsPerTap = 0.5` to the diagonal entries `a` and `c` pulls un-textured or noisy flat regions smoothly toward zero instead of amplifying camera sensor grain.
2. **Per-step clamp (`1.5` px)**: Restricting each Newton-Raphson update `d` to at most `1.5` level pixels stops steep local linearisations from overshooting across edges.

## Half-float vector output and downstream patching

In the final pass (`kOutFrag`), the finest flow field is scaled by `(inW / workW) * gain` so the output always reports motion in **input pixels per frame**, regardless of whether `resolution` is `full`, `half`, or `quarter`.

- **Raw (`vectors`) view**: Writes `R = dx`, `G = dy`, `B = speed`, `A = 1.0` to `GL_RGBA16F`. This is the format expected by **Fluid**'s `force` input (described in our [real-time GLSL fluid simulation post](https://infinitedevices.org/blog/real-time-fluid-simulation-in-glsl.html)) and **Displace**.
- **Colour view**: Maps vector angle `atan(f.y, f.x) / 2pi` to HSV hue and `1.0 - exp(-speed * 0.5)` to brightness for quick visual inspection.

There are clear boundaries to keep in mind. On the very first frame, or immediately after a resolution or level-count change, `Optical Flow` outputs zero because no previous frame exists. Static sources and paused patches also output zero, and because Lucas-Kanade relies on local brightness constancy, sudden global exposure jumps or blank areas without texture are damped toward zero by `uEps`.

## Accuracy and frame-time gates

Infinite's compositing self-test suite (`CompAudit.cpp`) verifies `OpticalFlowNode` on every build by shifting a known test pattern by sub-pixel and multi-pixel offsets (`0.5` to `7` px) across `full`, `half`, and `quarter` resolutions. Raising `epsPerTap` from `2.6e-4` to `0.5` reduced mean endpoint error on a `3.2 px` shift from `0.6 px` to `0.29 px`, and the suite gates every resolution at under `0.5 px` mean endpoint error while benchmarking 1080p cook times against a `2 ms` budget.

To try it yourself, patch **Video** or **Video In** into **Optical Flow** (`view = vectors`) and connect the output into **Fluid**'s `force` pin with the same video feeding `image`. You can [download Infinite](https://infinitedevices.org/download.html) or explore ready-made motion and compositing patches in the [patch library](https://infinitedevices.org/library.html).
