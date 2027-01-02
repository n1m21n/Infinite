---
name: infinite-patch-authoring
description: "Write, check and render Infinite .inf patch files headless. Use when the user asks for a patch file, or to change, debug or render one. Inside Infinite's Terminal (INFINITE_SESSION set) edit the open window with infinite-live-session instead."
---

## When to use (full scope)

Write, check and render Infinite patches (.inf text files) headless, without the UI. Use whenever the user asks you to build, change or debug an Infinite patch, wire nodes, add modulation, or render a frame, video or audio measurement from a patch file.

Inside Infinite's Terminal (`INFINITE_SESSION` is set) the user means the window they have open: use the `infinite-live-session` skill and its live verbs, and write a file only when they ask for one.

# Authoring Infinite patches headless

A patch is a line-based text file. You write it, Infinite checks it and renders it, and you read
the result back as JSON. Never guess a node's name, keys, slots or ranges: ask the binary.

`Infinite` below is the executable: `build/Infinite.app/Contents/MacOS/Infinite` on macOS,
`Infinite.exe` on Windows, `Infinite` on Linux. On Linux there is no display, so put
`xvfb-run -a` in front of every render (`E_NO_DISPLAY` means you forgot).

## The loop (do every step, in order)

1. **Describe** - `Infinite --describe "<type>" --json out.json`. Read the type's `params`
   (key, default, min, max, dropdown options), `inputs` (slot names) and `outputs`. Do this for
   every node type you use. Not from memory.
2. **Write** - the smallest patch that could work. Leave every parameter you do not change at its
   default; a node needs only the keys you set.
3. **Lay out and annotate** - a node with no `pos` spawns at 0,0, so a hand-written patch opens as one
   stacked pile. Always finish with `python3 tools/patch-layout.py patch.inf`: Picture / Sound /
   Modulation bands, left to right by wiring depth, sized per node type. The layout is always landscape
   (each band about 16:9, tall columns wrap); never write `pos` lines yourself and never leave a patch as one
   tall vertical column. Always add `Comment` nodes
   (`node N Compositing Comment`, `s text ...`, `f width`, `f height`): one header per band
   (`# band Picture` on the line before the node) and one beside every node a user would want explained
   (`# near <id>`); the tool places them. Check with `python3 tools/patch-layout-preview.py patch.inf box.png`
   (no GUI needed). New SIZES entries go in the tool when a type overlaps its neighbours.
4. **Validate** - `Infinite --validate patch.inf`. Strict by default: warnings are errors too.
   Fix until the exit code is 0. Every error carries a line number and a hint. Never tell the user a
   patch works, and never hand it over, before this passes: skipping it is how users end up debugging.
5. **Explain and compare to intent** - `Infinite --explain patch.inf`. It prints the graph that
   was actually built. Read it against what the user asked for: is every wire you wrote there,
   is every node you expect reachable from an Output or Audio Out, is any parameter still at a
   default you meant to change? A patch can validate and still be the wrong patch.
6. **Look and listen** - `Infinite --frame patch.inf 0,1,2 dir/ --contact-sheet sheet.png` for
   pictures, `Infinite --audio-summary patch.inf out.json` for sound. Read `frame_stats` and
   `audio_summary` from the status line before you open any file.
7. **Fix** - change the patch, go back to step 4. Change one thing at a time.
8. **Render** - `Infinite --render patch.inf out.mp4 [--start S] [--duration S] [--fps N]`.

A full showcase or template-library patch (two bands, arrangement, Session scenes, media folder) follows the same loop plus extra checks: see `showcase.md` next to this file (repo only).

## Reading the result

The last line of stdout is one JSON object: `ok`, `mode`, `frames`, `fps`, `size`, `audio`,
`elapsed_ms`, `files`, `warnings[]`, `errors[]`, plus `frame_stats[]` (`--frame`) or
`audio_summary` (`--audio-summary`). Each issue is `{code, message, line, node, hint}`.

| Exit | Means |
|---|---|
| 0 | ok |
| 2 | bad command line (`E_USAGE`) |
| 3 | the patch does not load or validate; read `errors[0]` |
| 4 | refused: a hardware source (camera, microphone, MIDI) cannot render headless |
| 5 | rendering failed (`E_RENDER`, `E_NO_DISPLAY`) |
| 6 | timeout (raise `--timeout`) |

## The format in one screen

```
infinite-patch 1
node <index> <category> <type name>
  id <word>                 optional name you can use instead of the index
  f <key> <float>   i <key> <int or option name>   b <key> <0|1>
  c <key> <r> <g> <b>       s <key> <text to end of line>
end
cable <dst> <slot> <src>    image          geo <dst> <slot> <src>   geometry, camera, light
aud   <dst> <slot> <src>    audio          note <dst> <slot> <src>  notes
mod <dst> <param|key> <src> <srcOutput> <polarity> <depth> <centre>
expr <dst> <param|key> <expression>        glob <name> <expression>
```

- Wires read destination first: `cable out 0 shape` = "Output slot 0 is fed by shape".
- Names work everywhere an index does: node `id`s, slot names (`input`, `input_2`, ...), and a
  parameter's saved key in `mod`/`expr` (`mod shape sizeX lfo 0 0 1 0.5`).
- Free text (type names, strings, expressions) is always last on its line.
- Full reference: `docs/reference/patch-format.md`. Three verified starting points live in
  `assets/examples/authoring/` (image, audio, modulation).

## Rules that bite

