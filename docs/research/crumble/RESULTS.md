# Crumble: results

## Pictures (`pictures/`)

| File | Shape, material, light |
|---|---|
| `gilded_knot.png` | torus knot, gold, dark studio |
| `stone_word.png` | the word SAND, pale stone, low sun; the D has gone entirely to grains |
| `jade_drop.png` | jade |
| `blue_bottle.png` | blue, on a light backdrop |
| `monolith.png` | a slab under warm light |
| `porcelain.png` | porcelain on teal |
| `star_core.png` | dark scene with a bright core |
| `knot-strip.png` | one gold knot crumbling to a song, left to right, top to bottom |

Stills are 1280x960 at 96 samples. The strip is 800x600 at 64 samples, 6 s at 2 frames a second; 12 frames were
rendered and 11 are in the strip (the step that cuts the movie into pictures lost one; not looked into). The song
is synthesised by `patches/make_sound.py` (run it before rendering `knot.strip.inf`). Its level drives **crumble**
and its high band drives **scatter**, through Audio Analyze and ordinary modulation.

Small grains read as sand (the knot). Large grains read as droplets or rubble (the word).

## Checks (measured in CI, `ci/`)

- Fast CPU trace against a slow brute-force trace of the same shape, 5 cases of 2000 rays: hit or miss differs
  on 0.05 to 0.55 % of rays, median depth error 0.0002 grains or less, 0.06 to 0.94 % off by over half a grain.
- Shader against the CPU trace, 4 cases: 0.00 % hit or miss difference, median 0.0000 grains.
- Noise correlation within 0.015 of the Gaussian the method asks for; variance 0.948 (wanted 1).

## Speed

None of this was measured on a Mac or on any GPU. The CI machines have no GPU: OpenGL ran in software
(llvmpipe) on 4 cores.

| What | Time |
|---|---|
| Noise volume, built once | 0.45 s |
| Distance field, 25,600 triangles (again only when the mesh changes) | 1.3 s |
| CPU trace, one core | 19 to 41 microseconds per camera ray |
| Shader, 512x512, one sample: whole rough / half / all loose / fine grains with sag | 0.33 / 0.60 / 0.88 / 3.0 s |
| Still, 1280x960, 96 samples | 64 to 120 minutes |
| Strip, 12 frames, 800x600, 64 samples | 80 minutes |

## What a live version on a Mac needs

1. A measurement: run `INFINITE_GRAINTEST=1` on the Mac. It checks the shader against the CPU on Apple's driver
   and prints the time per sample. Without that number nobody can say whether it is live.
2. A way to spend less per frame while sound moves it: a live frame is one noisy sample, at whatever resolution
   the Mac can hold. No blur or denoise was added.
3. If OpenGL 4.1 is too slow: the grain march ported to the Metal renderer (not done; Crumble draws the plain mesh
   in every engine but Path trace).
