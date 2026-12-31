# Crumble: one surface that is solid, rough and loose grains

A 3D node. Wire a shape through **Crumble** into **Render 3D** (engine: Path trace). The shape stays whole in one
place, turns rough, then falls into loose grains. Knobs say how big the grains are, how far the crumbling has
gone, where it starts and how ragged the front is, and any modulator or sound band can drive them.

## The idea, and where it comes from

J. Aguerre, *ReCache-GPIS: Realization Caching for Fast GPU Path Tracing of Stochastic Geometry*,
arXiv 2612.25430. A shape is the zero set of

    f(p) = g(p) - sigma(p) * n(p)

g is built from the shape's mean distance field, n is noise with unit variance and the correlation
exp(-d^2 / 2 l^2), made by sparse convolution, and sigma says how far the surface may wander. Where sigma is
small the surface is a rough solid; where it is large and the distance term grows away from the shape, it breaks
into separate grains.

### What this takes from the paper, and what it does not

| Paper | Here |
|---|---|
| Sparse convolution noise, kernel cut at 3l/sqrt(2) | Same |
| Static mean in a 3D texture, noise cached and traced with empty-space skipping and a root finder | Same shape of work |
| One realization per sample, averaged | **One frozen realization** (the paper's own animation route) |
| Noise rebuilt per sample on adaptive tiles, in the band only, in CUDA | One periodic 128^3 noise volume, built once; no tiles |
| Length scale l varies over space | **l is one value per shape**; sigma, the thinning and a second half-size grain vary |
| Interval bounds per voxel, two-level DDA | A bound from the mean's distance, then steps limited by the noise's largest slope, then 8 bisections |

Because the realization is frozen, there is no soft "cloud of possible surfaces": every picture is one exact
surface made of hard grains. That is also why nothing is blurred.

The thinning term, the front, the sag, the ragged edge, the second grain size and the colours of the loose sand
are ours, not the paper's.

### Not checked

- The paper's code is not public, so nothing here was compared with it.
- Its figures were read as captions and text only, not looked at.
- The two methods it builds on (Xu et al. 2025, Chen et al. 2026) were not read.
- Its timings and error numbers (RTX 4080 SUPER, CUDA) were not reproduced and say nothing about a Mac.
- Our noise's correlation was measured against the formula; the *appearance* was not compared with any GPIS
  renderer.

## How it is put together

| Part | File |
|---|---|
| The surface and its trace on the CPU, and a slow brute-force trace | `src/core/GrainSurface.{h,cpp}` |
| Check of fast against brute force | `src/core/GrainSurfaceCheck.cpp` (target `grain-check`) |
| The node | `src/nodes/CrumbleNode.{h,cpp}` |
| The same surface in the path tracer's shader | `src/nodes/Render3DGrain.h` |
| Shader against CPU check | `INFINITE_GRAINTEST=1` (`src/app/selftest/GrainTests.cpp`) |

The node passes the mesh through and only tags it, so Transform, Material and every modifier still work before or
after it. Render 3D builds a distance field from the final mesh (again only when the mesh changes), puts a box in
its ray tree for that shape, and marches the grain surface inside it. Sound changes only uniforms, so a moving
knob costs no rebuild.

## Limits

- Path trace engine only. The raster view and the other engines draw the plain mesh.
- One crumbling shape per Render 3D; a second one is drawn plain.
- The shape needs faces that enclose a volume. An open sheet has no inside.
- While a knob moves in the live view, each frame is one noisy sample; it sharpens when the knob rests.
- Grain size is one value per shape.

## Numbers

Measured values are in `ci/` (written by the CI run that made the pictures) and summed up in `RESULTS.md`.