- **Defaults rule.** Omit what you do not change. Never copy every key of a node into a patch.
- **No sigils.** Field and expression code uses bare names (`P.y += bass * 2`), never `@P.y`.
  Field kernels: see the `infinite-field-language` skill.
- **Field `param`s are not modulatable headless.** `mod scene myParam ...` fails `E_BAD_KEY` (only
  width/height/animate are keyed). Animate Field code from `t` inside the kernel, and drive the rest of
  the chain (bloom, lensdistortion, Trails, audio effects) from LFOs/`Audio Analyze`. To keep audio and
  picture locked, give the LFO and the kernel the same period (kernel `sin(6.2832*t/12)` = LFO `rateBeats 24` at 120 bpm).
- **Field kernels: unroll loops** (generate repeated blocks from Python) and declare no `param`s you cannot
  reach. Check brightness with `frame_stats.mean_luma` (aim ~0.1-0.3 for dark-ground art); Trails in
  Screen/Add mode accumulates to white, use Max. `--frame` times are seconds. A generator script like
  `art/prism/gen_prism.py` is the easiest way to iterate.
- **A missing key is today's default.** Leave out what you do not change: modulators get fps-independent
  maths and seeded S&H, samplers play at the right pitch on every device rate, and so on. Only a node with
  a `flags` line, in a file with no `rev 5` line, loads as a patch the GUI saved before those fixes; if
  you write `flags` (to bypass a node), put `rev 5` on the line after the header. LFO/Random
  `i rateMode`: 1 synced to `f rateBeats`, 2 `f rateHz`. LFO `i phaseMode`: 0 transport, 1 free,
  2 retrigger (`trig` input).
  Always write `f seed <n>` on Random and on an S&H LFO: without it the seed is the session's next
  spawn number, so a render and the GUI can differ.
- **Bypass.** A node with two or more inputs never bypasses; a bypassed node does not cook.
  `flags 0 1 0 0` on such a node raises `W_BYPASS_IGNORED`.
- **Something must be reachable.** An image needs an `Utility Output`; sound needs an
  `Utility Audio Out` or an Output with audio wired in.
- **Animate inside the patch.** Use modulator nodes, `mod`, `expr` and `glob`. Do not render a
  frame at a time with edited parameters.
- **One-input merge nodes** (Blend, Layer Stack, Mixer) with an empty input dim rather than fail:
  `W_OPEN_INPUT`. Wire every input.

## Troubleshooting

| Symptom | Look at |
|---|---|
| Black frame, `W_BLACK_FRAME` | `--explain`: is the Output's image slot wired (`W_OUTPUT_EMPTY`)? Is the source's size or colour zero? Is a node upstream bypassed? |
| Silent audio, `W_SILENT` | is an `Audio Out` reachable from a synth? Do the notes reach the synth (`note` wire)? Is a volume or gain at 0? |
| `W_UNUSED_NODE` | the node reaches no Output or Audio Out: wire it in or delete it |
| `E_KIND_MISMATCH` | the source and destination slot kinds differ (image into an audio slot); `--describe` lists each slot's kind |
| `E_BAD_KEY` / `E_BAD_VALUE` | misspelled control key or dropdown option; the hint names the nearest valid one |
| `E_HARDWARE_SOURCE` (exit 4) | the patch has a camera, microphone or MIDI source; replace it with a file or generator |
| `E_NO_DISPLAY` (Linux) | run under `xvfb-run -a` |

## Node facts

Everything below is generated from `Infinite --describe --json` by `tools/gen-patch-skill.py`.
Do not edit between the markers; run the script. Use the `node` line exactly as shown (category
first, then the type name), then `--describe "<type>"` for parameters.

<!-- generated:begin -->
414 node types. `node <index> <category> <type>`; inputs are `slot name:kind`, outputs `label:kind`; `p` is the number of saved parameters; `bypass` marks single-input nodes that can be bypassed.


### 3D

| Type | Inputs | Outputs | p | Notes |
|---|---|---|---|---|
| `3D View` | none | out:image | 94 | bypass |
| `Armature` | in:geometry, path:geometry | out:geometry | 86 |  |
| `Array` | geo:geometry, guide:geometry | out:geometry | 90 | bypass |
| `Arrow 3D` | texture:image | out:geometry | 52 | bypass |
| `Audio Displacement` | geo:geometry, audio:audio | out:geometry | 32 |  |
| `Audio Ribbon` | input:audio | out:geometry | 23 | bypass |
| `Bake` | geo:geometry | out:image | 4 | bypass |
| `Bevel` | geo:geometry, guide:geometry | out:geometry | 90 | bypass |
| `Camera` | fit_to:geometry | out:camera | 29 | bypass |
| `Capsule` | texture:image | out:geometry | 52 | bypass |
| `Cloth` | geo:geometry, collider:geometry, wind:geometry | out:geometry | 44 |  |
| `Cone` | texture:image | out:geometry | 52 | bypass |
| `Cube` | texture:image | out:geometry | 52 | bypass |
| `Curve` | none | out:geometry | 33 | bypass |
| `Curve Ops` | curve:geometry | out:geometry | 9 | bypass |
| `Cylinder` | texture:image | out:geometry | 52 | bypass |
| `Decimate` | geo:geometry, guide:geometry | out:geometry | 90 | bypass |
| `Delaunay Mesh` | points:geometry | out:geometry | 4 | bypass |
| `Delete` | geo:geometry, guide:geometry | out:geometry | 90 | bypass |
| `Delete Selected` | geo:geometry, guide:geometry | out:geometry | 90 | bypass |
| `Depth Projection` | depth:image, color:image | out:geometry | 35 |  |
| `Difference` | geo_a:geometry, geo_b:geometry, geo_c:geometry, geo_d:geometry | out:geometry | 29 |  |
| `Disc` | texture:image | out:geometry | 52 | bypass |
| `Displacement` | geo:geometry, texture:image | out:geometry | 31 |  |
| `Distribute Points in Grid` | none | out:geometry | 8 | bypass |
| `Distribute Points on Faces` | geo:geometry | out:geometry | 22 | bypass |
| `Dodecahedron` | texture:image | out:geometry | 52 | bypass |
| `Edit Mesh` | geo:geometry | out:geometry | 1 | bypass |
| `Explode` | geo:geometry, guide:geometry | out:geometry | 90 | bypass |
| `Extrude` | geo:geometry, guide:geometry | out:geometry | 90 | bypass |
| `Extrude Selected` | geo:geometry, guide:geometry | out:geometry | 90 | bypass |
| `Feedback 3D` | seed:geometry, loop:geometry | out:geometry | 0 |  |
| `Field Modifier` | geo:geometry | out:geometry | 11 | bypass |
| `Field Primitive` | none | out:geometry | 14 | bypass |
| `Forest` | terrain:geometry | out:geometry | 21 | bypass |
| `Fur` | geo:geometry, guide:geometry | out:geometry | 90 |  |
| `Gear 3D` | texture:image | out:geometry | 52 | bypass |
| `Geometry` | texture:image | out:geometry | 52 | bypass |
| `Group 3D` | geo_a:geometry, geo_b:geometry, geo_c:geometry, geo_d:geometry, geo_e:geometry, geo_f:geometry, geo_g:geometry, geo_h:geometry | out:geometry | 10 |  |
| `HDRI` | none | out:environment | 62 | bypass |
| `Helix` | texture:image | out:geometry | 52 | bypass |
| `Icosphere` | texture:image | out:geometry | 52 | bypass |
| `Image to Points` | input:image | out:geometry | 10 | bypass |
| `Inset` | geo:geometry, guide:geometry | out:geometry | 90 | bypass |
| `Instance on Points` | points:geometry, shape:geometry, cloud:geometry | out:geometry | 25 |  |
| `Intersect` | geo_a:geometry, geo_b:geometry, geo_c:geometry, geo_d:geometry | out:geometry | 29 |  |
| `Join Geometry` | geo_a:geometry, geo_b:geometry, geo_c:geometry, geo_d:geometry | out:geometry | 29 |  |
| `Klein Bottle` | texture:image | out:geometry | 52 | bypass |
| `L-System` | none | out:geometry | 21 | bypass |
| `Light` | none | out:light | 32 | bypass |
| `Liquid` | source:geometry, collider:geometry, wind:geometry, walker:geometry | out:geometry | 31 |  |
| `Mapping` | geo:geometry | out:geometry | 12 | bypass |
| `Material` | geo:geometry, albedo:image, roughness:image, metallic:image, normal:image, ao:image, emission:image, clearcoat:image, sheen:image, opacity:image, transmission:image, specular:image, field:image, layer:geometry, mask:image | out:geometry | 53 |  |
| `Merge by Distance` | geo:geometry | out:geometry | 1 | bypass |
| `Mesh to Edges` | geo:geometry | out:geometry | 28 | bypass |
| `Mesh to Faces` | geo:geometry | out:geometry | 28 | bypass |
| `Mesh to Points` | geo:geometry | out:geometry | 28 | bypass |
| `Metaballs` | cloud:geometry | out:geometry | 34 | bypass |
| `Mirror` | geo:geometry, guide:geometry | out:geometry | 90 | bypass |
| `Mobius Strip` | texture:image | out:geometry | 52 | bypass |
| `Model 3D` | texture:image | out:geometry | 346 | bypass |
| `Normals` | geo:geometry, guide:geometry | out:geometry | 90 | bypass |
| `Null 3D` | geo:geometry | out:geometry | 0 | bypass |
| `Ocean` | texture:image | out:geometry | 30 | bypass |
| `Octahedron` | texture:image | out:geometry | 52 | bypass |
| `Particle System` | emit:geometry, wind:geometry, collider:geometry | out:geometry | 36 |  |
| `Plane` | texture:image | out:geometry | 52 | bypass |
| `Point Trails` | points:geometry | out:geometry | 10 | bypass |
| `Points to Vertices` | points:geometry | out:geometry | 18 | bypass |
| `Prism` | texture:image | out:geometry | 52 | bypass |
| `Proximity Lines` | points:geometry | out:geometry | 12 | bypass |
| `Pyramid` | texture:image | out:geometry | 52 | bypass |
| `Render 3D` | geo_a:geometry, geo_b:geometry, geo_c:geometry, geo_d:geometry, camera:camera, light_1:light, light_2:light, light_3:light, env:environment | out:image | 126 |  |
| `Resynthesize 3D` | geo:geometry | out:geometry | 13 | bypass |
| `Revolve` | profile:geometry | out:geometry | 4 | bypass |
| `Rigid Bodies` | geo:geometry, walker:geometry | out:geometry | 31 |  |
| `Rounded Cube` | texture:image | out:geometry | 52 | bypass |
| `Sand` | source:geometry, collider:geometry, wind:geometry, walker:geometry | out:geometry | 34 |  |
| `Screw` | geo:geometry, guide:geometry | out:geometry | 90 | bypass |
| `Sculpt` | geo:geometry, brush:image | out:geometry | 3 |  |
| `Select` | geo:geometry, guide:geometry | out:geometry | 90 | bypass |
| `Set Vertex Color` | geo:geometry, texture:image, palette:palette | out:geometry | 6 |  |
| `Sketch 3D` | none | out:geometry | 4 | bypass |
| `Smoke` | image:image, emitter:geometry, collider:geometry, wind:geometry | out:image | 42 |  |
| `Smooth` | geo:geometry, guide:geometry | out:geometry | 90 | bypass |
| `Solidify` | geo:geometry, guide:geometry | out:geometry | 90 | bypass |
| `Sphere` | texture:image | out:geometry | 52 | bypass |
| `Star 3D` | texture:image | out:geometry | 52 | bypass |
| `Subdivide` | geo:geometry, guide:geometry | out:geometry | 90 | bypass |
| `Supershape` | texture:image | out:geometry | 52 | bypass |
| `Sweep` | profile:geometry, path:geometry | out:geometry | 7 |  |
| `Switcher 3D` | geo_a:geometry, geo_b:geometry, geo_c:geometry, geo_d:geometry | out:geometry | 5 |  |
| `Terrain` | none | out:geometry, height:image, slope:image, rivers:image, soil:image | 25 | bypass |
| `Tetrahedron` | texture:image | out:geometry | 52 | bypass |
| `Text 3D` | texture:image | out:geometry | 29 | bypass |
| `Torus` | texture:image | out:geometry | 52 | bypass |
| `Torus Knot` | texture:image | out:geometry | 52 | bypass |
| `Transform` | geo:geometry, guide:geometry | out:geometry | 90 | bypass |
| `Transform Selected` | geo:geometry, guide:geometry | out:geometry | 90 | bypass |
| `Tree` | none | out:geometry | 18 | bypass |
| `Triangulate` | geo:geometry, guide:geometry | out:geometry | 90 | bypass |
| `Tube` | texture:image | out:geometry | 52 | bypass |
| `Twist` | geo:geometry, guide:geometry | out:geometry | 90 | bypass |
| `UV Project` | geo:geometry, guide:geometry | out:geometry | 90 | bypass |
| `Union` | geo_a:geometry, geo_b:geometry, geo_c:geometry, geo_d:geometry | out:geometry | 29 |  |
| `Voronoi Cells` | points:geometry | out:geometry | 4 | bypass |
| `Walker` | ground:geometry, wind:geometry | out:geometry | 35 |  |
| `Wind Field` | wind:geometry | out:geometry | 17 | bypass |
| `Wireframe` | geo:geometry, guide:geometry | out:geometry | 90 | bypass |
| `Wrap` | source:geometry, target:geometry | out:geometry | 26 |  |

### AudioEffects

| Type | Inputs | Outputs | p | Notes |
|---|---|---|---|---|
| `Audio Filter` | audio:audio | out:audio | 12 | bypass |
| `Bitcrush` | audio:audio | out:audio | 6 | bypass |
| `Chorus` | audio:audio | out:audio | 10 | bypass |
| `Convolution Reverb` | audio:audio | out:audio | 8 | bypass |
| `Cycle Shaper` | audio:audio | out:audio | 5 | bypass |
| `Delay` | audio:audio | out:audio | 15 | bypass |
| `Drive` | audio:audio | out:audio | 6 | bypass |
| `Dynamics` | audio:audio, sidechain:audio | out:audio | 11 |  |
| `EQ` | audio:audio | out:audio | 28 | bypass |
| `Field Effect` | in:audio | out:audio | 10 | bypass |
| `Flanger` | audio:audio | out:audio | 9 | bypass |
| `Formant Filter` | audio:audio | out:audio | 3 | bypass |
| `Frequency Shifter` | audio:audio | out:audio | 6 | bypass |
| `Key-Snap` | audio:audio | out:audio | 6 | bypass |
| `Limiter` | audio:audio | out:audio | 5 | bypass |
| `Phaser` | audio:audio | out:audio | 10 | bypass |
| `Pitch Shifter` | audio:audio | out:audio | 5 | bypass |
| `Plugin` | in:audio | out:audio | 8 | bypass |
| `Resonator Bank` | audio:audio | out:audio | 9 | bypass |
| `Reverb` | audio:audio | out:audio | 7 | bypass |
| `Ring Mod` | audio:audio | out:audio | 4 | bypass |
| `Saturator` | audio:audio | out:audio | 10 | bypass |
| `Shape Resonator` | audio:audio, shape:geometry | out:audio | 6 |  |
| `Spec Blur` | audio:audio | out:audio | 6 | bypass |
| `Spectral Field` | in:audio | out:audio | 7 | bypass |
| `Spectrum Slide` | audio:audio, to:audio | out:audio | 2 |  |
| `Stereo` | audio:audio | out:audio | 4 | bypass |
| `Stutter` | audio:audio | out:audio | 6 | bypass |
| `Transient Shaper` | audio:audio | out:audio | 3 | bypass |
| `Tremolo` | audio:audio | out:audio | 7 | bypass |
| `Wavetable Shaper` | audio:audio | out:audio | 8 | bypass |

### Compositing

| Type | Inputs | Outputs | p | Notes |
|---|---|---|---|---|
| `Audio Color Ramp` | img:image, audio:audio | out:image | 28 |  |
| `Blend` | input:image, input_2:image | out:image | 5 |  |
| `Color Ramp` | input:image | out:image | 67 | bypass |
| `Comment` | none | out:image | 5 |  |
| `Curves` | input:image | out:image | 8 | bypass |
| `Feedback` | input:image | out:image | 1 | bypass |
| `Fit` | input:image | out:image | 8 | bypass |
| `Fluid` | image:image, force:image, obstacles:image | out:image | 12 |  |
| `Group` | none | out:image | 5 | bypass |
| `Layer Stack` | input:image, input_2:image, input_3:image, input_4:image | out:image | 12 |  |
| `Null` | in:image | out:image | 0 | bypass |
| `Optical Flow` | image:image | out:image | 6 | bypass |
| `Reaction Diffusion` | input:image | out:image | 11 | bypass |
| `Remove Background` | input:image | out:image | 10 | bypass |
| `Scene 2D` | none | out:image | 5 | bypass |
| `Switcher` | input:image, input_2:image, input_3:image, input_4:image | out:image | 5 |  |
| `Time Machine` | image:image, delay_map:image | out:image | 3 |  |
| `Trails` | input:image | out:image | 7 | bypass |
| `Viewport` | in:image | out:image | 0 | bypass |
| `Volume` | image:image | out:image | 33 | bypass |
| `alpha from luma` | input:image | out:image | 2 | bypass |
| `alpha invert` | input:image | out:image | 1 | bypass |
| `alpha levels` | input:image | out:image | 4 | bypass |
| `chroma key` | input:image | out:image | 6 | bypass |
| `color adjustments` | input:image | out:image | 35 | bypass |
| `coloroverlay` | input:image | out:image | 3 | bypass |
| `dither` | input:image | out:image | 4 | bypass |
| `dropshadow` | input:image | out:image | 5 | bypass |
| `exposure` | input:image | out:image | 3 | bypass |
| `gradientmap` | input:image | out:image | 4 | bypass |
| `invert` | input:image | out:image | 1 | bypass |
| `lookup` | input:image, input_2:image | out:image | 5 |  |
| `luma key` | input:image | out:image | 6 | bypass |
| `lut` | input:image, input_2:image | out:image | 4 |  |
| `opacity` | input:image | out:image | 2 | bypass |
| `outerglow` | input:image | out:image | 4 | bypass |
| `posterize` | input:image | out:image | 2 | bypass |
| `premultiply` | input:image | out:image | 2 | bypass |
| `set alpha` | input:image, input_2:image | out:image | 1 |  |
| `show alpha` | input:image | out:image | 1 | bypass |
| `threshold` | input:image | out:image | 2 | bypass |
| `transform` | input:image | out:image | 11 | bypass |

### Effects

| Type | Inputs | Outputs | p | Notes |
|---|---|---|---|---|
| `Resynthesize` | input:image | out:image | 20 | bypass |
| `addnoise` | input:image | out:image | 2 | bypass |
| `bloom` | input:image | out:image | 5 | bypass |
| `boxblur` | input:image | out:image | 4 | bypass |
| `convolve` | input:image | out:image | 14 | bypass |
| `crop` | input:image | out:image | 7 | bypass |
| `crystallize` | input:image | out:image | 3 | bypass |
| `diffuse` | input:image | out:image | 4 | bypass |
| `diffuseglow` | input:image | out:image | 4 | bypass |
| `displace` | input:image, input_2:image | out:image | 4 |  |
| `edge outline` | input:image | out:image | 4 | bypass |
| `edge sobel` | input:image | out:image | 3 | bypass |
| `emboss` | input:image | out:image | 6 | bypass |
| `extrude` | input:image | out:image | 5 | bypass |
| `facet` | input:image | out:image | 2 | bypass |
| `fibers` | input:image | out:image | 7 | bypass |
| `field blur` | input:image | out:image | 8 | bypass |
| `fragment` | input:image | out:image | 3 | bypass |
| `gaussianblur` | input:image | out:image | 4 | bypass |
| `glitch` | input:image | out:image | 7 | bypass |
| `halftone` | input:image | out:image | 4 | bypass |
| `hsb hsl` | input:image | out:image | 2 | bypass |
| `iris blur` | input:image | out:image | 8 | bypass |
| `kaleidoscope` | input:image | out:image | 6 | bypass |
| `lens flare` | input:image | out:image | 6 | bypass |
| `lensdistortion` | input:image | out:image | 4 | bypass |
| `lighting effects` | input:image | out:image | 13 | bypass |
| `liquify` | input:image | out:image | 5 | bypass |
| `mezzotint` | input:image | out:image | 2 | bypass |
| `mirror tile` | input:image | out:image | 2 | bypass |
| `motionblur` | input:image | out:image | 4 | bypass |
| `normal map` | input:image | out:image | 5 | bypass |
| `oil paint` | input:image | out:image | 5 | bypass |
| `path blur` | input:image | out:image | 5 | bypass |
| `pinchpunch` | input:image | out:image | 6 | bypass |
| `pixelate` | input:image | out:image | 2 | bypass |
| `pointillize` | input:image | out:image | 4 | bypass |
| `radialblur` | input:image | out:image | 5 | bypass |
| `reduce noise` | input:image | out:image | 6 | bypass |
| `relight` | input:image | out:image | 8 | bypass |
| `ripple` | input:image | out:image | 7 | bypass |
| `shape blur` | input:image | out:image | 4 | bypass |
| `smart blur` | input:image | out:image | 5 | bypass |
| `spin blur` | input:image | out:image | 7 | bypass |
| `symmetry` | input:image | out:image | 5 | bypass |
| `tiles` | input:image | out:image | 6 | bypass |
| `tilt shift` | input:image | out:image | 7 | bypass |
| `trace contour` | input:image | out:image | 3 | bypass |
| `twirl` | input:image | out:image | 6 | bypass |
| `unsharpmask` | input:image | out:image | 4 | bypass |
| `vignette` | input:image | out:image | 6 | bypass |
| `wind streaks` | input:image | out:image | 4 | bypass |
| `zigzag` | input:image | out:image | 7 | bypass |

### Macros

| Type | Inputs | Outputs | p | Notes |
|---|---|---|---|---|
| `Macro Bipolar Knob` | none | out:modulator | 3 | bypass |
| `Macro Knob` | none | out:modulator | 3 | bypass |
| `Macro NumBox` | none | out:modulator | 6 | bypass |
| `Macro Radio Selector` | none | out:modulator | 4 | bypass |
| `Macro Slider` | none | out:modulator | 3 | bypass |
| `Macro Step Gate` | none | out:modulator | 4 | bypass |
| `Macro Toggle` | none | out:modulator | 3 | bypass |
| `Macro Trigger` | none | out:modulator | 3 | bypass |
| `Macro XY` | none | x:modulator, y:modulator | 8 | bypass |

### Modulators

| Type | Inputs | Outputs | p | Notes |
|---|---|---|---|---|
| `Audio Analyze` | audio:audio | level:modulator, low:modulator, mid:modulator, high:modulator, onset:modulator, b1:modulator, b2:modulator, b3:modulator, b4:modulator, b5:modulator, b6:modulator, b7:modulator, b8:modulator | 4 | bypass |
| `Audio File` | none | out:audio | 9 | bypass |
| `Audio to CV` | audio:audio | out:modulator | 6 | bypass |
| `CV Recorder` | in:modulator | out:modulator | 6 | bypass |
| `CV to Pitch` | in:modulator | out:modulator | 7 | bypass |
| `Compare` | input:modulator, input_2:modulator | out:modulator | 4 |  |
| `Constant` | none | out:modulator | 1 | bypass |
| `Envelope` | in:modulator | out:modulator | 13 | bypass |
| `Face Track` | input:image | present:modulator, head x:modulator, head y:modulator, yaw:modulator, pitch:modulator, roll:modulator, eye L:modulator, eye R:modulator, brows:modulator, mouth:modulator, smile:modulator, gaze x:modulator, gaze y:modulator, mesh:geometry | 6 | bypass |
| `Field Modulator` | none | value:modulator | 14 | bypass |
| `Geometry Table` | geo:geometry | cx:modulator, cy:modulator, cz:modulator, spread:modulator, x1:modulator, y1:modulator, z1:modulator, x2:modulator, y2:modulator, z2:modulator, x3:modulator, y3:modulator, z3:modulator, x4:modulator, y4:modulator, z4:modulator | 10 | bypass |
| `Hand Track` | input:image | present:modulator, palm x:modulator, palm y:modulator, index x:modulator, index y:modulator, thumb x:modulator, thumb y:modulator, pinch:modulator, open:modulator, roll:modulator, size:modulator, fist:modulator, point:modulator, peace:modulator, thumbs up:modulator, ok:modulator, rock:modulator | 3 | bypass |
| `Image Analyze` | input:image | result:modulator, bright:modulator, contrast:modulator, red:modulator, green:modulator, blue:modulator, sat:modulator, hue:modulator, motion:modulator, cx:modulator, cy:modulator | 14 | bypass |
| `Invert` | in:modulator | out:modulator | 3 | bypass |
| `LFO` | trig:modulator | out:modulator | 11 | bypass |
| `Logic Gate` | in_a:modulator, in_b:modulator, presence:modulator | out:modulator | 10 |  |
| `MIDI CC` | none | out:modulator | 7 | hardware: refused headless, bypass |
| `MIDI Trigger` | none | out:modulator | 6 | hardware: refused headless, bypass |
| `MSEG` | trig:modulator | out:modulator | 21 | bypass |
| `Math` | input:modulator, input_2:modulator | out:modulator | 6 |  |
| `Mod Curve` | in:modulator | out:modulator | 3 | bypass |
| `Mod Depth` | in:modulator | out:modulator | 2 | bypass |
| `Note Expression` | none | out:modulator | 3 | bypass |
| `Note to CV` | notes:note | out:modulator | 3 | bypass |
| `Null Modulator` | in:modulator | out:modulator | 1 | bypass |
| `Palette` | ref:image | out:palette | 14 | bypass |
| `Path` | curve:geometry, geo:geometry | x:modulator, y:modulator, z:modulator, t:modulator | 14 |  |
| `Pattern` | none | out:modulator | 24 | bypass |
| `Pose Track` | input:image | present:modulator, body x:modulator, body y:modulator, head x:modulator, head y:modulator, wrist L x:modulator, wrist L y:modulator, wrist R x:modulator, wrist R y:modulator, arm L:modulator, arm R:modulator, spread:modulator, lean:modulator, size:modulator | 3 | bypass |
| `Random` | none | out:modulator | 9 | bypass |
| `Range to Range` | in:modulator | out:modulator | 6 | bypass |
| `Screen Point` | object:geometry, render:image | x:modulator, y:modulator, visible:modulator, depth:modulator | 8 |  |
| `Smoothing` | in:modulator | out:modulator | 7 | bypass |
| `Velocity to CV` | notes:note | out:modulator | 2 | bypass |
| `Vibrato` | none | out:modulator | 1 | bypass |
| `Voice Spread` | none | out:modulator | 4 | bypass |

### Notes

| Type | Inputs | Outputs | p | Notes |
|---|---|---|---|---|
| `Arpeggiator` | notes:note | out:note | 9 | bypass |
| `Bouncing Balls` | none | out:note | 9 | bypass |
| `Chorder` | none | out:note | 28 | bypass |
| `Field Notes` | notes:note | notes:note | 7 | bypass |
| `Gate` | notes:note | out:note | 1 | bypass |
| `Glide` | notes:note | out:note | 1 | bypass |
| `Humanizer` | notes:note | out:note | 2 | bypass |
| `Keyboard` | none | out:note | 5 | bypass |
| `MIDI File` | none | out:note | 7 | bypass |
| `MIDI Notes` | none | out:note | 7 | hardware: refused headless, bypass |
| `Note Capturer` | notes:note | out:note | 3 | bypass |
| `Note Echo` | notes:note | out:note | 7 | bypass |
| `Note Filter` | notes:note | out:note | 6 | bypass |
| `Note Merge` | in_1:note, in_2:note, in_3:note, in_4:note | out:note | 0 |  |
| `Note Router` | notes:note | 1:note, 2:note, 3:note, 4:note | 2 | bypass |
| `Note Sequencer` | none | out:note | 55 | bypass |
| `Note Stack` | notes:note | out:note | 17 | bypass |
| `Note Strum` | notes:note | out:note | 1 | bypass |
| `Note Switcher` | in_1:note, in_2:note, in_3:note, in_4:note | out:note | 5 |  |
| `Note Transpose` | notes:note | out:note | 2 | bypass |
| `Piano Roll` | notes:note | out:note | 4 | bypass |
| `Pitch Bend` | notes:note | out:note | 1 | bypass |
| `Quantizer` | notes:note | out:note | 1 | bypass |
| `Random Note Generator` | none | out:note | 12 | bypass |
| `Velocity Curve` | notes:note | out:note | 1 | bypass |

### Prediction

| Type | Inputs | Outputs | p | Notes |
|---|---|---|---|---|
| `Drift` | none | out:predictor | 20 | bypass |
| `Moves` | none | out:predictor | 6 | bypass |
| `Predictive Coloring` | input:image | out:image | 7 | bypass |
| `Predictive Modulator` | in:modulator | out:modulator | 6 | bypass |
| `Predictive Notes` | notes:note | out:note | 10 | bypass |
| `Predictive Quantize` | notes:note | out:note | 1 | bypass |
| `Predictive Rhythm` | notes:note | out:note | 5 | bypass |
| `Predictive Velocity` | notes:note | out:note | 1 | bypass |

### Shader

| Type | Inputs | Outputs | p | Notes |
|---|---|---|---|---|
| `Shade Brick` | vector:image, colour_1:image, colour_2:image, mortar:image, scale:image | out:image | 9 |  |
| `Shade Bump` | height:image, normal:image, strength:image, distance:image | out:image | 3 |  |
| `Shade Checker` | vector:image, colour_1:image, colour_2:image, scale:image | out:image | 3 |  |
| `Shade Combine` | x:image, y:image, z:image | out:image | 4 |  |
| `Shade Coord` | none | out:image | 1 | bypass |
| `Shade Curves` | colour:image | out:image | 18 | bypass |
| `Shade Fresnel` | ior:image | out:image | 1 | bypass |
| `Shade Geometry` | none | out:image | 1 | bypass |
| `Shade Gradient` | vector:image | out:image | 2 | bypass |
| `Shade Image` | vector:image, image:image | out:image | 3 |  |
| `Shade Layer Weight` | blend:image | out:image | 2 | bypass |
| `Shade Map Range` | value:image | out:image | 8 | bypass |
| `Shade Mapping` | vector:image | out:image | 10 | bypass |
| `Shade Math` | a:image, b:image, c:image | out:image | 5 |  |
| `Shade Mix` | factor:image, a:image, b:image | out:image | 7 |  |
| `Shade Noise` | vector:image, scale:image, roughness:image, distortion:image | out:image | 5 |  |
| `Shade Normal Map` | colour:image, strength:image | out:image | 1 |  |
| `Shade Ramp` | factor:image | out:image | 19 | bypass |
| `Shade Separate` | vector:image | out:image | 2 | bypass |
| `Shade Vector Math` | a:image, b:image, c:image | out:image | 11 |  |
| `Shade Voronoi` | vector:image, scale:image | out:image | 2 |  |

### Source

| Type | Inputs | Outputs | p | Notes |
|---|---|---|---|---|
| `Arrow` | none | out:image | 20 | bypass |
| `Audio Texture` | input:audio | out:image | 4 | bypass |
| `Blob` | none | out:image | 20 | bypass |
| `Chevron` | none | out:image | 20 | bypass |
| `Circle` | none | out:image | 20 | bypass |
| `Crescent` | none | out:image | 20 | bypass |
| `Cross` | none | out:image | 20 | bypass |
| `Draw` | input:image | out:image | 15 | bypass |
| `Ellipse` | none | out:image | 20 | bypass |
| `FieldPixel` | none | out:image | 10 | bypass |
| `Formula` | none | out:image | 25 | bypass |
| `Gear` | none | out:image | 20 | bypass |
| `Heart` | none | out:image | 20 | bypass |
| `Hexagon` | none | out:image | 20 | bypass |
| `Image Source` | none | out:image | 1 | bypass |
| `Line` | none | out:image | 20 | bypass |
| `Noise` | none | out:image | 15 | bypass |
| `Pie` | none | out:image | 20 | bypass |
| `Polygon` | none | out:image | 20 | bypass |
| `Ramp` | none | out:image | 22 | bypass |
| `Rectangle` | none | out:image | 20 | bypass |
| `Ring` | none | out:image | 20 | bypass |
| `Rounded Rect` | none | out:image | 20 | bypass |
| `Shadertoy` | ichannel0:image, ichannel1:image, ichannel2:image, ichannel3:image | out:image | 25 |  |
| `Shape` | none | out:image | 20 | bypass |
| `Sketch` | none | out:image | 8 | bypass |
| `Slideshow` | none | out:image | 7 | bypass |
| `Star` | none | out:image | 20 | bypass |
| `Superellipse` | none | out:image | 20 | bypass |
| `Teardrop` | none | out:image | 20 | bypass |
| `Text` | none | out:image | 20 | bypass |
| `Texture` | none | out:image | 47 | bypass |
| `Triangle` | none | out:image | 20 | bypass |
| `VMPC` | notes:note | video:image, audio:audio | 165 | bypass |
| `Video` | none | video:image, audio:audio | 7 | bypass |
| `Video In` | none | out:image | 4 | hardware: refused headless, bypass |

### Synths

| Type | Inputs | Outputs | p | Notes |
|---|---|---|---|---|
| `Analog` | notes:note | out:audio | 34 | bypass |
| `Drum Sequencer` | none | out:audio, 1:audio, 2:audio, 3:audio, 4:audio, 5:audio, 6:audio, 7:audio, 8:audio | 439 | bypass |
| `Equation Synth` | notes:note | out:audio | 32 | bypass |
| `FM` | notes:note | out:audio | 36 | bypass |
| `Field Synth` | notes:note, in:audio | out:audio | 14 | bypass |
| `Generate Samples` | notes:note | out:audio | 29 | bypass |
| `Grain Molder` | notes:note, record_in:audio | out:audio | 16 | bypass |
| `Granular` | record_in:audio | out:audio | 21 | bypass |
| `Looper` | audio:audio | out:audio | 10 | bypass |
| `MPC` | notes:note | out:audio | 177 | bypass |
| `Membrane` | notes:note | out:audio | 8 | bypass |
| `Metallic` | notes:note | out:audio | 15 | bypass |
| `Molder` | record_in:audio | out:audio | 17 | bypass |
| `Oscillator` | notes:note, fm_in:audio | out:audio | 23 | bypass |
| `Partials` | notes:note | out:audio | 11 | bypass |
| `PaulStretch` | record_in:audio | out:audio | 15 | bypass |
| `Piano` | notes:note | out:audio | 10 | bypass |
| `Sampler` | notes:note, record_in:audio | out:audio | 15 | bypass |
| `Slicer` | notes:note, record_in:audio | out:audio | 13 | bypass |
| `Spectral Synth` | image:image, note:note | out:audio | 34 | bypass |
| `String` | notes:note | out:audio | 12 | bypass |
| `Wave Terrain` | texture:image, note:note | out:audio | 36 | bypass |
| `Wavetable` | notes:note, fm_in:audio | out:audio | 74 | bypass |
| `Wind` | notes:note | out:audio | 8 | bypass |

### Utility

| Type | Inputs | Outputs | p | Notes |
|---|---|---|---|---|
| `Audio Feedback` | audio:audio | out:audio | 3 | bypass |
| `Audio In` | none | out:audio | 5 | hardware: refused headless, bypass |
| `Audio Meter` | audio:audio | out:audio | 0 | bypass |
| `Audio Out` | audio:audio | out:image | 3 | bypass |
| `Blend Audio` | a:audio, b:audio | out:audio | 1 |  |
| `Field Graph` | none | out:image | 7 | bypass |
| `Gain` | audio:audio | out:audio | 1 | bypass |
| `MIDI Out` | notes:note | out:image | 16 | bypass |
| `Mixer` | in_1:audio, in_2:audio, in_3:audio, in_4:audio, in_5:audio, in_6:audio, in_7:audio, in_8:audio | out:audio | 464 |  |
| `NDI In` | none | out:image | 1 | hardware: refused headless, bypass |
| `NDI Out` | in:image | out:image | 1 | bypass |
| `OSC Receive` | none | out:modulator | 4 | bypass |
| `OSC Send` | in:modulator | out:image | 5 | bypass |
| `Output` | in:image, audio:audio | out:image | 10 |  |
| `Projection` | in:image | out:image | 135 | bypass |
| `Spatial Mixer` | input:audio, input_2:audio, input_3:audio, input_4:audio, input_5:audio, input_6:audio, input_7:audio, input_8:audio, input_9:audio, input_10:audio, input_11:audio, input_12:audio | out:image | 107 |  |
| `Splitter` | audio:audio | out:audio | 4 | bypass |
| `Syphon In` | none | out:image | 3 | hardware: refused headless, bypass |
| `Syphon Out` | in:image | out:image | 1 | bypass |
<!-- generated:end -->
